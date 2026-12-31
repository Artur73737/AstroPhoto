#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace astro::telescope {
struct Equatorial {
    double ra{}, dec{}; // degrees
};

class Link {
public:
    virtual ~Link() = default;
    virtual void write(std::string_view command) = 0;
    virtual char read() = 0; // bounded by transport timeout
};

enum class Direction { north, south, east, west, northEast, northWest, southEast, southWest };
enum class Frame { observed, topocentric, strictTopocentric, j2000 };
struct ObservingSite { double latitude, longitude, elevation; };
struct MountReference {
    Frame frame{};
    double latitude{}, longitude{}, elevation{}; // east-positive degrees, metres
    std::chrono::sys_seconds ut1;
};
struct MountStatus {
    bool tracking{}, slewing{}, guiding{}, parked{}, parking{}, homing{}, paused{};
    char fault{};
    int guidePreset{};
    bool equatorial{};
    bool stationary() const { return !slewing && !guiding && !parking && !homing; }
};
struct MotorRates {
    double pulseSidereal{}, gotoDegreesPerSecond{}, axis1StepsPerSecond{}, axis2StepsPerSecond{}, trackingHz{};
};
struct GuidePreset {
    int code;
    double degreesPerSecond;
};
std::vector<GuidePreset> temporaryGuidePresets(double gotoDegreesPerSecond);

class OnStep {
public:
    explicit OnStep(Link& link);
    const std::string& product() const { return product_; }
    Frame frame();
    MountReference reference(std::optional<ObservingSite> site);
    Equatorial position();
    MountStatus status();
    MotorRates motorRates();
    Equatorial targetPosition();
    void requireAlignmentIdle();
    bool readyForExposure();
    bool moving();
    void gotoTarget(Equatorial target);
    void sync(Equatorial solved);
    void setTracking(bool enabled);
    void jog(Direction direction);
    void pulse(Direction direction, int milliseconds);
    void selectTemporaryRate(int preset);
    void jogAtPreset(Direction direction, int preset);
    void startManual(Direction direction, int preset);
    void stopManual(Direction direction);
    void stop();
private:
    Link& link_;
    bool valid_{true};
    std::string product_;
    std::string request(std::string_view command, bool framed);
    void send(std::string_view command);
    void setTarget(Equatorial target);
    Equatorial readPosition(std::string_view ra, std::string_view dec);
    void requireMotionReady();
};

std::optional<Equatorial> parsePosition(std::string_view ra, std::string_view dec);
} // namespace astro::telescope
