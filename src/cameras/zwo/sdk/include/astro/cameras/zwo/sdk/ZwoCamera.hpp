#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <cstdint>
#include <utility>
#include <astro/imaging/sensor/SensorImage.hpp>
namespace astro::zwo {
struct Device {
    int id{}, width{}, height{}, bitDepth{};
    bool color{}, cooled{};
    std::string name;
    std::vector<int> bins, formats;
    std::string bayer;
    double pixelMicrons{};
};
struct Control {
    int id{};
    std::string name, description;
    long minimum{}, maximum{}, value{};
    bool automatic{}, autoSupported{}, writable{};
    std::string category{"Camera controls"}, unit;
    double displayScale{1};
    std::vector<std::pair<int, std::string>> choices;
    long defaultValue{};
    bool logarithmic{};
};
using Frame = astro::sensor::Frame;
// All operations, including destruction, must use the constructing owner thread.
class Camera {
public:
    Camera();
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;
    static std::vector<Device> enumerate();
    void open(int id);
    void close();
    bool connected() const;
    Device device() const;
    std::vector<Control> controls();
    void set(int control, long value, bool automatic);
    std::pair<long, bool> controlValue(int control) const;
    void roi(int width, int height, int bin, int format, int x = 0, int y = 0);
    struct Geometry {
        int width{}, height{}, bin{}, format{}, x{}, y{};
    };
    Geometry geometry() const;
    std::uint64_t droppedFrames() const;
    void stream(bool);
    Frame frame(int timeoutMs = 50);
    double fixedExposureSeconds();
    void expose(bool dark = false);
    bool exposureReady();
    Frame download();
    void abort();
    void saveFits(const std::filesystem::path&, const Frame&);

private:
    struct Impl;
    std::unique_ptr<Impl> p;
};
}  // namespace astro::zwo
