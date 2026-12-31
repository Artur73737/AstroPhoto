#include <iomanip>
#include <sstream>
#include <astro/imaging/fits/FitsImage.hpp>
#include <astro/imaging/preview/photos/PhotoPreview.hpp>
#include <algorithm>
#include <ctime>
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#include <imgui.h>
#include <astro/core/domain/Core.hpp>
#include <astro/features/true_north/astrometry/PolarSolve.hpp>
#include <astro/features/true_north/astronomy/TrueNorth.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <thread>
#include <chrono>
#include <cstdlib>
TEST(ZwoWorkspace, RendersBothCompactAndWideLayoutsWithoutCameraOrOpenGlTexture) {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    for (auto size : {ImVec2(600, 900), ImVec2(1400, 900)}) {
        io.DisplaySize = size;
        io.DeltaTime = 1.f / 60;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("ZWO integration");
        astro::ui::zwoNorthWorkspace();
        ImGui::End();
        ImGui::Render();
        ASSERT_GT(ImGui::GetDrawData()->TotalVtxCount, 0);
    }
    ImGui::DestroyContext(context);
}

TEST(ZwoWorkspace, FreshDssFileSolvesThroughControllerWithoutPhysicalCompassClaim) {
    auto file = std::getenv("ASTRO_NORTH_CONTROLLER_FILE");
    auto solver = std::getenv("ASTRO_ASTAP_EXE");
    auto catalog = std::getenv("ASTRO_ASTAP_DATABASE");
    if (!file || !solver || !catalog) GTEST_SKIP() << "Opt-in real survey file and actual ASTAP process";
    using J = nlohmann::json;
    auto state = J::parse(astro::ui::zwoNorthControl(J{
        {"action", "solve"},
        {"options",
         {{"file", file},
          {"solver", solver},
          {"catalog", catalog},
          {"epoch_utc", "2026-11-22T00:00:00Z"},
          {"plate_only", true},
          {"fov", 3}}}}.dump()));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (state.at("busy").get<bool>() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        state = J::parse(astro::ui::zwoNorthControl("{\"action\":\"state\"}"));
    }
    ASSERT_FALSE(state.at("busy").get<bool>());
    ASSERT_TRUE(state.contains("result")) << state.dump();
    EXPECT_EQ(state["result"]["mode"], "plate_only");
    EXPECT_TRUE(state["result"]["geographic_bearing"].is_null());
    EXPECT_NEAR(state["result"]["fov_height_deg"].get<double>(), 3, .02);
    EXPECT_FALSE(state["result"]["pole"].is_null());
    std::cout << state.dump(2) << '\n';
}

TEST(PolarRecovery, SuppliedFieldsSolveFromFreshOriginalPixelsAndCatalogue) {
    auto root=std::getenv("ASTRO_USER_POLAR_DIRECTORY");auto solver=std::getenv("ASTRO_ASTAP_EXE");auto catalog=std::getenv("ASTRO_ASTAP_DATABASE");
    if(!root||!solver||!catalog)GTEST_SKIP()<<"Opt-in original user fields and real ASTAP/G05";
    const char* files[]={"Screenshot 2026-11-22 184047.png","Screenshot 2026-11-22 184052.png","Screenshot 2026-11-22 184056.png"};
    double previous=10;
    for(auto name:files){astro::StackOptions options;options.solverExecutable=solver;options.solverDatabase=catalog;options.solverTimeoutSeconds=60;
        auto solution=astro::north::solvePolarField(std::filesystem::path(root)/name,options,{},[](auto message){std::cout<<message<<'\n';});
        ASSERT_TRUE(solution.solved)<<name<<": "<<solution.detail;
        auto& m=solution.wcs;astro::north::Wcs w{m.at("CRPIX1"),m.at("CRPIX2"),m.at("CRVAL1"),m.at("CRVAL2"),{m.at("CD1_1"),m.at("CD1_2"),m.at("CD2_1"),m.at("CD2_2")},solution.width,solution.height};
        auto fov=astro::north::fieldOfView(w);EXPECT_GT(fov[1],1);EXPECT_LT(fov[1],3);EXPECT_LT(fov[1],previous);previous=fov[1];
        auto pole=astro::north::pixelAt(w,{0,90});ASSERT_TRUE(pole);EXPECT_GT(pole->x,1);EXPECT_LT(pole->x,solution.width);EXPECT_GT(pole->y,1);EXPECT_LT(pole->y,solution.height);
        std::cout<<name<<" FOV="<<fov[0]<<" x "<<fov[1]<<" J2000 pole="<<pole->x<<","<<pole->y<<" "<<solution.detail<<'\n';
    }
}


