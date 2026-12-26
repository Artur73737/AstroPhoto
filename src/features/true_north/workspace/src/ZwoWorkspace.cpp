#define NOMINMAX
#include <windows.h>
#include <locationapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <GL/gl.h>
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#include <astro/cameras/zwo/sdk/ZwoCamera.hpp>
#include <astro/features/true_north/astronomy/TrueNorth.hpp>
#include <astro/stacking/astrometry/PlateSolve.hpp>
#include <astro/stacking/model/StackMath.hpp>
#include <astro/features/true_north/astrometry/PolarSolve.hpp>
#include <astro/core/domain/Core.hpp>
#include <astro/imaging/preview/photos/PhotoPreview.hpp>
#include <astro/imaging/fits/FitsImage.hpp>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <mutex>
#include <thread>
#include <deque>
#include <functional>
#include <future>
#include <fstream>
#include <map>
#include <sstream>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <iomanip>
#include <ctime>
#include <cmath>
#include <cwctype>
#include <nlohmann/json.hpp>
namespace astro::ui {
void loadDemo(int);
namespace {
void drawPoleGuidance(ImDrawList& draw, ImVec2 pos, ImVec2 image, const north::PoleCorrection& delta,
                      const char* reference, bool uncertain) {
    const auto magenta = IM_COL32(255, 66, 181, 255);
    const float unit = std::min({ImGui::GetFontSize(), image.x / 25.f, image.y / 5.f});
    if (unit <= 0) return;
    const float fontSize = unit * 1.35f;
    const float mid = pos.x + image.x * .5f;
    const float y = pos.y + image.y - unit * 2.45f;
    const auto axis = [&](float x, double value, bool vertical) {
        const float sign = value < 0 ? -1.f : 1.f;
        const ImVec2 direction = vertical ? ImVec2{0, -sign} : ImVec2{sign, 0};
        const auto point = [&](float along, float across) {
            return ImVec2{x + unit * (along * direction.x - across * direction.y),
                          y + unit * (along * direction.y + across * direction.x)};
        };
        draw.AddLine(point(-.62f, 0), point(.55f, 0), magenta, unit * .18f);
        draw.AddPolyline(std::array<ImVec2, 3>{point(.04f, -.47f), point(.55f, 0), point(.04f, .47f)}.data(),
                         3, magenta, 0, unit * .18f);
        char text[32];
        std::snprintf(text, sizeof(text), "%+.3f\xC2\xB0", value);
        draw.AddText(ImGui::GetFont(), fontSize, {x + unit, y - fontSize * .5f}, magenta, text);
    };
    char status[96];
    std::snprintf(status, sizeof(status), "%s | %.3f\xC2\xB0 | %s", reference, delta.separation,
                  uncertain ? "Uncertain" : delta.withinTolerance() ? "Within 0.3\xC2\xB0" : "Adjust");
    const auto label = ImGui::GetFont()->CalcTextSizeA(unit, 10000, 0, status);
    draw.PushClipRect(pos, {pos.x + image.x, pos.y + image.y}, true);
    draw.AddRectFilled({mid - 11 * unit, y - 1.05f * unit}, {mid + 11 * unit, y + 2.05f * unit},
                       IM_COL32(6, 6, 12, 222), unit * .55f);
    axis(mid - 8.6f * unit, delta.azimuth, false);
    axis(mid + 1.1f * unit, delta.altitude, true);
    draw.AddText(ImGui::GetFont(), unit, {mid - label.x * .5f, y + .81f * unit},
                 IM_COL32(245, 240, 248, 255), status);
    draw.PopClipRect();
}
struct State {
    std::shared_ptr<zwo::Frame> frame;
    std::uint64_t revision{};
    bool connected{}, live{};
};
std::shared_ptr<zwo::Frame> readFitsPreview(const std::filesystem::path& file) {
    if (!fits::isFits(file)) {
        auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        struct Com {
            HRESULT hr;
            ~Com() {
                if (SUCCEEDED(hr)) CoUninitialize();
            }
        } com{hr};
        auto image = decodePreview(file);
        auto frame = std::make_shared<zwo::Frame>();
        frame->width = image.width;
        frame->height = image.height;
        frame->format = 1;
        frame->bytes.resize(std::size_t(image.width) * image.height * 3);
        for (std::size_t i = 0; i < frame->bytes.size() / 3; ++i)
            for (int c = 0; c < 3; ++c)
                frame->bytes[i * 3 + c] = image.rgba[i * 4 + 2 - c];
        return frame;
    }
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot load FITS preview");
    std::map<std::string, double> header;
    std::size_t cards = 0;
    for (;;) {
        char card[81]{};
        if (!input.read(card, 80)) throw std::runtime_error("Truncated FITS preview");
        ++cards;
        std::string text(card, 80);
        auto key = text.substr(0, 8);
        key.erase(key.find_last_not_of(' ') + 1);
        if (key == "END") break;
        if (text[8] == '=') try {
                header[key] = std::stod(text.substr(10));
            } catch (...) {
            }
        if (cards > 8192) throw std::runtime_error("FITS header exceeds limit");
    }
    if (header.at("BITPIX") != 16) return {};
    int width = int(header.at("NAXIS1")), height = int(header.at("NAXIS2"));
    if (width < 1 || height < 1 || std::uint64_t(width) * height > 100000000)
        throw std::runtime_error("FITS preview exceeds limit");
    input.seekg((cards * 80 + 2879) / 2880 * 2880);
    auto frame = std::make_shared<zwo::Frame>();
    frame->width = width;
    frame->height = height;
    frame->format = 2;
    frame->bytes.resize(std::size_t(width) * height * 2);
    double zero = header.contains("BZERO") ? header.at("BZERO") : 0,
           scale = header.contains("BSCALE") ? header.at("BSCALE") : 1;
    for (std::size_t i = 0; i < frame->bytes.size(); i += 2) {
        unsigned char b[2];
        if (!input.read(reinterpret_cast<char*>(b), 2)) throw std::runtime_error("Truncated FITS pixels");
        double physical = short((unsigned(b[0]) << 8) | b[1]) * scale + zero;
        auto value = static_cast<unsigned short>(std::clamp(physical, 0., 65535.));
        auto sample = i / 2;
        auto destination = (std::size_t(height - 1 - int(sample / width)) * width + sample % width) * 2;
        frame->bytes[destination] = value & 255;
        frame->bytes[destination + 1] = value >> 8;
    }
    return frame;
}
std::string utcText(std::chrono::system_clock::time_point time) {
    const auto seconds = std::chrono::floor<std::chrono::seconds>(time);
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(time - seconds).count();
    const auto value = std::chrono::system_clock::to_time_t(seconds);
    std::tm utc{};
    if (gmtime_s(&utc, &value) != 0) return {};
    std::ostringstream text;
    text << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
         << milliseconds << 'Z';
    return text.str();
}
std::string imageUtc(const std::filesystem::path& path) {
    if (!fits::isFits(path)) return {};
    const auto metadata = fits::readMetadata(path);
    const auto midpoint = metadata.find("DATE-AVG");
    if (midpoint == metadata.end() || midpoint->second.empty()) return {};
    auto value = midpoint->second;
    if (value.back() != 'Z') value += 'Z'; // FITS DATE-AVG is UTC.
    try {
        north::Observation time;
        north::utc(time, value);
        return value;
    } catch (const std::exception&) {
        return {};
    }
}
std::optional<std::string> choosePhotograph() {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return {};
    struct Com {
        HRESULT status;
        ~Com() { if (SUCCEEDED(status)) CoUninitialize(); }
    } com{initialized};
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return {};
    const COMDLG_FILTERSPEC filters[] = {{L"Astrophotography images", L"*.fits;*.fit;*.fts;*.cr2;*.jpeg;*.jpg;*.png;*.tiff;*.tif"},
                                         {L"All files", L"*.*"}};
    dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    dialog->SetOptions(FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    Microsoft::WRL::ComPtr<IShellItem> selection;
    PWSTR path{};
    if (FAILED(dialog->Show(GetActiveWindow())) || FAILED(dialog->GetResult(&selection)) ||
        FAILED(selection->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    const auto utf8 = std::filesystem::path(path).u8string();
    CoTaskMemFree(path);
    return std::string(utf8.begin(), utf8.end());
}
bool windowsSite(double& latitude, double& longitude, double& altitude) {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return false;
    struct Com {
        HRESULT status;
        ~Com() { if (SUCCEEDED(status)) CoUninitialize(); }
    } com{initialized};
    Microsoft::WRL::ComPtr<ILocation> location;
    Microsoft::WRL::ComPtr<ILocationReport> report;
    Microsoft::WRL::ComPtr<ILatLongReport> coordinates;
    double lat{}, lon{}, height{};
    if (FAILED(CoCreateInstance(__uuidof(Location), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&location))) ||
        FAILED(location->GetReport(__uuidof(ILatLongReport), &report)) || !report ||
        FAILED(report.As(&coordinates)) || FAILED(coordinates->GetLatitude(&lat)) ||
        FAILED(coordinates->GetLongitude(&lon)) || !std::isfinite(lat) || !std::isfinite(lon))
        return false;
    latitude = lat;
    longitude = lon;
    if (SUCCEEDED(coordinates->GetAltitude(&height)) && std::isfinite(height)) altitude = height;
    return true;
}
struct Workspace {
    Mailbox* mailbox{};
    Config config;
    std::uint64_t captureCommand{}, captureRevision{};
    const zwo::Frame* demoImageUploaded{};
    GLuint texture{};
    std::uint64_t revision{};
    int tw{}, th{};
    std::string source, solver, catalog, utcText, message;
    double latitude{41.9028}, longitude{12.4964}, height{}, roll{}, levelSigma{.1}, timeSigma{1}, fov{}, pressure{1013.25},
        temperature{10}, latitudeSigma{1. / 3600}, longitudeSigma{1. / 3600}, solveSigma{10. / 3600}, dut1{},
        humidity{.5};
    bool contract{}, rigid{}, originalGeometry{}, metadataVerified{}, parallelAxis{};
    bool guided{}, rechecking{};
    int measurement{};
    std::optional<double> previousError;
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
    ~Workspace() {
        cancel->store(true);
        if (solving.valid()) solving.wait();
    }
    bool pendingNorthSolve{}, solveAfterCapture{}, captureStarted{}, solveAttempted{};
    void capture(bool solveAfter, bool review = false);
    void finishWork();
    void pollCapture();
    std::future<std::string> solving;
    bool demoMode{}, plateOnly{true};
    std::optional<north::Pixel> solvedPole;
    std::optional<north::Wcs> solvedWcs;
    std::vector<north::NamedStar> namedStars;
    std::mutex progressMutex;
    std::string progress;
    std::chrono::steady_clock::time_point solveStarted;
    int demoDegrees{};
    std::string reportJson;
    std::shared_ptr<zwo::Frame> loadedFrame;
    std::optional<north::Result> result;
    bool reviewAfterCapture{}, openReview{}, reviewAwaiting{}, reviewingCapture{}, modalChecked{};
    bool automaticUtc{}, siteAttempted{}, siteFromWindows{};
    std::future<std::shared_ptr<zwo::Frame>> previewJob;
    std::shared_ptr<zwo::Frame> solvedPreview;
    std::string modalStatus;
    north::Observation observation(const std::string& epoch) const {
        north::Observation o;
        o.latitude = latitude;
        o.longitude = longitude;
        o.height = height;
        o.roll = roll;
        o.levelingSigma = levelSigma;
        o.timeSigma = timeSigma;
        o.pressure = pressure;
        o.temperature = temperature;
        o.dut1 = dut1;
        o.humidity = humidity;
        o.latitudeSigma = latitudeSigma;
        o.longitudeSigma = longitudeSigma;
        o.solveSigma = solveSigma;
        o.physicalContractConfirmed = contract;
        o.rigid = rigid;
        if (!epoch.empty()) north::utc(o, epoch);
        return o;
    }
    void check() const {
        if (!std::filesystem::is_regular_file(astro::pathFromUtf8(solver)))
            throw std::invalid_argument("Select the ASTAP executable.");
        if (!catalog.empty() && !std::filesystem::is_directory(astro::pathFromUtf8(catalog)))
            throw std::invalid_argument("Select the ASTAP catalog directory.");
        if (!(fov >= 0. && fov <= 180.)) throw std::invalid_argument("Field height must be between 0 and 180 degrees.");
        if (!std::filesystem::is_regular_file(astro::pathFromUtf8(source)))
            throw std::invalid_argument("Select an existing photograph.");
        if (plateOnly) {
            if (!utcText.empty()) observation(utcText);
            return;
        }
        if (parallelAxis && latitude <= 0)
            throw std::invalid_argument("North polar alignment requires a northern observing site.");
        if (demoMode)
            throw std::invalid_argument("Select a physical camera exposure for True North.");
        if (fits::isFits(astro::pathFromUtf8(source))) {
            const auto metadata = fits::readMetadata(astro::pathFromUtf8(source));
            if (metadata.contains("FLIP") && metadata.at("FLIP") != "0")
                throw std::invalid_argument("Disable ASI image flip and capture a new photograph.");
        }
        if (!contract || !rigid || !originalGeometry || !metadataVerified)
            throw std::invalid_argument("Verify the physical setup, original image and observer metadata below.");
        if (!std::isfinite(latitude) || !std::isfinite(longitude))
            throw std::invalid_argument("Enter the observer latitude and longitude.");
        if (utcText.empty()) throw std::invalid_argument("Enter the UTC exposure midpoint for this photograph.");
        north::validate({1, 1, 0, 0, {-.001, 0, 0, .001}, 2, 2}, observation(utcText));
    }
    void solve() {
        auto& w = *this;
        w.solveAttempted = true;
        w.guided = !w.plateOnly && w.parallelAxis;
        if (!w.rechecking) {
            w.measurement = 0;
            w.previousError.reset();
        }
        w.rechecking = false;
        w.result.reset();
        w.solvedPole.reset();
        w.solvedWcs.reset();
        w.reportJson.clear();
        if (!w.plateOnly && !w.metadataVerified) {
            w.message = "Verify site coordinates and exposure-midpoint UTC for this image";
            return;
        }
        if (!w.plateOnly && !w.originalGeometry) {
            w.message = "Confirm original image geometry before compass analysis";
            return;
        }
        auto source = w.source;
        auto solver = w.solver, catalog = w.catalog;
        north::Observation o;
        const bool hasEpoch = !w.utcText.empty();
        try {
            if (!w.plateOnly) w.check();
            o = w.observation(w.utcText);
            if (!w.plateOnly) north::validate({1, 1, 0, 0, {-.001, 0, 0, .001}, 2, 2}, o);
        } catch (const std::exception& e) {
            w.message = e.what();
            return;
        }
        auto fov = w.fov;
        const bool plateOnly = w.plateOnly;
        const bool polarFirst = !plateOnly || (hasEpoch && !w.automaticUtc);
        w.solvedPole.reset();
        w.solveStarted = std::chrono::steady_clock::now();
        {
            std::lock_guard lock(w.progressMutex);
            w.progress = "Starting fresh solve";
        }
        w.cancel->store(false);
        auto cancel = w.cancel;
        w.result.reset();
        w.reportJson.clear();
        w.solvedPreview.reset();
        w.solving = std::async(std::launch::async, [=, &w]() {
            try {
                std::filesystem::path image = astro::pathFromUtf8(source);
                w.solvedPreview = readFitsPreview(image);
                StackOptions options;
                options.solverExecutable = solver;
                options.solverDatabase = catalog;
                options.solverFov = fov;
                auto status = [&w](const std::string& phase) {
                    std::lock_guard lock(w.progressMutex);
                    w.progress = phase;
                };
                auto stopped = [cancel] { return cancel->load(); };
                struct TemporaryFits {
                    std::filesystem::path file;
                    ~TemporaryFits() {
                        std::error_code error;
                        if (!file.empty()) std::filesystem::remove(file, error);
                    }
                } temporary;
                auto extension = image.extension().wstring();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
                if (extension == L".cr2") {
                    status("Preparing full-resolution Canon RAW");
                    const auto raw = stacking::decodeRaw(image, 2048);
                    const auto luminance = stacking::luminance(raw);
                    std::vector<std::uint8_t> pixels(luminance.size() * 2);
                    for (std::size_t i = 0; i < luminance.size(); ++i) {
                        const auto value = static_cast<unsigned>(std::clamp(luminance[i], 0.f, 1.f) * 65535.f);
                        pixels[2 * i] = static_cast<std::uint8_t>(value);
                        pixels[2 * i + 1] = static_cast<std::uint8_t>(value >> 8);
                    }
                    static std::atomic_uint64_t serial{};
                    temporary.file = std::filesystem::temp_directory_path() /
                        ("AstroPhoto-canon-plate-" + std::to_string(GetCurrentProcessId()) + "-" +
                         std::to_string(++serial) + ".fits");
                    fits::writeRaw16(temporary.file, raw.width, raw.height, pixels, {});
                    image = temporary.file;
                }
                auto solved = polarFirst ? north::solvePolarField(image, options, stopped, status)
                                         : stacking::solvePlate(image, options, stopped, status);
                if (!solved.solved && !stopped()) {
                    auto fallback = polarFirst ? stacking::solvePlate(image, options, stopped, status)
                                               : north::solvePolarField(image, options, stopped, status);
                    if (fallback.solved) solved = std::move(fallback);
                    else solved.detail = "No matching star field. " + solved.detail + " / " + fallback.detail;
                }
                if (!solved.solved) throw std::runtime_error(stopped() ? "Solve cancelled" : solved.detail);
                int width = solved.width, height = solved.height;
                if (width < 2 || height < 2) throw std::runtime_error("ASTAP did not return image dimensions");
                auto& m = solved.wcs;
                north::Wcs wc{m.at("CRPIX1"),
                              m.at("CRPIX2"),
                              m.at("CRVAL1"),
                              m.at("CRVAL2"),
                              {m.at("CD1_1"), m.at("CD1_2"), m.at("CD2_1"), m.at("CD2_2")},
                              width,
                              height};

                w.solvedPole = hasEpoch ? north::celestialPole(wc, o) : std::nullopt;
                auto field = north::fieldOfView(wc);
                w.solvedWcs = wc;
                auto stars = nlohmann::json::array();
                w.namedStars = north::namedStarsInField(wc);
                for (const auto& star : w.namedStars)
                    stars.push_back({{"name", star.name}, {"x", star.position.x}, {"y", star.position.y}});
                if (plateOnly) {
                    auto pole = w.solvedPole;
                    const auto centre = north::skyAt(wc, {(width + 1) * .5, (height + 1) * .5});
                    w.reportJson = nlohmann::json{
                        {"mode", "plate_only"},
                        {"solver_detail", solved.detail},
                        {"ra_deg", centre.ra},
                        {"dec_deg", centre.dec},
                        {"fov_width_deg", field[0]},
                        {"fov_height_deg", field[1]},
                        {"width", width},
                        {"height", height},
                        {"pole", pole ? nlohmann::json{{"x", pole->x}, {"y", pole->y}} : nlohmann::json(nullptr)},
                        {"geographic_bearing", nullptr},
                        {"named_stars", stars},
                        {"physical_contract_verified",
                         false}}.dump();
                    std::ostringstream text;
                    text << "Solved field: " << field[0] << " x " << field[1] << " degrees.\n";
                    if (pole) text << "Pole of declared epoch: " << pole->x << ", " << pole->y << " FITS pixels.\n";
                    text << "Centre RA " << centre.ra << "°, Dec " << centre.dec << "°.";
                    return text.str();
                }
                auto r = north::calculate(wc, o);
                w.solvedPole = r.pole;
                w.result = r;
                auto pixel = [](auto p) -> nlohmann::json {
                    return p ? nlohmann::json{{"x", p->x}, {"y", p->y}} : nlohmann::json(nullptr);
                };
                w.reportJson = nlohmann::json{
                    {"azimuth", r.centre.azimuth},
                    {"pole_correction", {{"azimuth_deg", r.correction.azimuth},
                                         {"altitude_deg", r.correction.altitude},
                                         {"error_deg", r.correction.separation},
                                         {"within_tolerance", r.correction.withinTolerance()},
                                         {"axis_confirmed", w.guided}}},
                    {"altitude", r.centre.altitude},
                    {"uncertainty", r.uncertaintyDegrees},
                    {"pole", pixel(r.pole)},
                    {"north_horizon", pixel(r.northHorizon)},
                    {"named_stars", stars},
                    {"width", width},
                    {"height",
                     height}}.dump();

                std::ostringstream text;
                text << "Optical azimuth: " << r.centre.azimuth << " deg; altitude: " << r.centre.altitude
                     << " deg\nEstimated uncertainty: " << r.uncertaintyDegrees << " deg\n"
                     << r.warnings;
                if (r.pole) text << "\nCelestial pole (FITS pixels): " << r.pole->x << ", " << r.pole->y;
                if (r.northHorizon)
                    text << "\nNorth horizon (FITS pixels): " << r.northHorizon->x << ", " << r.northHorizon->y;
                return text.str();
            } catch (const std::exception& e) {
                w.solvedWcs.reset();
                w.solvedPole.reset();
                w.result.reset();
                return std::string(e.what());
            }
        });
    }
    void upload(const State& s) {
        if (!s.frame || s.revision == revision) return;
        auto& f = *s.frame;
        int bpp = f.format == 2 ? 2 : f.format == 1 ? 3 : 1;
        if (f.bytes.size() != std::size_t(f.width) * f.height * bpp) return;
        double scale = std::min(1., 1600. / std::max(f.width, f.height));
        tw = std::max(1, int(f.width * scale));
        th = std::max(1, int(f.height * scale));
        std::vector<unsigned char> rgb(std::size_t(tw) * th * 3);
        double black = 0, white = 65535;
        if (bpp == 2) {
            std::vector<unsigned short> samples;
            for (std::size_t i = 0; i + 1 < f.bytes.size();
                 i += std::max(std::size_t(2), (f.bytes.size() / 32768) & ~std::size_t(1)))
                samples.push_back(static_cast<unsigned short>(f.bytes[i] | (unsigned(f.bytes[i + 1]) << 8)));
            std::sort(samples.begin(), samples.end());
            if (!samples.empty()) {
                black = samples[samples.size() / 100];
                white = std::max(black + 1., double(samples[samples.size() * 999 / 1000]));
            }
        }
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) {
                auto p = (std::size_t(y * f.height / th) * f.width + x * f.width / tw) * bpp;
                for (int c = 0; c < 3; ++c)
                    rgb[(std::size_t(y) * tw + x) * 3 + c] =
                        bpp == 2
                            ? static_cast<unsigned char>(std::clamp(
                                  ((f.bytes[p] | (unsigned(f.bytes[p + 1]) << 8)) - black) / (white - black) * 255., 0.,
                                  255.))
                        : bpp == 3 ? f.bytes[p + 2 - c]
                                   : f.bytes[p];
            }
        if (!texture) glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, tw, th, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        revision = s.revision;
    }
};
}  // namespace
Workspace& workspace() {
    static Workspace w;
    return w;
}
std::filesystem::path applicationFolder() {
    wchar_t path[32768];
    auto count = GetModuleFileNameW(nullptr, path, 32768);
    if (!count || count == 32768) throw std::runtime_error("Cannot locate application folder");
    return std::filesystem::path(path).parent_path();
}
void setSolverDefaults(Workspace& w) {
    const auto root = applicationFolder();
    w.solver = (root / "dependencies" / "astap" / "astap.exe").string();
    w.catalog = (root / "dependencies" / "astap").string();
    if (!std::filesystem::exists(w.solver)) {
        w.solver = (std::filesystem::current_path() / "external" / "astap" / "astap.exe").string();
        w.catalog = (std::filesystem::current_path() / "external" / "astap").string();
    }
}
void loadDemo(int n) {
    if (n < 1 || n > 3) throw std::invalid_argument("Demo field must be 1, 2 or 3 degrees");
    auto& w = workspace();
    if (w.solving.valid() || w.pendingNorthSolve) throw std::logic_error("True North is busy");
    auto root = applicationFolder();
    const char* names[] = {"Screenshot 2026-11-22 184047.png", "Screenshot 2026-11-22 184052.png",
                           "Screenshot 2026-11-22 184056.png"};
    auto file = root / "examples" / "true-north" / names[n - 1];
    if (!std::filesystem::exists(file)) file = std::filesystem::current_path() / "demo_photo" / names[n - 1];
    w.result.reset();
    w.solvedPole.reset();
    w.solvedWcs.reset();
    w.solveAttempted = false;
    w.reportJson.clear();
    w.loadedFrame.reset();
    w.tw = w.th = 0;
    w.source = file.string();
    setSolverDefaults(w);
    w.demoMode = true;
    w.plateOnly = true;
    w.demoDegrees = n;
    w.utcText = "2026-11-22T00:00:00Z";  // Declared projection epoch only, never claimed as exposure metadata.
    w.fov = 0;
    w.contract = w.rigid = w.originalGeometry = w.metadataVerified = false;
    w.message = "User-supplied planetarium screenshot: fresh solve required; geographic compass disabled";
}

void bindNorthCamera(Mailbox& mailbox, const Config& config) {
    auto& w = workspace();
    w.mailbox = &mailbox;
    w.config = config;
    if (w.solver.empty()) setSolverDefaults(w);
}
void Workspace::capture(bool solveAfter, bool review) {
    if (!mailbox || pendingNorthSolve || solving.valid() || reviewAwaiting) return;
    const auto snapshot = mailbox->snapshot();
    if (!snapshot.connected) {
        message = "Connect a camera first";
        return;
    }
    const bool asi = snapshot.cameraModule.id == "zwo_asi";
    if (solveAfter && !plateOnly && (!contract || !rigid || !originalGeometry || !metadataVerified)) {
        message = "Verify physical section 3.6 and observer metadata first";
        return;
    }
    Command command;
    command.action = Action::CaptureSingle;
    command.config = config;
    command.config.singleCapture.count = 1;
    command.config.singleCapture.scientificRaw = asi;
    command.config.singleCapture.type = FrameType::Light;
    if (asi) {
        command.config.saveDestination = SaveDestination::PcOnly;
        command.config.singleCapture.bulb = false;
        command.config.singleCapture.settings.clear();
    }
    solveStarted = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(progressMutex);
        progress = "Waiting for capture and download";
    }
    captureRevision = snapshot.lastCapture.revision;
    captureCommand = mailbox->submit(std::move(command));
    solveAfterCapture = solveAfter;
    reviewAfterCapture = review;
    utcText.clear();
    automaticUtc = false;
    solveAttempted = solveAfter && plateOnly;
    pendingNorthSolve = true;
    captureStarted = false;
    demoMode = false;
    result.reset();
    solvedPole.reset();
    solvedWcs.reset();
    reportJson.clear();
    message.clear();
}

void Workspace::pollCapture() {
    if (!pendingNorthSolve || !mailbox) return;
    const auto snapshot = mailbox->snapshot();
    const auto response = mailbox->result(captureCommand);
    captureStarted |= response && response->finished && snapshot.progress.state == SequenceState::Running;
    if (response && response->finished && !response->error.empty()) {
        pendingNorthSolve = false;
        message = response->error;
    } else if (snapshot.lastCapture.revision > captureRevision && !snapshot.lastCapture.files.empty()) {
        pendingNorthSolve = false;
        const auto& file = snapshot.lastCapture.files.front();
        const auto utf8 = file.u8string();
        source.assign(utf8.begin(), utf8.end());
        try {
            utcText = imageUtc(file);
            if (utcText.empty() && snapshot.lastCapture.exposureMidpoint) {
                utcText = astro::ui::utcText(*snapshot.lastCapture.exposureMidpoint);
                timeSigma = std::max(1., timeSigma);
            }
            automaticUtc = !utcText.empty();
            if (solveAfterCapture && !plateOnly && utcText.empty()) {
                openReview = reviewAwaiting = true;
                message = "Enter the new exposure midpoint to recheck.";
            } else if (solveAfterCapture) {
                solve();
            } else {
                previewJob = std::async(std::launch::async, [file] { return readFitsPreview(file); });
                openReview = reviewAfterCapture;
                reviewAwaiting = reviewAfterCapture;
                message = reviewAfterCapture ? "Photograph captured. Review solve options." : "Photograph captured";
            }
        } catch (const std::exception& e) {
            message = e.what();
        }
    } else if (!snapshot.connected ||
               (response && response->finished &&
                (snapshot.progress.state == SequenceState::Error ||
                 (captureStarted && snapshot.progress.state == SequenceState::Idle)))) {
        pendingNorthSolve = false;
        message = "Capture ended without a downloaded image";
    }
}

void Workspace::finishWork() {
    if (previewJob.valid() && previewJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto preview = previewJob.get();
            if (!solving.valid()) {
                loadedFrame = std::move(preview);
                demoImageUploaded = nullptr;
            }
        } catch (const std::exception& e) {
            if (!solving.valid()) message = e.what();
        }
    }
    if (solving.valid() && solving.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        message = solving.get();
        if (result) ++measurement;
        if (!solvedPreview) {
            loadedFrame.reset();
            demoImageUploaded = nullptr;
            tw = th = 0;
        } else {
            loadedFrame = std::move(solvedPreview);
            demoImageUploaded = nullptr;
        }
    }
}

