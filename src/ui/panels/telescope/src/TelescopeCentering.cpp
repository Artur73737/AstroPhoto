#include <astro/ui/panels/telescope/TelescopePanel.hpp>
#include <astro/features/telescope/centering/Centering.hpp>
#include <astro/features/telescope/centering/MountAstrometry.hpp>
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>

#include <cmath>
#include <algorithm>
#include <utility>
#include <thread>

namespace astro::ui {
namespace {
using namespace std::chrono;
using namespace std::chrono_literals;

class CameraCenteringRig final : public telescope::CenteringRig {
public:
    using Capture = std::function<MountPlateFix()>;
    using Status = std::function<void(std::string)>;
    using Sample = std::function<void()>;
    CameraCenteringRig(telescope::OnStep& mount, telescope::MountReference reference, telescope::Equatorial target,
                       const std::atomic<bool>& cancel, Capture capture, Status status, Sample sample, double fov)
        : mount_(mount), reference_(reference), icrsTarget_(target), cancel_(cancel), capture_(std::move(capture)),
          status_(std::move(status)), sample_(std::move(sample)), fov_(fov) {}

    void correct(double ra,double dec) override {
        telescope::guideOffset(mount_,ra,dec,[this] { return cancelled(); },status_,sample_);
    }

    void waitUntilSettled() override {
        status_("Finder - stabilizzazione");
        const auto deadline = steady_clock::now()+180s;
        auto stableSince = steady_clock::now();
        while (steady_clock::now() < deadline) {
            if (cancelled()) throw std::runtime_error("Finder cancelled");
            if (!mount_.readyForExposure()) stableSince = steady_clock::now();
            else if (steady_clock::now()-stableSince >= 1500ms) return;
            sample_();
            std::this_thread::sleep_for(100ms);
        }
        throw std::runtime_error("OnStep slew did not settle");
    }

    telescope::CenteringMeasurement measure() override {
        status_("Camera exposure / plate solve");
        const auto reported = mount_.position();
        const auto fix = capture_();
        if (!mount_.readyForExposure() || !mount_.status().tracking) throw std::runtime_error("Mount moved or stopped tracking during plate solve");
        if (telescope::separationDegrees(mount_.position(),reported) > .05)
            throw std::runtime_error("OnStep pointing changed during the exposure or solve");
        if (!(fix.fieldHeight >= fov_*.65 && fix.fieldHeight <= fov_*1.55 && fix.fieldWidth > 0))
            throw std::runtime_error("Solved field is inconsistent with the camera FOV");
        const auto time = floor<milliseconds>(fix.midpoint);
        lastSolvedIcrs_ = {fix.ra,fix.dec};
        return {reported, telescope::nativePointing(lastSolvedIcrs_,reference_,time),
                 telescope::nativePointing(icrsTarget_,reference_,time)};
    }

    void sync(telescope::Equatorial) override {
        status_("OnStep Sync");
        if (cancelled()) throw std::runtime_error("Finder cancelled");
        mount_.sync(telescope::nativePointing(lastSolvedIcrs_,reference_,floor<milliseconds>(system_clock::now())));
    }
    void stop() override { mount_.stop(); }
    bool cancelled() const override { return cancel_.load(); }

