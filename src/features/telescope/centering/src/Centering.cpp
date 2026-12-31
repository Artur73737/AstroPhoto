#include <astro/features/telescope/centering/Centering.hpp>

#include <algorithm>
#include <thread>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace astro::telescope {
namespace {
constexpr double degree = std::numbers::pi / 180;
struct Vec {
    double x, y, z;
    Vec operator*(double k) const { return {x*k, y*k, z*k}; }
    Vec operator+(Vec b) const { return {x+b.x, y+b.y, z+b.z}; }
};
Vec cross(Vec a, Vec b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
double dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
double norm(Vec v) { return std::hypot(v.x, v.y, v.z); }
Vec vector(Equatorial p) {
    if (!std::isfinite(p.ra) || !std::isfinite(p.dec) || p.ra < 0 || p.ra >= 360 || std::abs(p.dec) > 90)
        throw std::invalid_argument("Invalid pointing coordinates");
    const double r = p.ra * degree, d = p.dec * degree;
    return {std::cos(r)*std::cos(d), std::sin(r)*std::cos(d), std::sin(d)};
}
Equatorial sky(Vec v) {
    const double ra = std::atan2(v.y, v.x) / degree;
    return {std::fmod(ra + 360, 360), std::atan2(v.z, std::hypot(v.x, v.y)) / degree};
}
} // namespace

double separationDegrees(Equatorial first, Equatorial second) {
    const auto a = vector(first), b = vector(second);
    return std::atan2(norm(cross(a,b)), dot(a,b)) / degree;
}

Equatorial compensatedTarget(Equatorial reported, Equatorial solved, Equatorial desired,
                             double maxCorrectionDegrees) {
    const auto from = vector(solved), to = vector(desired), pointing = vector(reported);
    const auto axis = cross(from, to);
    const double sine = norm(axis), cosine = dot(from,to);
    if (!std::isfinite(maxCorrectionDegrees) || maxCorrectionDegrees <= 0 ||
        maxCorrectionDegrees >= 90 || std::atan2(sine,cosine) > maxCorrectionDegrees * degree)
        throw std::runtime_error("Plate solve correction exceeds configured limit");
    if (sine < 1e-14) return reported;
    const auto unit = axis * (1 / sine);
    return sky(pointing * cosine + cross(unit,pointing) * sine + unit * (dot(unit,pointing) * (1-cosine)));
}

void guideOffset(OnStep& mount,double ra,double dec,const std::function<bool()>& cancelled,
                 const std::function<void(std::string)>& progress,const std::function<void()>& sample) {
    using namespace std::chrono;
    using D = Direction;
    if (!(std::abs(ra) <= 10 && std::abs(dec) <= 5.000001)) throw std::invalid_argument("Invalid guide offset");
    const auto initial = mount.status();
    if (!initial.equatorial) throw std::runtime_error("Finder requires an equatorial mount");
    if (!initial.tracking || cancelled()) throw std::runtime_error("Finder requires tracking");
    const auto rates = mount.motorRates();
    if (!(rates.pulseSidereal > 0 && rates.pulseSidereal <= 1))
        throw std::runtime_error("Invalid OnStep guide rate");
    // Some firmware builds share the manual and pulse rate. Limit that rate
    // without ever writing the persistent R0-R2 settings.
    const bool restore = initial.guidePreset > 3 && initial.guidePreset <= 9;
    if (initial.guidePreset < 0 || initial.guidePreset > 9)
        throw std::runtime_error("Unknown OnStep guide preset");
    try {
        if (restore) mount.selectTemporaryRate(3);
        const auto origin = mount.position();
        const auto deadline = steady_clock::now()+30min;
        for (const bool horizontal : {true,false}) {
            const double delta = horizontal ? ra : dec;
            const auto direction = horizontal ? (delta > 0 ? D::east : D::west) : (delta > 0 ? D::north : D::south);
            const double sign = delta > 0 ? 1. : -1.;
            double remaining = std::abs(delta);
            double speed = rates.pulseSidereal / 239.3447; // axis degrees per second
            int stalled = 0;
            for (int step=0; remaining > .00010; ++step) {
                if (cancelled() || steady_clock::now() >= deadline) throw std::runtime_error("Finder cancelled or timed out");
                const auto state = mount.status();
                if (!state.tracking || !state.equatorial || state.guidePreset > 3)
                    throw std::runtime_error("Finder tracking or rate changed");
                // Probe first, then estimate the actual axis response from position readback.
                const int ms = std::clamp(int(std::lround(remaining*1000./speed)),10,step ? 4000 : 150);
                progress(std::string("Finder ")+(horizontal ? (delta>0?"E":"W") : (delta>0?"N":"S"))+
                        "  "+std::to_string(remaining*60.)+" arcmin");
                if (cancelled()) throw std::runtime_error("Finder cancelled");
                mount.pulse(direction,ms);
                const auto end = steady_clock::now()+milliseconds(ms);
                do {
                    if (cancelled()) throw std::runtime_error("Finder cancelled");
                    std::this_thread::sleep_for(20ms);
                    sample();
                    if (steady_clock::now() > end+3s) throw std::runtime_error("Guide pulse timeout");
                } while (steady_clock::now() < end || !mount.readyForExposure());
                const auto now = mount.position();
                const double moved = sign*(horizontal ? std::remainder(now.ra-origin.ra,360.) : now.dec-origin.dec);
                const double next = std::abs(delta)-moved;
                const double gain = remaining-next;
                if (gain < -.0002 || moved < -.0002) throw std::runtime_error("Finder axis moved in wrong direction");
                if (gain < .00001) {
                    if (++stalled >= 3) throw std::runtime_error("Finder axis did not move");
                } else {
                    speed = std::clamp(gain*1000./ms,.0005,.009);
                    stalled = 0;
                }
                remaining = next;
            }
        }
    } catch (...) {
        try { mount.stop(); } catch (...) {}
        if (restore) try { mount.selectTemporaryRate(initial.guidePreset); } catch (...) {}
        throw;
    }
    if (restore) mount.selectTemporaryRate(initial.guidePreset);
}

double centerTarget(CenteringRig& rig, CenteringOptions options) {
    const auto tolerance = options.toleranceDegrees;
    const auto trigger = options.triggerDegrees == 0 ? tolerance : options.triggerDegrees;
    if (!(tolerance > 0 && tolerance <= trigger && trigger <= options.maxCorrectionDegrees &&
          options.maxCorrectionDegrees < 90 && options.maxCaptures >= 1 && options.maxCaptures <= 20))
        throw std::invalid_argument("Invalid Finder limits");
    const auto checkCancelled = [&] {
        if (rig.cancelled()) throw std::runtime_error("Finder cancelled");
    };
    bool corrected = false;
    double previous = 180.;
    try {
        for (int attempt = 1; attempt <= options.maxCaptures; ++attempt) {
            checkCancelled();
            rig.waitUntilSettled();
            checkCancelled();
            const auto fix = rig.measure();
            const double error = separationDegrees(fix.solved, fix.desired);
            rig.progress(attempt,error);
            checkCancelled();
            if (error <= (corrected ? tolerance : trigger)) {
                if (options.syncOnSuccess) rig.sync(fix.solved);
                return error;
            }
            if (attempt == options.maxCaptures) break;
            if (corrected && error > previous * 1.15)
                throw std::runtime_error("Finder error increased. Verify mount orientation.");
            const auto goal = compensatedTarget(fix.reported,fix.solved,fix.desired,options.maxCorrectionDegrees);
            const double ra = std::remainder(goal.ra - fix.reported.ra,360.);
            const double dec = goal.dec - fix.reported.dec;
            if (std::abs(ra) > 10.) throw std::runtime_error("Finder RA correction too large near pole");
            previous = error;
            corrected = true;
            rig.correct(ra,dec);
        }
        throw std::runtime_error("Finder did not converge within the capture limit");
    } catch (...) {
        if (corrected) {
            try { rig.stop(); } catch (...) {}
        }
        throw;
    }
}
} // namespace astro::telescope