void updateNorthCapture() {
    auto& w = workspace();
    w.finishWork();
    w.pollCapture();
}

void zwoNorthWorkspace() {
    auto& w = workspace();
    State s;
    Snapshot snapshot;
    if (w.mailbox) {
        snapshot = w.mailbox->snapshot();
        s.connected = snapshot.connected && snapshot.cameraModule.id == "zwo_asi";
        s.live = snapshot.liveView;
        if (s.connected && !snapshot.frame.jpeg.empty() && snapshot.frame.revision != w.revision) {
            auto pixels = decodeImage(snapshot.frame.jpeg);
            s.frame = std::make_shared<zwo::Frame>();
            s.frame->width = pixels.width;
            s.frame->height = pixels.height;
            s.frame->format = 1;
            s.frame->bytes.resize(std::size_t(pixels.width) * pixels.height * 3);
            for (std::size_t i = 0; i < s.frame->bytes.size() / 3; ++i)
                for (int c = 0; c < 3; ++c)
                    s.frame->bytes[i * 3 + c] = pixels.rgba[i * 4 + 2 - c];
            s.revision = snapshot.frame.revision;
        }
    }
    w.finishWork();
    if (w.loadedFrame) {
        State shown = s;
        shown.frame = w.loadedFrame;
        shown.revision = 1000000 + w.revision + 1;
        if (w.demoImageUploaded != w.loadedFrame.get()) {
            w.upload(shown);
            w.demoImageUploaded = w.loadedFrame.get();
        }
    } else if (w.solving.valid() || !w.loadedFrame)
        w.upload(s);
    const bool busy = w.solving.valid() || w.pendingNorthSolve;

    ImGui::TextWrapped(
        "True North: red marks the north horizon. Purple marks the celestial pole. Mount guidance requires a camera parallel to the polar axis.");
    if (busy) {
        {
            std::lock_guard lock(w.progressMutex);
            ImGui::TextWrapped("%s", w.progress.c_str());
        }
        ImGui::Text("Elapsed %.1f s",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - w.solveStarted).count());
        if (w.solving.valid()) {
            ImGui::SameLine();
            if (ImGui::Button("Cancel solve")) w.cancel->store(true);
        }
        const float pulse = static_cast<float>(std::fmod(ImGui::GetTime(), 1.5) / 1.5);
        ImGui::ProgressBar(-pulse - .01f, {-1, 0}, "");
    } else if (!w.message.empty())
        ImGui::TextWrapped("%s%s", w.reportJson.empty() && w.solveAttempted ? "Plate solve failed: " : "",
                           w.message.c_str());
    const float unit = ImGui::GetFontSize();
    const bool narrow = ImGui::GetContentRegionAvail().x < unit * 65;
    const auto room = ImGui::GetContentRegionAvail();
    const float previewWidth = narrow ? 0.f : room.x - unit * 30 - ImGui::GetStyle().ItemSpacing.x;
    const float previewHeight = narrow ? std::max(unit * 8, room.y * .55f) : 0.f;
    ImGui::BeginChild("ASI preview", {previewWidth, previewHeight}, ImGuiChildFlags_Borders);
    if (w.texture && w.tw > 0) {
        auto size = ImGui::GetContentRegionAvail();
        float scale = std::min(size.x / w.tw, size.y / w.th);
        auto pos = ImGui::GetCursorScreenPos();
        ImVec2 imageSize{w.tw * scale, w.th * scale};
        ImGui::Image(static_cast<ImTextureID>(w.texture), imageSize);
        auto* draw = ImGui::GetWindowDrawList();
        if (w.demoMode)
            draw->AddText({pos.x + 8, pos.y + 8}, IM_COL32(255, 200, 70, 255),
                          "PLANETARIUM INPUT - NOT A PHYSICAL COMPASS VALIDATION");
        if (!w.solving.valid() && w.loadedFrame) {
            ImVec2 centre{pos.x + imageSize.x * .5f, pos.y + imageSize.y * .5f};
            auto mark = [&](const std::optional<north::Pixel>& point, const char* label, ImU32 color) {
                if (!point) return;
                const int width = w.solvedWcs ? w.solvedWcs->width : w.loadedFrame->width;
                const int height = w.solvedWcs ? w.solvedWcs->height : w.loadedFrame->height;
                double dx = (point->x - (width + 1) * .5) * imageSize.x / width,
                       dy = -(point->y - (height + 1) * .5) * imageSize.y / height;
                const bool outside = std::abs(dx) > imageSize.x * .5 || std::abs(dy) > imageSize.y * .5;
                double k = outside ? std::min({1., imageSize.x * .43 / std::max(.001, std::abs(dx)),
                                     imageSize.y * .43 / std::max(.001, std::abs(dy))}) : 1.;
                ImVec2 end{centre.x + float(k * dx), centre.y + float(k * dy)};
                draw->AddLine(centre, end, color, 2);
                draw->AddCircleFilled(end, 7, color, 24);
                draw->AddCircle(end, 9, IM_COL32(0, 0, 0, 255), 24, 2);
                draw->AddText({end.x + 8, end.y}, color, label);
                if (k < 1)
                    draw->AddText({end.x + 8, end.y + ImGui::GetFontSize()}, color, "OUTSIDE FRAME - direction only");
            };
            if (w.solvedWcs) {
                const auto& wc = *w.solvedWcs;
                const auto sky = north::skyAt(wc, {(wc.width + 1) * .5, (wc.height + 1) * .5});
                const float length = std::min(imageSize.x, imageSize.y) * .16f;
                const auto color = IM_COL32(115, 235, 255, 255);
                auto direction = [&](north::Sky target, const char* label) {
                    const auto pixel = north::pixelAt(wc, target);
                    if (!pixel) return;
                    const float x = float((pixel->x - (wc.width + 1) * .5) * imageSize.x / wc.width);
                    const float y = float(((wc.height + 1) * .5 - pixel->y) * imageSize.y / wc.height);
                    const float norm = std::hypot(x, y);
                    if (norm < .001f) return;
                    const ImVec2 end{centre.x + length * x / norm, centre.y + length * y / norm};
                    draw->AddLine(centre, end, color, 2);
                    draw->AddText({end.x + 4, end.y + 4}, color, label);
                };
                draw->AddCircle(centre, 8, color, 24, 2);
                direction({sky.ra, std::min(89.99999, sky.dec + .001)}, "N (celestial)");
                direction({sky.ra + .001, sky.dec}, "E");
                char line[128];
                std::snprintf(line, sizeof(line), "PLATE SOLVED   RA %.5f deg   Dec %+.5f deg", sky.ra, sky.dec);
                const auto textSize = ImGui::CalcTextSize(line);
                draw->AddRectFilled({pos.x + 6, pos.y + 6}, {pos.x + textSize.x + 22, pos.y + textSize.y + 18},
                                    IM_COL32(0, 0, 0, 220), 4);
                draw->AddText({pos.x + 14, pos.y + 12}, color, line);
                const auto starColor = IM_COL32(255, 222, 130, 255);
                using LabelBounds = std::array<float, 4>;
                std::vector<LabelBounds> occupied{{pos.x + 6, pos.y + 6, pos.x + textSize.x + 22,
                                                   pos.y + textSize.y + 18}};
                draw->PushClipRect(pos, {pos.x + imageSize.x, pos.y + imageSize.y}, true);
                for (const auto& star : w.namedStars) {
                    const ImVec2 point{pos.x + float((star.position.x - .5) / wc.width) * imageSize.x,
                                       pos.y + float((wc.height + .5 - star.position.y) / wc.height) * imageSize.y};
                    const auto* name = star.name.data();
                    const auto* end = name + star.name.size();
                    const auto labelSize = ImGui::CalcTextSize(name, end);
                    const float x = point.x + 8 + labelSize.x <= pos.x + imageSize.x
                                        ? point.x + 8 : point.x - 8 - labelSize.x;
                    const float y = std::clamp(point.y - labelSize.y * .5f, pos.y,
                                               pos.y + std::max(0.f, imageSize.y - labelSize.y));
                    const LabelBounds bounds{x - 2, y - 1, x + labelSize.x + 2, y + labelSize.y + 1};
                    if (bounds[0] < pos.x || bounds[2] > pos.x + imageSize.x ||
                        std::any_of(occupied.begin(), occupied.end(), [&](const LabelBounds& other) {
                            return bounds[0] < other[2] && bounds[2] > other[0] &&
                                   bounds[1] < other[3] && bounds[3] > other[1];
                        })) continue;
                    occupied.push_back(bounds);
                    draw->AddCircle(point, 4, starColor, 16, 1.5f);
                    draw->AddRectFilled({bounds[0], bounds[1]}, {bounds[2], bounds[3]}, IM_COL32(0, 0, 0, 190), 2);
                    draw->AddText({x, y}, starColor, name, end);
                }
                draw->PopClipRect();
            } else if (w.solveAttempted && !busy && !w.message.empty()) {
                const char* text = "PLATE SOLVE FAILED";
                const auto bounds = ImGui::CalcTextSize(text);
                draw->AddRectFilled({pos.x + 6, pos.y + 6}, {pos.x + bounds.x + 22, pos.y + bounds.y + 18},
                                    IM_COL32(0, 0, 0, 220), 4);
                draw->AddText({pos.x + 14, pos.y + 12}, IM_COL32(255, 170, 90, 255), text);
            } else if (w.solvedPole) {
                draw->AddCircle(centre, 5, IM_COL32(255, 255, 255, 255), 16, 1);
                draw->AddText({centre.x + 8, centre.y + 12}, IM_COL32(255, 255, 255, 255), "IMAGE CENTER");
            }
            if (w.result) mark(w.result->northHorizon, "TRUE NORTH HORIZON", IM_COL32(255, 80, 80, 255));
            mark(w.solvedPole, "CELESTIAL AXIS / POLE", IM_COL32(225, 40, 255, 255));
            if (w.result && w.result->centre.altitude < 89 && w.latitude > 0) {
                const auto& delta = w.result->correction;
                const bool uncertain = w.result->uncertaintyDegrees > north::PoleCorrection::tolerance ||
                                       w.result->centre.altitude < 10;
                drawPoleGuidance(*draw, pos, imageSize, delta, w.guided ? "Mount" : "Camera", uncertain);
            } else if (!w.result && w.solvedWcs && w.solvedPole) {
                const auto offset = north::imagePoleOffset(*w.solvedWcs, *w.solvedPole);
                drawPoleGuidance(*draw, pos, imageSize, offset, "Image", false);
            }
        }
        ImGui::TextDisabled(
            "Display preview. Purple: celestial axis. White: image centre. Original files remain unchanged.");
    } else
        ImGui::TextWrapped("Capture or load a photograph to preview it here.");
    ImGui::EndChild();
    if (!narrow) ImGui::SameLine();
    ImGui::BeginChild("ZWO and north controls", {narrow ? 0.f : unit * 30, narrow ? std::max(unit * 6, ImGui::GetContentRegionAvail().y) : 0.f},
                      ImGuiChildFlags_Borders);
    ImGui::PushItemWidth(unit * 12);
    ImGui::SeparatorText("Plate solve");
    ImGui::BeginDisabled(busy);
    if (ImGui::CollapsingHeader("Sample images")) {
        for (int n : {1, 2, 3}) {
            ImGui::PushID(n);
            if (ImGui::Button(("User image " + std::to_string(n)).c_str())) {
                loadDemo(n);
                w.solve();
            }
            ImGui::PopID();
        }
    }
    if (w.demoMode) {
        ImGui::TextWrapped(
            "User-provided planetarium screenshot. FOV is measured only after a successful solve. No physical compass "
            "validation.");
        if (ImGui::Button("Exit demo / real observation")) {
            w.demoMode = false;
            w.contract = w.rigid = w.metadataVerified = w.originalGeometry = false;
            w.loadedFrame.reset();
            w.result.reset();
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(busy);
    auto openOptions = [&](bool captured) {
        w.reviewingCapture = captured;
        w.modalChecked = false;
        w.modalStatus.clear();
        if (!captured && w.utcText.empty()) {
            try { w.utcText = imageUtc(astro::pathFromUtf8(w.source)); w.automaticUtc = !w.utcText.empty(); }
            catch (const std::exception&) {}
        }
        if (!w.plateOnly && !w.siteAttempted) {
            w.siteAttempted = true;
            w.siteFromWindows = windowsSite(w.latitude, w.longitude, w.height);
        }
        ImGui::OpenPopup("Solve options");
    };
    if (ImGui::Button("Solve loaded image")) {
        w.rechecking = false;
        openOptions(false);
    }
    ImGui::BeginDisabled(!snapshot.connected || snapshot.recording.active || snapshot.recording.finishing);
    if (ImGui::Button("Capture photograph")) w.capture(false);
    if (ImGui::Button("Capture and solve")) {
        w.rechecking = false;
        w.capture(false, true);
    }
    if (!busy && !w.reviewAwaiting && w.result && w.guided) {
        const auto& correction = w.result->correction;
        ImGui::Text("Measurement %d | Error %.3f deg", w.measurement, correction.separation);
        if (w.previousError) ImGui::Text("Previous error %.3f deg", *w.previousError);
        ImGui::TextWrapped(correction.withinTolerance()
            ? "Hold still and recheck to confirm."
            : "Adjust the base, then hold still. Keep the camera parallel and level.");
        if (ImGui::Button("Recheck True North")) {
            w.previousError = correction.separation;
            w.rechecking = true;
            w.plateOnly = false;
            w.capture(true);
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (w.openReview) { w.openReview = false; openOptions(true); }
    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize({std::min(unit * 53, viewport->WorkSize.x * .95f),
                              std::min(unit * 42, viewport->WorkSize.y * .90f)}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Solve options", nullptr)) {
        if (w.reviewingCapture && !w.reviewAwaiting) ImGui::CloseCurrentPopup();
        const auto footer = ImGui::GetFrameHeightWithSpacing() * 3;
        ImGui::BeginChild("Options", {0, -footer});
        ImGui::PushItemWidth(-unit * 19);
        bool edited = ImGui::Checkbox("Plate solve only", &w.plateOnly);
        if (edited && !w.plateOnly && !w.siteAttempted) {
            w.siteAttempted = true;
            w.siteFromWindows = windowsSite(w.latitude, w.longitude, w.height);
        }
        if (w.reviewingCapture) {
            ImGui::TextWrapped("%s", astro::pathFromUtf8(w.source).filename().string().c_str());
        } else {
            if (ImGui::InputText("Image file", &w.source)) {
                edited = true;
                w.demoMode = false;
                w.utcText.clear();
                w.automaticUtc = false;
            }
            if (ImGui::Button("Browse...")) {
                if (auto file = choosePhotograph()) {
                    w.source = *file;
                    w.automaticUtc = false;
                    w.demoMode = false;
                    edited = true;
                    try { w.utcText = imageUtc(astro::pathFromUtf8(w.source)); w.automaticUtc = !w.utcText.empty(); }
                    catch (const std::exception&) { w.utcText.clear(); }
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Read image UTC")) {
                w.automaticUtc = false;
                try { w.utcText = imageUtc(astro::pathFromUtf8(w.source)); w.automaticUtc = !w.utcText.empty(); }
                catch (const std::exception&) { w.utcText.clear(); }
                edited = true;
            }
        }
        edited |= ImGui::InputText("ASTAP executable", &w.solver);
        edited |= ImGui::InputText("ASTAP catalog", &w.catalog);
        edited |= ImGui::InputDouble("Field height (0 = auto)", &w.fov);
        if (!w.plateOnly) {
            ImGui::SeparatorText("True North");
            if (!w.automaticUtc) {
                edited |= ImGui::InputText("Exposure midpoint UTC", &w.utcText);
                ImGui::TextDisabled("Format: YYYY-MM-DDTHH:MM:SSZ");
            }
            if (ImGui::Button("Read Windows location")) {
                edited = true;
                w.siteAttempted = true;
                w.siteFromWindows = windowsSite(w.latitude, w.longitude, w.height);
                if (!w.siteFromWindows)
                    ImGui::OpenPopup("Windows location unavailable");
            }
            if (ImGui::BeginPopup("Windows location unavailable")) {
                ImGui::TextWrapped("Windows did not provide a location. Enter the observer coordinates below.");
                ImGui::EndPopup();
            }
            ImGui::TextWrapped("Decimal degrees: north and east are positive. Rome example: 41.9028, 12.4964.");
            if (!w.siteFromWindows)
                ImGui::TextDisabled("Verify these values for your observation site.");
            edited |= ImGui::InputDouble("Latitude (deg)", &w.latitude, 0, 0, "%.7f");
            edited |= ImGui::InputDouble("Longitude (deg)", &w.longitude, 0, 0, "%.7f");
            edited |= ImGui::InputDouble("WGS84 height (m)", &w.height);
            edited |= ImGui::InputDouble("Known roll (degrees)", &w.roll);
            if (ImGui::CollapsingHeader("Atmosphere and uncertainties")) {
                edited |= ImGui::InputDouble("Level uncertainty (degrees)", &w.levelSigma);
                edited |= ImGui::InputDouble("Clock uncertainty (seconds)", &w.timeSigma);
                edited |= ImGui::InputDouble("Pressure (hPa)", &w.pressure);
                edited |= ImGui::InputDouble("Temperature (C)", &w.temperature);
                edited |= ImGui::InputDouble("Relative humidity (0..1)", &w.humidity);
                edited |= ImGui::InputDouble("DUT1 UT1-UTC (s)", &w.dut1);
                edited |= ImGui::InputDouble("Latitude uncertainty (deg)", &w.latitudeSigma, 0, 0, "%.6f");
                edited |= ImGui::InputDouble("Longitude uncertainty (deg)", &w.longitudeSigma, 0, 0, "%.6f");
                edited |= ImGui::InputDouble("Solve uncertainty (deg)", &w.solveSigma, 0, 0, "%.6f");
            }
            ImGui::TextWrapped("Level the camera and base, keep the rig fixed, and use an upright landscape image "
                               "with original geometry and no mirror or flip.");
            edited |= ImGui::Checkbox("I verified the physical setup", &w.contract);
            edited |= ImGui::Checkbox("The camera and base stayed fixed", &w.rigid);
            edited |= ImGui::Checkbox("The image geometry is original", &w.originalGeometry);
            edited |= ImGui::Checkbox("The observer data match this exposure", &w.metadataVerified);
            edited |= ImGui::Checkbox("Camera parallel to polar axis (mount guidance)", &w.parallelAxis);
            if (w.parallelAxis)
                ImGui::TextWrapped("Face north. Adjust the mount base in azimuth and altitude, keeping RA and Dec locked. Target error <= 0.3 deg.");
        }
        ImGui::PopItemWidth();
        ImGui::EndChild();
        if (edited) {
            w.modalChecked = false;
            w.modalStatus.clear();
            // The previous correction belongs to the old site, timestamp and geometry.
            w.guided = false;
            w.result.reset();
            w.solvedPole.reset();
            w.solvedWcs.reset();
            w.reportJson.clear();
            w.solveAttempted = false;
        }
        auto checkOptions = [&] {
            try {
                w.check();
                w.modalChecked = true;
                w.modalStatus = "Checks passed.";
            } catch (const std::exception& e) {
                w.modalChecked = false;
                w.modalStatus = e.what();
            }
        };
        if (ImGui::Button("Check")) checkOptions();
        ImGui::SameLine();
        ImGui::BeginDisabled(!w.modalChecked || busy);
        if (ImGui::Button("OK")) {
            checkOptions();
            if (w.modalChecked) {
                w.reviewAwaiting = false;
                w.solve();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { w.rechecking = false; w.reviewAwaiting = false; ImGui::CloseCurrentPopup(); }
        if (!w.modalStatus.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, w.modalChecked ? ImVec4(.6f, .9f, .7f, 1)
                                                                : ImVec4(1, .7f, .35f, 1));
            ImGui::TextWrapped("%s", w.modalStatus.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::EndPopup();
    }
    ImGui::PopItemWidth();
    ImGui::EndChild();
}
std::string zwoNorthControl(const std::string& request) {
    using J = nlohmann::json;
    auto p = J::parse(request);
    auto action = p.at("action").get<std::string>();
    auto& w = workspace();
    w.finishWork();
    w.pollCapture();
    if (action == "capture_review") {
        w.capture(false, true);
    } else if (action == "capture_plate") {
        if (w.reviewAwaiting) throw std::logic_error("Finish or cancel the pending solve review on the PC");
        if (w.solving.valid() || w.pendingNorthSolve) throw std::logic_error("Plate solve is busy");
        const auto fov = p.value("fov", 0.);
        if (!(fov >= 0. && fov <= 180.)) throw std::invalid_argument("Invalid field of view");
        w.plateOnly = true;
        w.fov = fov;
        w.capture(true);
    } else if (action == "demo") {
        loadDemo(p.at("degrees"));
        if (p.value("run", true)) w.solve();
    } else if (action == "solve") {
        if (w.solving.valid() || w.pendingNorthSolve) throw std::logic_error("True North is busy");
        w.rechecking = false;
        w.parallelAxis = false;
        if (p.contains("options")) {
            auto& o = p.at("options");
            if (!o.is_object()) throw std::invalid_argument("True North options must be an object");
            for (auto i = o.begin(); i != o.end(); ++i) {
                auto key = i.key();
                if (key == "file")
                    w.source = i.value().get<std::string>();
                else if (key == "solver")
                    w.solver = i.value().get<std::string>();
                else if (key == "catalog")
                    w.catalog = i.value().get<std::string>();
                else if (key == "epoch_utc")
                    w.utcText = i.value().get<std::string>();
                else if (key == "fov")
                    w.fov = i.value().get<double>();
                else if (key == "plate_only")
                    w.plateOnly = i.value().get<bool>();
                else if (key == "latitude")
                    w.latitude = i.value().get<double>();
                else if (key == "longitude")
                    w.longitude = i.value().get<double>();
                else if (key == "height_m")
                    w.height = i.value().get<double>();
                else if (key == "roll_deg")
                    w.roll = i.value().get<double>();
                else if (key == "physical_contract")
                    w.contract = i.value().get<bool>();
                else if (key == "rigid")
                    w.rigid = i.value().get<bool>();
                else if (key == "original_geometry")
                    w.originalGeometry = i.value().get<bool>();
                else if (key == "metadata_verified")
                    w.metadataVerified = i.value().get<bool>();
                else
                    throw std::invalid_argument("Unknown True North option: " + key);
            }
            w.demoMode = false;
        }
        w.reviewAwaiting = false;
        w.openReview = false;
        w.solve();
    } else if (action != "state")
        throw std::invalid_argument("Unknown True North control action");
    auto s = w.mailbox ? w.mailbox->snapshot() : Snapshot{};
    J result = {{"ok", true},
                {"busy", w.solving.valid() || w.pendingNorthSolve},
                {"demo", w.demoMode},
                {"attempted", w.solveAttempted},
                {"review_ready", w.reviewAwaiting},
                {"degrees", w.demoDegrees},
                {"source", w.source},
                {"message", w.message},
                {"zwo_connected", s.connected && s.cameraModule.id == "zwo_asi"}};
    {
        std::lock_guard lock(w.progressMutex);
        result["phase"] = w.progress;
    }
    if (w.solving.valid() || w.pendingNorthSolve)
        result["elapsed_seconds"] =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - w.solveStarted).count();
    if (!w.solving.valid() && !w.reportJson.empty()) result["result"] = J::parse(w.reportJson);
    return result.dump();
}
}  // namespace astro::ui
