#define NOMINMAX
#include <windows.h>
#include <locationapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <GL/gl.h>
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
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
#include <sstream>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <iomanip>
#include <cstdio>
#include <ctime>
#include <cmath>
#include <cwctype>
#include <nlohmann/json.hpp>
namespace astro::ui {
double SolveOptics::fieldHeight() const {
    if (!(focalMm > 0 && focalMm <= 100000)) throw std::invalid_argument("Enter effective focal length in mm.");
    if (!(apertureMm > 0 && apertureMm <= 20000)) throw std::invalid_argument("Enter clear aperture diameter in mm.");
    if (!(pixelUm > 0 && pixelUm <= 100)) throw std::invalid_argument("Enter native pixel size in micrometres.");
    if (width < 2 || height < 2 || width > 100000 || height > 100000 || bin < 1 || bin > 64)
        throw std::invalid_argument("Check image resolution and vertical binning.");
    if (sensorWidth < width || sensorHeight < height * bin || sensorWidth > 100000 || sensorHeight > 100000)
        throw std::invalid_argument("Enter native sensor resolution covering the saved image and binning.");
    return 360. / std::acos(-1.) * std::atan(height * pixelUm * bin / (2000. * focalMm));
}

void SolveOptics::readFrame(const std::filesystem::path& file) {
    sensorWidth = sensorHeight = width = height = 0;
    bin = 1;
    pixelUm = 0;
    if (!fits::isFits(file)) return;
    const auto header = fits::readMetadata(file);
    auto number = [&](const char* key) {
        if (!header.contains(key)) return 0.;
        try {
            const double n = std::stod(header.at(key));
            if (n > 0 && n <= 100000) return n;
        } catch (const std::exception&) {}
        return 0.;
    };
    width = int(number("NAXIS1"));
    height = int(number("NAXIS2"));
    sensorWidth = int(number("SENSORW"));
    sensorHeight = int(number("SENSORH"));
    if (auto value = number("YBINNING")) bin = int(value);
    if (auto value = number("YPIXSZ"); value && bin > 0) pixelUm = value / bin;
    if (auto value = number("FOCALLEN")) focalMm = value;
    if (auto value = number("APTDIA")) apertureMm = value;
}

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
std::shared_ptr<PreviewPixels> readPlatePreview(const std::filesystem::path& file) {
    return std::make_shared<PreviewPixels>(decodePlatePreview(file));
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
    std::optional<SetupProfile> profile;
    void useProfile() {
        if (!profile) return;
        latitude=profile->latitude;
        longitude=profile->longitude;
        height=profile->elevation;
        siteAttempted=true;
        siteFromWindows=false;
        optics=profile->optics;
        opticsSource.clear();
        fov=optics.fieldHeight();
    }
    SolveOptics optics;
    std::string opticsSource;
    bool useOptics{};
    bool northFailed{};
    void refreshOptics() {
        if (opticsSource == source) return;
        opticsSource = source;
        try {
            if (!profile) optics.readFrame(astro::pathFromUtf8(source));
            else {
                SolveOptics frame;
                frame.readFrame(astro::pathFromUtf8(source));
                optics.width=frame.width ? frame.width : optics.sensorWidth;
                optics.height=frame.height ? frame.height : optics.sensorHeight;
                optics.bin=frame.bin;
            }
        }
        catch (const std::exception&) { optics.width = optics.height = 0; }
    }
    Mailbox* mailbox{};
    Config config;
    std::uint64_t captureCommand{}, captureRevision{};
    const PreviewPixels* demoImageUploaded{};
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
    bool mountCapture{}, mountCancelled{};
    double mountFov{};
    std::optional<std::chrono::system_clock::time_point> mountMidpoint;
    std::optional<north::Sky> mountTarget;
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
    std::shared_ptr<PreviewPixels> loadedFrame;
    std::optional<north::Result> result;
    bool reviewAfterCapture{}, openReview{}, reviewAwaiting{}, reviewingCapture{}, modalChecked{};
    bool automaticUtc{}, siteAttempted{}, siteFromWindows{};
    std::future<std::shared_ptr<PreviewPixels>> previewJob;
    std::shared_ptr<PreviewPixels> solvedPreview;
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
        if (!w.mountCapture) w.mountTarget.reset();
        const bool plateOnly = w.mountCapture || w.plateOnly;
        w.solveAttempted = true;
        w.northFailed = false;
        w.guided = !plateOnly && w.parallelAxis;
        if (!w.rechecking) {
            w.measurement = 0;
            w.previousError.reset();
        }
        w.rechecking = false;
        w.result.reset();
        w.solvedPole.reset();
        w.solvedWcs.reset();
        w.reportJson.clear();
        if (!plateOnly && !w.metadataVerified) {
            w.message = "Verify site coordinates and exposure-midpoint UTC for this image";
            return;
        }
        if (!plateOnly && !w.originalGeometry) {
            w.message = "Confirm original image geometry before compass analysis";
            return;
        }
        auto source = w.source;
        auto solver = w.solver, catalog = w.catalog;
        north::Observation o;
        const bool hasEpoch = !w.utcText.empty();
        try {
            if (!plateOnly) w.check();
            o = w.observation(w.utcText);
            if (!plateOnly) north::validate({1, 1, 0, 0, {-.001, 0, 0, .001}, 2, 2}, o);
        } catch (const std::exception& e) {
            w.message = e.what();
            return;
        }
        const auto setup = w.optics;
        const bool forMount = w.mountCapture;
        const bool verifySize = !w.mountCapture && w.useOptics;
        const auto fov = w.mountCapture ? w.mountFov : w.fov;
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
            bool northStage = false;
            try {
                std::filesystem::path image = astro::pathFromUtf8(source);
                w.solvedPreview = readPlatePreview(image);
                if (verifySize && (setup.width != w.solvedPreview->width || setup.height != w.solvedPreview->height))
                    throw std::runtime_error("Resolution mismatch. Use the actual image dimensions: " +
                        std::to_string(w.solvedPreview->width) + " x " + std::to_string(w.solvedPreview->height));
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
                if (!solved.solved && forMount && !stopped()) {
                    // Field height is a search hint. ASTAP can recover from a moderate
                    // mismatch by searching scales, then the mount checks measured FOV.
                    auto blind = options;
                    blind.solverFov = 0;
                    auto retry = stacking::solvePlate(image, blind, stopped, status);
                    if (retry.solved) solved = std::move(retry);
                }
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
                northStage = true;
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
                if (!northStage) w.solvedWcs.reset();
                w.solvedPole.reset();
                w.result.reset();
                return northStage ? std::string("Plate solved. True North failed: ") + e.what() : std::string(e.what());
            }
        });
    }
    void upload(const PreviewPixels& image) {
        const auto scale = std::min(1., 1600. / std::max(image.width, image.height));
        tw = std::max(1, int(image.width * scale));
        th = std::max(1, int(image.height * scale));
        std::vector<unsigned char> rgb(std::size_t(tw) * th * 3);
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) {
                const auto row = std::size_t(y) * image.height / th;
                const auto column = std::size_t(x) * image.width / tw;
                const auto src = (row * image.width + column) * 4;
                std::copy_n(image.rgba.data() + src, 3, rgb.data() + (std::size_t(y) * tw + x) * 3);
            }
        if (!texture) glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, tw, th, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    }
};
}  // namespace
PreviewPixels decodePlatePreview(const std::filesystem::path& file) {
    // Decode the CFA in sensor row order. The WCS overlay uses a bottom-left
    // FITS origin, so reverse complete colour rows only after demosaicing.
    auto image = decodePreview(file);
    if (fits::isFits(file)) {
        const auto stride = std::size_t(image.width) * 4;
        for (int y = 0; y < image.height / 2; ++y) {
            auto top = image.rgba.data() + y * stride;
            auto bottom = image.rgba.data() + (image.height - 1 - y) * stride;
            std::swap_ranges(top, top + stride, bottom);
        }
    }
    return image;
}

