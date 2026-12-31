#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <astro/core/domain/Core.hpp>
namespace astro { struct PreviewPixels; }
namespace astro::ui {
struct SolveOptics {
    double focalMm{}, apertureMm{}, pixelUm{};
    int width{}, height{}, bin{1}, sensorWidth{}, sensorHeight{};
    double fieldHeight() const;
    void readFrame(const std::filesystem::path&);
};
struct SetupProfile {
    long long id{};
    std::string name;
    double latitude{}, longitude{}, elevation{};
    SolveOptics optics;
    int checkMinutes{5};
    double driftDegrees{.05};
};
void applySetup(const std::optional<SetupProfile>& profile);
bool setupLocked();
bool mountCameraBusy();
std::optional<SetupProfile> activeSetup();
PreviewPixels decodePlatePreview(const std::filesystem::path&);
bool exposureUtcPicker(std::string& value, bool& automatic, bool english);
void bindNorthCamera(Mailbox&, const Config&);
void updateNorthCapture();
struct MountPlateFix {
    double ra{}, dec{}, fieldWidth{}, fieldHeight{};
    std::chrono::system_clock::time_point midpoint;
};
void checkMountPlateCapture(double fovHeight);
double mountPlateOpticalFieldHeight();
void beginMountPlateCapture(double fovHeight, double targetRa, double targetDec);
std::optional<MountPlateFix> takeMountPlateFix();
void cancelMountPlateCapture();
void zwoNorthWorkspace();
std::string zwoNorthControl(const std::string& request);
}  // namespace astro::ui