    void progress(int capture, double error) override {
        status_("Plate "+std::to_string(capture)+", error "+std::to_string(error*60.)+" arcmin");
    }
private:
    telescope::OnStep& mount_;
    telescope::MountReference reference_;
    telescope::Equatorial icrsTarget_, lastSolvedIcrs_;
    const std::atomic<bool>& cancel_;
    Capture capture_;
    Status status_;
    Sample sample_;
    double fov_;
};
} // namespace

struct TelescopePanel::MeasurementRequest {
    MeasurementRequest(double fov, telescope::Equatorial target) : fieldHeight(fov), target(target) {}
    double fieldHeight;
    telescope::Equatorial target;
    bool started{};
    std::promise<MountPlateFix> result;
};

std::optional<telescope::ObservingSite> TelescopePanel::setupSite() {
    const auto profile = activeSetup();
    if (!profile) return std::nullopt;
    return telescope::ObservingSite{profile->latitude,profile->longitude,profile->elevation};
}

void TelescopePanel::enableAuto(telescope::Equatorial target, std::string name, double fov) {
    if (!levelConfirmed_) throw std::logic_error("Conferma sensore in piano al polo");
    if (inUse() || !connected_) throw std::logic_error("Verifica connessione e stato montatura");
    const auto profile = activeSetup();
    if (!profile) throw std::logic_error("Seleziona un profilo in Impostazioni > Setup");
    if (profile->checkMinutes < 1 || profile->checkMinutes > 1440 ||
        !(profile->driftDegrees >= .001 && profile->driftDegrees < 5)) throw std::logic_error("Verifica parametri ASTAP");
    if (!telemetry_ || steady_clock::now()-displayedSample_ > 1s || !telemetry_->status.tracking ||
        !telemetry_->status.stationary() || telemetry_->status.parked || telemetry_->status.fault != '0')
        throw std::logic_error("Attendi montatura pronta e tracking attivo");
    if (!(target.ra >= 0 && target.ra < 360 && target.dec >= -90 && target.dec <= 90) || name.size() > 160)
        throw std::invalid_argument("Invalid target");
    const auto height = fov == 0 ? mountPlateOpticalFieldHeight() : fov;
    if (!(height > 0 && height < 90)) throw std::invalid_argument("Invalid FOV");
    if (!mountCameraBusy() && !setupLocked()) checkMountPlateCapture(height);
    selectedTarget_ = target;
    targetName_ = std::move(name);
    fieldHeight_ = fov;
    nextCheck_ = steady_clock::now()+minutes(profile->checkMinutes);
    autoEnabled_ = true;
    status_ = "Auto ASTAP ON";
}

void TelescopePanel::disableAuto() {
    autoEnabled_ = false;
    if (autoRunning_) cancelCentering_.store(true);
}

int TelescopePanel::remainingSeconds() const {
    return autoEnabled_ ? std::max(0,int(ceil<seconds>(nextCheck_-steady_clock::now()).count())) : 0;
}

void TelescopePanel::pollAuto() {
    if (!autoEnabled_ || autoRunning_) return;
    if (!connected_ || !selectedTarget_ || !telemetry_ || !telemetry_->status.tracking ||
        !telemetry_->status.stationary() || telemetry_->status.parked || telemetry_->status.paused ||
        telemetry_->status.fault != '0' || steady_clock::now()-displayedSample_ > 3s) {
        disableAuto();
        status_ = "Auto ASTAP OFF - verifica tracking";
        return;
    }
    if (pending_.valid() || remainingSeconds() || setupLocked() || mountCameraBusy()) return;
    try {
        const auto profile = activeSetup();
        if (!profile) throw std::logic_error("Setup mancante");
        startCentering(*selectedTarget_,profile->driftDegrees);
        autoRunning_ = true;
    } catch (const std::exception& e) {
        disableAuto();
        status_ = e.what();
    }
}

void TelescopePanel::startCentering(telescope::Equatorial target, double tolerance) {
    if (!levelConfirmed_) throw std::logic_error("Conferma sensore in piano al polo");
    const auto fieldHeight = fieldHeight_ == 0 ? mountPlateOpticalFieldHeight() : fieldHeight_;
    checkMountPlateCapture(fieldHeight);
    {
        std::lock_guard lock(measurementMutex_);
        if (measurement_) throw std::logic_error("The previous plate capture is still ending");
        centeringStatus_ = "Reading OnStep frame and clock";
    }
    cancelCentering_.store(false);
    showPlate_ = tolerance == 0;
    submit([this, target, tolerance, site = setupSite(), fov = fieldHeight] {
        auto& mount = *session_.controller;
        if (!mount.status().tracking) throw std::runtime_error("Tracking OFF");
        mount.requireAlignmentIdle();
        const auto reference = mount.reference(site);
        if (std::abs(duration<double>(system_clock::now()-reference.ut1).count()) > 10)
            throw std::runtime_error("OnStep time differs from the PC UTC clock. Check the original OnStep setup.");
        if (!mount.readyForExposure()) throw std::runtime_error("Wait for the current telescope motion");
        auto capture = [this,fov,target] {
            auto request = std::make_shared<MeasurementRequest>(fov,target);
            auto result = request->result.get_future();
            {
                std::lock_guard lock(measurementMutex_);
                measurement_ = request;
            }
            const auto deadline = steady_clock::now()+10min;
            while (result.wait_for(100ms) != std::future_status::ready) {
                if (cancelCentering_.load() || steady_clock::now() >= deadline) {
                    cancelCentering_.store(true);
                    throw std::runtime_error("Mount capture cancelled or timed out");
                }
                sampleTelemetry();
            }
            return result.get();
        };
        auto status = [this](std::string value) {
            std::lock_guard lock(measurementMutex_);
            centeringStatus_ = std::move(value);
        };
        auto nextSample = steady_clock::now();
        const auto sample = [this,&nextSample] {
            if (steady_clock::now() >= nextSample) {
                sampleTelemetry();
                nextSample = steady_clock::now()+180ms;
            }
        };
        CameraCenteringRig rig(mount,reference,target,cancelCentering_,std::move(capture),std::move(status),sample,fov);
        const double precision = std::clamp(fov/1000.,.0002,.001);
        const auto error = telescope::centerTarget(rig,{precision,5,5,tolerance,tolerance == 0});
        if (tolerance > 0) return "ASTAP OK, " + std::to_string(error*60.) + " arcmin";
        return "Finder + Sync OK, "+std::to_string(error*60.)+" arcmin";
    });
}

void TelescopePanel::processMeasurement() {
    std::shared_ptr<MeasurementRequest> request;
    {
        std::lock_guard lock(measurementMutex_);
        request = measurement_;
    }
    if (!request) return;
    try {
        if (!request->started) {
            if (cancelCentering_.load()) throw std::runtime_error("Mount capture cancelled");
            beginMountPlateCapture(request->fieldHeight, request->target.ra, request->target.dec);
            request->started = true;
        }
        if (cancelCentering_.load()) cancelMountPlateCapture();
        const auto fix = takeMountPlateFix();
        if (!fix) return;
        if (autoRunning_ && mountCameraBusy()) throw std::runtime_error("Camera occupata");
        request->result.set_value(*fix);
    } catch (...) {
        request->result.set_exception(std::current_exception());
    }
    std::lock_guard lock(measurementMutex_);
    if (measurement_ == request) measurement_.reset();
}
bool TelescopePanel::takePlateViewRequest() { return std::exchange(showPlate_,false); }
} // namespace astro::ui
