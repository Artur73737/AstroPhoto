#pragma once

#include <astro/features/telescope/lx200/OnStep.hpp>
#include <astro/features/telescope/catalog/SkyCatalog.hpp>
#include <astro/features/telescope/serial/WinSerial.hpp>

#include <array>
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>

namespace astro::ui {
class TelescopePanel {
public:
    TelescopePanel() = default;
    ~TelescopePanel();
    void render(bool english);
    bool visible{};
    bool monitoring() const { return autoEnabled_; }
    bool inUse() const { return autoEnabled_ || commandBusy() || remoteHold_.has_value(); }
    void setTracking(bool enabled);
    bool takePlateViewRequest();
    std::string remoteControl(std::string_view request);
private:
    friend struct TelescopePanelLayoutTestAccess;
    struct Session {
        std::unique_ptr<telescope::Link> link;
        std::unique_ptr<telescope::OnStep> controller;
    };
    void submit(std::function<std::string()> operation, bool refreshOnly = false);
    void poll();
    void sampleTelemetry();
    void pollTelemetry();
    void renderTelemetry(bool english,bool busy);
    bool commandBusy() const;
    void directionPad(bool english);
    void catalogDialog(bool english);
    void pollCatalog();
    void loadCatalog();
    void refreshPorts();
    void connectMount(std::string port, unsigned baud);
    void disconnectMount();
    void stopMount();
    void releaseRemoteHold();
    void moveMount(telescope::Direction direction,int preset);
    void syncCurrent();
    bool gotoSelected(telescope::Equatorial target, std::string name, bool finder);
    std::string port_;
    std::vector<telescope::SerialPortInfo> ports_;
    bool wasVisible_{};
    int baud_{9600};
    double ra_{}, dec_{};
    bool stopPending_{};
    bool showPlate_{};
    double fieldHeight_{};
    std::string status_;
    std::string targetName_;
    std::optional<telescope::Equatorial> selectedTarget_;
    std::future<telescope::SkyCatalog> loadingCatalog_;
    std::optional<telescope::SkyCatalog> catalog_;
    std::array<char,128> search_{};
    int catalogFilter_{};
    std::optional<std::size_t> catalogSelection_;
    std::vector<std::size_t> matches_;
    std::string catalogError_;
    std::mutex measurementMutex_;
    struct MeasurementRequest;
    std::shared_ptr<MeasurementRequest> measurement_;
    std::atomic<bool> cancelCentering_{};
    std::string centeringStatus_;
    static std::optional<telescope::ObservingSite> setupSite();
    bool autoEnabled_{}, autoRunning_{}, levelConfirmed_{};
    std::chrono::steady_clock::time_point nextCheck_{};
    void enableAuto(telescope::Equatorial target, std::string name, double fov);
    void disableAuto();
    void pollAuto();
    int remainingSeconds() const;
    void startCentering(telescope::Equatorial target, double tolerance = 0);
    void processMeasurement();
    Session session_;
    struct Telemetry {
        telescope::MountStatus status;
        telescope::Equatorial pointing;
        telescope::MotorRates rates;
    };
    std::mutex telemetryMutex_;
    std::optional<Telemetry> telemetry_, latestTelemetry_;
    std::chrono::steady_clock::time_point lastTelemetry_{}, latestSample_{}, displayedSample_{};
    std::chrono::steady_clock::time_point remoteTelemetryUntil_{};
    std::chrono::steady_clock::time_point holdDeadline_{};
    std::string holdToken_;
    std::optional<telescope::Direction> remoteHold_;
    std::optional<telescope::Direction> pendingRelease_;
    std::function<std::string()> queuedCommand_;
    bool connected_{};
    bool refreshOnly_{};
    int guidePreset_{-1};
    std::optional<telescope::Direction> heldDirection_;
    std::future<std::string> pending_;
};
} // namespace astro::ui