bool exposureUtcPicker(std::string& value, bool& automatic, bool english) {
    const char* button = english ? "Use PC UTC" : "Usa UTC del PC";
    const auto width = ImGui::CalcTextSize(button).x + 2 * ImGui::GetStyle().FramePadding.x;
    const auto remaining = ImGui::GetContentRegionAvail().x - width - ImGui::GetStyle().ItemSpacing.x;
    const bool inlineButton = remaining >= ImGui::CalcTextSize("2026-12-26T00:00:00.000Z").x + 16;
    ImGui::TextUnformatted(english ? "Exposure midpoint UTC" : "UTC a metà esposizione");
    ImGui::SetNextItemWidth(inlineButton ? remaining : -1.f);
    bool changed = ImGui::InputText("##exposureUtc", &value);
    if (inlineButton) ImGui::SameLine();
    if (ImGui::Button(button)) {
        const auto now = utcText(std::chrono::system_clock::now());
        if (!now.empty()) {
            value = now;
            changed = true;
        }
    }
    if (changed) automatic = false;
    if (!automatic)
        ImGui::TextWrapped("%s", english ? "PC UTC is the current time. For older photos use the exposure midpoint."
                                        : "Il PC inserisce l'ora attuale. Per foto precedenti usa l'ora a metà esposizione.");
    return changed;
}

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
    w.useOptics = false;
    w.fov = 0;
    w.contract = w.rigid = w.originalGeometry = w.metadataVerified = false;
    w.message = "User-supplied planetarium screenshot: fresh solve required; geographic compass disabled";
}