TEST(ZwoWorkspace, PlateCaptureRequestsOneScientificAsiExposureAndSurfacesFailure) {
    using namespace astro;
    static Mailbox mailbox;
    Snapshot snapshot;
    snapshot.connected = true;
    snapshot.cameraModule.id = "zwo_asi";
    mailbox.publish(snapshot);
    Config config;
    config.saveDestination = SaveDestination::PcAndCamera;
    config.singleCapture.bulb = true;
    config.singleCapture.type = FrameType::Dark;
    ui::bindNorthCamera(mailbox, config);

    using Json = nlohmann::json;
    const auto status = Json::parse(ui::zwoNorthControl(R"({"action":"capture_plate","fov":3})"));
    EXPECT_TRUE(status.at("busy").get<bool>());
    const auto commands = mailbox.take();
    ASSERT_EQ(commands.size(), 1);
    const auto& command = commands.front();
    EXPECT_EQ(command.action, Action::CaptureSingle);
    EXPECT_EQ(command.config.singleCapture.count, 1);
    EXPECT_TRUE(command.config.singleCapture.scientificRaw);
    EXPECT_FALSE(command.config.singleCapture.bulb);
    EXPECT_EQ(command.config.singleCapture.type, FrameType::Light);
    EXPECT_EQ(command.config.saveDestination, SaveDestination::PcOnly);

    mailbox.complete(command.id, "Exposure failed");
    ui::updateNorthCapture();
    const auto result = Json::parse(ui::zwoNorthControl(R"({"action":"state"})"));
    EXPECT_FALSE(result.at("busy").get<bool>());
    EXPECT_EQ(result.at("message"), "Exposure failed");
}

TEST(ZwoWorkspace, MountCaptureSolvesOnlyItsOwnExposure) {
    using namespace astro;
    const auto file = std::getenv("ASTRO_MOUNT_SIMULATED_EXPOSURE");
    if (!file) GTEST_SKIP() << "Uses the real ASTAP process with a survey image as a simulated camera exposure";
    static Mailbox mailbox;
    Snapshot snapshot;
    snapshot.connected = true;
    snapshot.cameraModule.id = "zwo_asi";
    mailbox.publish(snapshot);
    ui::bindNorthCamera(mailbox, Config{});
    ui::beginMountPlateCapture(2, 0, 89);
    const auto commands = mailbox.take();
    ASSERT_EQ(commands.size(), 1);
    const auto id = commands.front().id;
    EXPECT_TRUE(commands.front().config.singleCapture.scientificRaw);
    mailbox.complete(id);
    snapshot.lastCapture.revision = 1;
    snapshot.lastCapture.commandId = id+1;
    snapshot.lastCapture.files = {"other-exposure.fits"};
    mailbox.publish(snapshot);
    ui::updateNorthCapture();
    EXPECT_FALSE(ui::takeMountPlateFix());
    snapshot.lastCapture.revision++;
    snapshot.lastCapture.commandId = id;
    snapshot.lastCapture.files = {file};
    const auto midpoint = std::chrono::sys_days(std::chrono::year{2026}/12/26)+std::chrono::hours(10);
    snapshot.lastCapture.exposureMidpoint = midpoint;
    mailbox.publish(snapshot);
    const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(90);
    std::optional<ui::MountPlateFix> fix;
    do {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        ui::updateNorthCapture();
        fix = ui::takeMountPlateFix();
    } while (!fix && std::chrono::steady_clock::now() < deadline);
    ASSERT_TRUE(fix);
    EXPECT_EQ(fix->midpoint, midpoint);
    EXPECT_GT(fix->fieldHeight, 1);
    EXPECT_LT(fix->fieldHeight, 3);
    EXPECT_GT(fix->dec, 85);
}

TEST(ZwoWorkspace, PlatePreviewDemosaicsBeforeWcsRowFlipAndPreservesMono) {
    for (std::string pattern : {"RGGB", "BGGR", "GRBG", "GBRG", "MONO"}) {
        SCOPED_TRACE(pattern);
        const auto file = std::filesystem::temp_directory_path() /
            ("plate-" + pattern + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".fits");
        std::vector<std::uint8_t> bytes;
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                const char channel = pattern[2 * (y % 2) + x % 2];
                const int v = pattern == "MONO" ? y * 2048 :
                    (channel == 'R' ? 50000 : channel == 'G' ? 30000 : 10000) + (y < 8 ? 0 : 8000);
                bytes.push_back(static_cast<std::uint8_t>(v & 255));
                bytes.push_back(static_cast<std::uint8_t>(v >> 8));
            }
        astro::fits::writeRaw16(file, 16, 16, bytes, {{"BAYERPAT", "'" + pattern + "'"}});
        const auto frame = astro::ui::decodePlatePreview(file);
        std::filesystem::remove(file);
        ASSERT_EQ(frame.rgba.size(), 16u * 16 * 4);
        EXPECT_GT(frame.rgba[0], frame.rgba[15 * 16 * 4]);
        for (int y : {2, 3, 12, 13})
            for (int x = 2; x < 14; ++x) {
                const auto* rgb = &frame.rgba[(y * 16 + x) * 4];
                if (pattern == "MONO") {
                    EXPECT_EQ(rgb[0], rgb[1]);
                    EXPECT_EQ(rgb[1], rgb[2]);
                } else {
                    EXPECT_GT(rgb[0], rgb[1]);
                    EXPECT_GT(rgb[1], rgb[2]);
                    EXPECT_TRUE(std::equal(rgb, rgb + 3, &frame.rgba[((y & ~1) * 16 + 2) * 4]));
                }
            }
    }
}