bool mountCameraBusy() {
    const auto& w = workspace();
    if (!w.mailbox) return false;
    const auto s = w.mailbox->snapshot();
    return s.recording.active || s.recording.finishing || s.stack.active || s.autofocus.active() ||
        s.pointAutofocus.active() || (s.progress.state != SequenceState::Idle && s.progress.state != SequenceState::Error);
}
bool setupLocked() {
    const auto& w=workspace();
    return w.solving.valid() || w.pendingNorthSolve || w.mountCapture || w.reviewAwaiting || w.openReview;
}
std::optional<SetupProfile> activeSetup() { return workspace().profile; }
void applySetup(const std::optional<SetupProfile>& profile) {
    auto& w=workspace();
    if (setupLocked()) throw std::logic_error("Plate solve in progress");
    if (profile) profile->optics.fieldHeight();
    w.profile=profile;
    w.useOptics=false;
    w.modalChecked=w.metadataVerified=w.rechecking=false;
    w.contract=w.rigid=w.originalGeometry=w.parallelAxis=false;
    w.previousError.reset();
    w.guided=false;
    w.result.reset();
    w.opticsSource.clear();
    if (profile) w.useProfile();
    else {
        w.siteAttempted=w.siteFromWindows=false;
        w.latitude=41.9028; w.longitude=12.4964; w.height=w.fov=0;
        w.optics={};
    }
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
    if (!mountCapture) mountTarget.reset();
    const bool asi = snapshot.cameraModule.id == "zwo_asi";
    if (solveAfter && !plateOnly && !mountCapture && (!contract || !rigid || !originalGeometry || !metadataVerified)) {
        message = "Verify physical section 3.6 and observer metadata first";
        return;
    }
    Command command;
    command.action = Action::CaptureSingle;
    command.config = config;
    command.config.singleCapture.count = 1;
    command.config.singleCapture.scientificRaw = asi;
    command.config.singleCapture.type = FrameType::Light;
    if (mountCapture) command.config.saveDestination = SaveDestination::PcOnly;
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
    solveAttempted = solveAfter && (plateOnly || mountCapture);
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
    } else if (snapshot.lastCapture.revision > captureRevision && !snapshot.lastCapture.files.empty() &&
               (!mountCapture || snapshot.lastCapture.commandId == captureCommand)) {
        pendingNorthSolve = false;
        if (mountCapture) {
            if (mountCancelled) return;
            mountMidpoint = snapshot.lastCapture.exposureMidpoint;
            if (!mountMidpoint) {
                message = "Camera did not report the exposure midpoint";
                return;
            }
        }
        const auto& file = snapshot.lastCapture.files.front();
        const auto utf8 = file.u8string();
        source.assign(utf8.begin(), utf8.end());
        try {
            if (!mountCapture && rechecking && useOptics && fits::isFits(file)) {
                SolveOptics actual;
                actual.readFrame(file);
                if (actual.width != optics.width || actual.height != optics.height || actual.bin != optics.bin ||
                    (actual.pixelUm > 0 && std::abs(actual.pixelUm - optics.pixelUm) > .001)) {
                    openReview = reviewAwaiting = true;
                    solveAfterCapture = false;
                    reviewAfterCapture = true;
                }
            }
            utcText = imageUtc(file);
            if (utcText.empty() && snapshot.lastCapture.exposureMidpoint) {
                utcText = astro::ui::utcText(*snapshot.lastCapture.exposureMidpoint);
                timeSigma = std::max(1., timeSigma);
            }
            automaticUtc = !utcText.empty();
            if (solveAfterCapture && !plateOnly && !mountCapture && utcText.empty()) {
                openReview = reviewAwaiting = true;
                message = "Enter the new exposure midpoint to recheck.";
            } else if (solveAfterCapture) {
                solve();
            } else {
                previewJob = std::async(std::launch::async, [file] { return readPlatePreview(file); });
                openReview = reviewAfterCapture;
                reviewAwaiting = reviewAfterCapture;
                message = reviewAfterCapture ? "Photograph captured. Review solve options." : "Photograph captured";
            }
        } catch (const std::exception& e) {
            message = e.what();
        }
    } else if (!snapshot.connected ||
               (mountCapture && snapshot.progress.commandId == captureCommand &&
                (snapshot.progress.state == SequenceState::Error || snapshot.progress.state == SequenceState::Idle)) ||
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
        northFailed = solvedWcs.has_value() && reportJson.empty();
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

void checkMountPlateCapture(double fovHeight) {
    auto& w = workspace();
    if (!w.mailbox) throw std::logic_error("Camera workspace unavailable");
    const auto camera = w.mailbox->snapshot();
    if (!camera.connected) throw std::logic_error("Connect a camera first");
    if (w.mountCapture || w.solving.valid() || w.pendingNorthSolve || w.reviewAwaiting || w.openReview ||
        (camera.progress.state != SequenceState::Idle && camera.progress.state != SequenceState::Error))
        throw std::logic_error("Finish the current capture or solve first");
    if (!(fovHeight > 0 && fovHeight < 90)) throw std::invalid_argument("Enter the vertical camera FOV in degrees");
    if (!std::filesystem::is_regular_file(astro::pathFromUtf8(w.solver)))
        throw std::logic_error("Configure the ASTAP executable in Plate solve");
    if (!w.catalog.empty() && !std::filesystem::is_directory(astro::pathFromUtf8(w.catalog)))
        throw std::logic_error("Configure the ASTAP catalog in Plate solve");
}

double mountPlateOpticalFieldHeight() {
    const auto& w = workspace();
    if (w.profile) {
        auto optics = w.profile->optics;
        if (w.mailbox) {
            const auto snapshot = w.mailbox->snapshot();
            if (snapshot.connected && snapshot.capture) {
                const auto& camera = *snapshot.capture;
                if ((camera.sensorWidth && camera.sensorWidth != optics.sensorWidth) ||
                    (camera.sensorHeight && camera.sensorHeight != optics.sensorHeight))
                    throw std::invalid_argument("Setup: sensor resolution differs from connected camera");
                optics.width = camera.value.width;
                optics.height = camera.value.height;
                optics.bin = camera.value.bin;
            }
        }
        return optics.fieldHeight();
    }
    if (w.useOptics) return w.optics.fieldHeight();
    throw std::invalid_argument("Enter the vertical camera FOV or configure optics in Plate solve");
}

void beginMountPlateCapture(double fovHeight, double targetRa, double targetDec) {
    checkMountPlateCapture(fovHeight);
    auto& w = workspace();
    w.mountCapture = true;
    w.mountCancelled = false;
    w.mountFov = fovHeight;
    w.mountTarget = north::Sky{targetRa,targetDec};
    w.mountMidpoint.reset();
    try {
        w.capture(true);
        if (!w.pendingNorthSolve) throw std::runtime_error(w.message);
    } catch (...) {
        w.mountCapture = false;
        throw;
    }
}

std::optional<MountPlateFix> takeMountPlateFix() {
    auto& w = workspace();
    if (!w.mountCapture || w.pendingNorthSolve || w.solving.valid()) return {};
    w.mountCapture = false;
    if (w.mountCancelled) throw std::runtime_error("Mount plate solve cancelled");
    if (!w.mountMidpoint || w.reportJson.empty() || !w.solvedWcs)
        throw std::runtime_error(w.message.empty() ? "Mount plate solve failed" : w.message);
    const auto& wc = *w.solvedWcs;
    const auto centre = north::skyAt(wc,{(wc.width+1)*.5,(wc.height+1)*.5});
    const auto fov = north::fieldOfView(wc);
    return MountPlateFix{centre.ra,centre.dec,fov[0],fov[1],*w.mountMidpoint};
}

void cancelMountPlateCapture() {
    auto& w = workspace();
    if (!w.mountCapture) return;
    w.mountCancelled = true;
    w.cancel->store(true);
}

void zwoNorthWorkspace() {
    auto& w = workspace();
    const auto snapshot = w.mailbox ? w.mailbox->snapshot() : Snapshot{};
    w.finishWork();
    if (w.loadedFrame) {
        if (w.demoImageUploaded != w.loadedFrame.get()) {
            w.upload(*w.loadedFrame);
            w.demoImageUploaded = w.loadedFrame.get();
        }
    } else if (snapshot.connected && snapshot.cameraModule.id == "zwo_asi" && !snapshot.frame.jpeg.empty() &&
               (w.demoImageUploaded || snapshot.frame.revision != w.revision)) {
        w.upload(decodeImage(snapshot.frame.jpeg));
        w.revision = snapshot.frame.revision;
        w.demoImageUploaded = nullptr;
    }
    const bool busy = w.solving.valid() || w.pendingNorthSolve;

    // Keep the image and controls anchored even when status messages wrap.
    const float statusHeight = ImGui::GetFrameHeight() + ImGui::GetTextLineHeightWithSpacing();
    ImGui::BeginChild("Solve status", {0, statusHeight});
    if (busy) {
        char elapsed[48];
        std::snprintf(elapsed, sizeof(elapsed), "Elapsed %.1f s",
                      std::chrono::duration<double>(std::chrono::steady_clock::now() - w.solveStarted).count());
        if (w.solving.valid()) {
            if (ImGui::Button("Cancel solve")) w.cancel->store(true);
            ImGui::SameLine();
        }
        const float pulse = static_cast<float>(std::fmod(ImGui::GetTime(), 1.5) / 1.5);
        ImGui::ProgressBar(-pulse - .01f, {-1, 0}, elapsed);
        std::lock_guard lock(w.progressMutex);
        ImGui::TextWrapped("%s", w.progress.c_str());
    } else if (!w.message.empty()) {
        ImGui::TextWrapped("%s%s", w.reportJson.empty() && w.solveAttempted && !w.northFailed ? "Plate solve failed: " : "",
                           w.message.c_str());
    } else {
        ImGui::TextWrapped("True North: red marks the north horizon. Purple marks the celestial pole. "
                           "Mount guidance requires a camera parallel to the polar axis.");
    }
    ImGui::EndChild();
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
                if (w.mountTarget)
                    mark(north::pixelAt(wc, *w.mountTarget), "GoTo target", IM_COL32(255, 75, 186, 255));
                direction({sky.ra, std::min(89.99999, sky.dec + .001)}, "N (celestial)");
                direction({sky.ra + .001, sky.dec}, "E");
                char line[128];
                std::snprintf(line, sizeof(line), "PLATE SOLVED   RA %.5f deg   Dec %+.5f deg", sky.ra, sky.dec);
                if (w.northFailed) std::snprintf(line, sizeof(line), "PLATE SOLVED   /   TRUE NORTH FAILED");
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
        if (!w.rechecking) w.useProfile();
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
        if (w.profile) ImGui::Text("Setup   %s", w.profile->name.c_str());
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
        w.refreshOptics();
        ImGui::SeparatorText("Telescope and sensor (required)");
        auto& optics = w.optics;
        edited |= ImGui::InputDouble("Effective focal length (mm)", &optics.focalMm, 0, 0, "%.2f");
        edited |= ImGui::InputDouble("Aperture diameter (mm)", &optics.apertureMm, 0, 0, "%.2f");
        edited |= ImGui::InputDouble("Native pixel size (um)", &optics.pixelUm, 0, 0, "%.3f");
        int sensorSize[]{optics.sensorWidth, optics.sensorHeight};
        if (ImGui::InputInt2("Native sensor W / H (px)", sensorSize)) {
            optics.sensorWidth = sensorSize[0];
            optics.sensorHeight = sensorSize[1];
            edited = true;
        }
        int frameSize[]{optics.width, optics.height};
        if (ImGui::InputInt2("Image width / height (px)", frameSize)) {
            optics.width = frameSize[0];
            optics.height = frameSize[1];
            edited = true;
        }
        if (ImGui::Button("Full frame (1x1)")) {
            optics.width = optics.sensorWidth;
            optics.height = optics.sensorHeight;
            optics.bin = 1;
            edited = true;
        }
        edited |= ImGui::InputInt("Vertical binning", &optics.bin, 0, 0);
        ImGui::TextWrapped("Include reducer or Barlow in focal length. Use saved resolution after ROI and binning.");
        try {
            const double degrees = optics.fieldHeight();
            ImGui::Text("Field height %.4f deg   f/%.2f", degrees, optics.focalMm / optics.apertureMm);
            if (degrees < 0.67)
                ImGui::TextWrapped("Narrow field: check ASTAP catalog density (D20/D50/D80) and exposure.");
        } catch (const std::invalid_argument&) {
            ImGui::TextDisabled("Fill all fields, then press Check.");
        }
        if (!w.plateOnly) {
            ImGui::SeparatorText("True North");
            edited |= exposureUtcPicker(w.utcText, w.automaticUtc, w.config.language == "en");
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
            edited |= ImGui::Checkbox(w.config.language == "en"
                ? "Base level and long sensor edge parallel to the ground"
                : "Base in piano e lato lungo del sensore parallelo al suolo", &w.contract);
            edited |= ImGui::Checkbox("The camera and base stayed fixed", &w.rigid);
            edited |= ImGui::Checkbox("The image geometry is original", &w.originalGeometry);
            edited |= ImGui::Checkbox("The observer data match this exposure", &w.metadataVerified);
            edited |= ImGui::Checkbox("Camera parallel to polar axis (mount guidance)", &w.parallelAxis);
            if (w.parallelAxis)
                ImGui::TextWrapped("Face north. Keep the optical axis parallel to the polar axis, with the long sensor edge horizontal. Adjust the base in azimuth and altitude with RA and Dec locked. Target error <= 0.3 deg.");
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
                w.fov = w.optics.fieldHeight();
                w.check();
                if (fits::isFits(astro::pathFromUtf8(w.source))) {
                    SolveOptics actual;
                    actual.readFrame(astro::pathFromUtf8(w.source));
                    if (actual.width != w.optics.width || actual.height != w.optics.height)
                        throw std::invalid_argument("Resolution must match the FITS image.");
                    if (fits::readMetadata(astro::pathFromUtf8(w.source)).contains("YBINNING") &&
                        actual.bin != w.optics.bin)
                        throw std::invalid_argument("Binning must match the FITS image.");
                }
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
                w.useOptics = true;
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
    if (w.mountCapture && action != "state") throw std::logic_error("Mount centering owns the plate solve");
    if (action == "capture_review") {
        w.capture(false, true);
    } else if (action == "capture_plate") {
        if (w.reviewAwaiting) throw std::logic_error("Finish or cancel the pending solve review on the PC");
        if (w.solving.valid() || w.pendingNorthSolve) throw std::logic_error("Plate solve is busy");
        const auto fov = p.value("fov", 0.);
        if (!(fov >= 0. && fov <= 180.)) throw std::invalid_argument("Invalid field of view");
        w.plateOnly = true;
        w.useOptics = false;
        w.useProfile();
        w.fov = fov > 0 || !w.profile ? fov : mountPlateOpticalFieldHeight();
        w.capture(true);
    } else if (action == "demo") {
        loadDemo(p.at("degrees"));
        if (p.value("run", true)) w.solve();
    } else if (action == "solve") {
        if (w.solving.valid() || w.pendingNorthSolve) throw std::logic_error("True North is busy");
        w.rechecking = false;
        w.useOptics = false;
        w.parallelAxis = false;
        w.useProfile();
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