TEST(ZwoWorkspace, CameraFitsMatchesColourPreviewInWcsOrientation) {
    auto file = std::getenv("ASTRO_ZWO_COLOR_FITS");
    if (!file) GTEST_SKIP() << "Optional real ASI colour frame";
    const auto normal = astro::decodePreview(file);
    const auto plate = astro::ui::decodePlatePreview(file);
    ASSERT_EQ(normal.width, plate.width);
    ASSERT_EQ(normal.height, plate.height);
    const auto stride = std::size_t(plate.width) * 4;
    for (int y = 0; y < plate.height; ++y) {
        const auto* row = normal.rgba.data() + y * stride;
        ASSERT_TRUE(std::equal(row, row + stride, plate.rgba.data() + (plate.height - 1 - y) * stride));
    }
    std::size_t colour = 0;
    for (std::size_t i = 0; i < plate.rgba.size(); i += 4)
        if (plate.rgba[i] != plate.rgba[i + 1] || plate.rgba[i] != plate.rgba[i + 2]) ++colour;
    std::cout << colour << " colour pixels, " << plate.width << " x " << plate.height << '\n';
    EXPECT_GT(colour, plate.rgba.size() / 400);
}

TEST(ZwoWorkspace, PcUtcButtonUsesCurrentUtcOnlyOnClick) {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {800, 600};
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    for (bool en : {false, true}) {
        std::string value = "2024-01-02T03:04:05Z";
        bool automatic = true;
        ImVec2 button;
        auto render = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({en ? 310.f : 640.f, 220});
            ImGui::Begin("UTC test");
            bool changed = astro::ui::exposureUtcPicker(value, automatic, en);
            button = ImGui::GetItemRectMin();
            ImGui::End();
            ImGui::Render();
            return changed;
        };
        render();
        EXPECT_FALSE(render());
        EXPECT_EQ(value, "2024-01-02T03:04:05Z");
        io.AddMousePosEvent(button.x + 5, button.y + 5);
        render();
        const auto before = std::time(nullptr);
        io.AddMouseButtonEvent(0, true);
        render();
        io.AddMouseButtonEvent(0, false);
        EXPECT_TRUE(render());
        EXPECT_FALSE(automatic);
        astro::north::Observation o;
        EXPECT_NO_THROW(astro::north::utc(o, value));
        std::tm parsed{};
        std::istringstream input(value);
        input >> std::get_time(&parsed, "%Y-%m-%dT%H:%M:%S");
        EXPECT_FALSE(input.fail());
        EXPECT_GE(_mkgmtime(&parsed), before);
        EXPECT_LE(_mkgmtime(&parsed), std::time(nullptr));
    }
    ImGui::DestroyContext(context);
}

TEST(SolveOptics, RequiresOpticsAndUsesBinnedRoiOnce) {
    astro::ui::SolveOptics optics;
    EXPECT_THROW(optics.fieldHeight(), std::invalid_argument);
    optics = {400, 80, 2.9, 1920, 1080, 1, 1920, 1080};
    EXPECT_NEAR(optics.fieldHeight(), .44863, .0001);
    optics.height = 540;
    optics.bin = 2;
    EXPECT_NEAR(optics.fieldHeight(), .44863, .0001);
    optics.sensorHeight = 540;
    EXPECT_THROW(optics.fieldHeight(), std::invalid_argument);
    optics.sensorHeight = 1080;
    optics.apertureMm = 0;
    EXPECT_THROW(optics.fieldHeight(), std::invalid_argument);
    optics.apertureMm = 80;
    optics.pixelUm = 0;
    EXPECT_THROW(optics.fieldHeight(), std::invalid_argument);
}

TEST(SolveOptics, ImportsFitsEffectivePixelSizeAsNativePitch) {
    auto path = std::filesystem::temp_directory_path() /
        ("optics-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".fits");
    astro::fits::writeRaw16(path, 64, 32, std::vector<std::uint8_t>(64*32*2),
        {{"SENSORW", "1920"}, {"SENSORH", "1080"}, {"YPIXSZ", "5.8"}, {"YBINNING", "2"}, {"FOCALLEN", "400"}, {"APTDIA", "80"}});
    astro::ui::SolveOptics optics;
    optics.readFrame(path);
    std::filesystem::remove(path);
    EXPECT_EQ(optics.sensorWidth, 1920);
    EXPECT_EQ(optics.sensorHeight, 1080);
    EXPECT_EQ(optics.width, 64);
    EXPECT_EQ(optics.height, 32);
    EXPECT_EQ(optics.bin, 2);
    EXPECT_DOUBLE_EQ(optics.pixelUm, 2.9);
    EXPECT_EQ(optics.focalMm, 400);
    EXPECT_EQ(optics.apertureMm, 80);
}
