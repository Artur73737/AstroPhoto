#include <astro/ui/workspace/MainWindow.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>
#include <string>
#include <astro/ui/widgets/forms/Widgets.hpp>
#include <astro/ui/widgets/analysis/AnalysisOverlay.hpp>
#include <astro/ui/widgets/image/ImageViewport.hpp>

namespace astro::ui {
struct TelescopePanelLayoutTestAccess {
    static void catalog(TelescopePanel& panel,bool first) {
        if (first) {
            panel.catalog_.emplace(telescope::installedSkyCatalog());
            panel.matches_=panel.catalog_->find("",true,true);
            panel.catalogSelection_=panel.matches_.front();
            ImGui::OpenPopup("Catalogo GoTo###MountGotoCatalog");
        }
        panel.catalogDialog(false);
    }
    static void attach(TelescopePanel& panel, telescope::Link& link) {
        panel.session_.controller = std::make_unique<telescope::OnStep>(link);
        panel.connected_ = true;
    }
    static void pad(TelescopePanel& panel) {
        panel.poll();
        ImGui::BeginDisabled(!panel.connected_ || (panel.commandBusy() && !panel.heldDirection_));
        panel.directionPad(false);
        ImGui::EndDisabled();
    }
    static void flush(TelescopePanel& panel) {
        while (panel.pending_.valid()) { panel.pending_.wait(); panel.poll(); }
    }
    static void setLiveSample(TelescopePanel& panel) {
        panel.connected_ = true;
        panel.latestTelemetry_ = TelescopePanel::Telemetry{{true,false,false,false,false,false,false,'0',6},
                                                            {123.456,-4.5},{1,4,0,13}};
        panel.latestSample_ = panel.lastTelemetry_ = std::chrono::steady_clock::now();
    }
    static void checkSchedule(TelescopePanel& panel) {
        setLiveSample(panel);
        panel.telemetry_=panel.latestTelemetry_;
        panel.displayedSample_=panel.latestSample_;
        EXPECT_THROW(panel.enableAuto({15,0},"Test",2),std::logic_error);
        panel.levelConfirmed_ = true;
        panel.enableAuto({15,0},"Test",2);
        EXPECT_TRUE(panel.monitoring());
        EXPECT_EQ(panel.remainingSeconds(),420);
        panel.pollAuto();
        EXPECT_FALSE(panel.autoRunning_);
        panel.nextCheck_=std::chrono::steady_clock::now();
        panel.pollAuto();
        EXPECT_TRUE(panel.monitoring());
        EXPECT_FALSE(panel.autoRunning_);
        panel.telemetry_->status.tracking=false;
        panel.pollAuto();
        EXPECT_FALSE(panel.monitoring());
    }
    static void beginRefresh(TelescopePanel& panel,std::future<std::string> unfinished) {
        panel.pending_ = std::move(unfinished);
        panel.refreshOnly_ = true;
    }
    static void finishRefresh(TelescopePanel& panel) {
        panel.pending_.get();
    }
};
}

TEST(Setup, MultipleSitesPersistWithOpticsAndAtomicSelection) {
    using namespace astro::ui;
    const auto path = std::filesystem::temp_directory_path()/("astro-setup-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".sqlite3");
    SetupProfile a{0,"Cattolica",43.9,12.9,4,{420,70,2.9,1920,1080,1,1920,1080}};
    a.checkMinutes=7; a.driftDegrees=.032;
    auto first = saveSetup(path,a).active.value();
    a.checkMinutes=10; a.driftDegrees=.1;
    a.name="Rifugio d'alta quota"; a.latitude=46; a.longitude=-5; a.optics.focalMm=800;
    saveSetup(path,a);
    auto restored=readSetups(path);
    ASSERT_EQ(restored.profiles.size(),2u);
    EXPECT_EQ(restored.active->name,a.name);
    EXPECT_DOUBLE_EQ(restored.active->longitude,-5);
    EXPECT_THROW(saveSetup(path,a),std::invalid_argument);
    EXPECT_EQ(readSetups(path).active->name,a.name);
    a.latitude=100;
    EXPECT_THROW(saveSetup(path,a),std::invalid_argument);
    saveSetup(path,first);
    applySetup(readSetups(path).active);
    EXPECT_DOUBLE_EQ(mountPlateOpticalFieldHeight(),first.optics.fieldHeight());
    EXPECT_DOUBLE_EQ(activeSetup()->latitude,43.9);
    EXPECT_EQ(activeSetup()->checkMinutes,7);
    EXPECT_DOUBLE_EQ(activeSetup()->driftDegrees,.032);
    EXPECT_EQ(activeSetup()->optics.sensorHeight,1080);
    EXPECT_EQ(saveSetup(path,first,true).profiles.size(),1u);
    applySetup({});
    std::filesystem::remove(path);
}

TEST(TelescopePanel, PeriodicTimerWaitsDuringRecordingAndDisarmsWithoutTracking) {
    using namespace astro::ui;
    static astro::Mailbox mailbox;
    astro::Snapshot camera;
    camera.connected=true;
    camera.recording.active=true;
    mailbox.publish(camera);
    bindNorthCamera(mailbox,{});
    SetupProfile p{1,"Timer",43.9,12.9,4,{420,70,2.9,1920,1080,1,1920,1080},7,.032};
    applySetup(p);
    TelescopePanel panel;
    TelescopePanelLayoutTestAccess::checkSchedule(panel);
    mailbox.publish({});
    applySetup({});
}

TEST(TelescopePanel, ContinuousPressSurvivesReadbackAndStopsOnce) {
    struct Link final : astro::telescope::Link {
        std::string reply;
        std::vector<std::string> moves;
        void write(std::string_view command) override {
            if (command == ":GVP#") reply = "On-Step#";
            else if (command == ":GU#") reply = "NpET260#";
            else if (command == ":GRH#") reply = "01:00:00.0000#";
            else if (command == ":GDH#") reply = "+20*00:00.000#";
            else if (command == ":GT#") reply = "60.16427#";
            else if (command.starts_with(":GX")) reply = "1.0#";
            else moves.emplace_back(command);
        }
        char read() override { const char c = reply.at(0); reply.erase(0,1); return c; }
    } link;
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1024,760};
    unsigned char* pixels{};
    int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    {
        using Pad = astro::ui::TelescopePanelLayoutTestAccess;
        astro::ui::TelescopePanel panel;
        Pad::attach(panel,link);
        ImVec2 north;
        auto frame = [&] {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({350,420});
            ImGui::Begin("Pad");
            north = ImGui::GetCursorScreenPos();
            north.x += ImGui::GetContentRegionAvail().x*.5f;
            north.y += ImGui::GetFontSize()*13.f*.178f;
            Pad::pad(panel);
            bool active = ImGui::GetActiveID() == ImGui::GetID("##mount-north");
            ImGui::End();
            ImGui::Render();
            return active;
        };
        frame();
        io.AddMousePosEvent(north.x,north.y);
        frame();
        io.AddMouseButtonEvent(0,true);
        EXPECT_TRUE(frame());
        for (int i=0;i<90;++i) EXPECT_TRUE(frame());
        Pad::flush(panel);
        EXPECT_EQ(link.moves,std::vector<std::string>{":Mn#"});
        io.AddMouseButtonEvent(0,false);
        frame();
        Pad::flush(panel);
        EXPECT_EQ(link.moves,(std::vector<std::string>{":Mn#",":Qn#"}));
    }
    ImGui::DestroyContext(context);
}

TEST(TelescopePanel, BackgroundTelemetryDoesNotShiftControls) {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1024,760};
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    {
        astro::ui::TelescopePanel panel;
        panel.visible = true;
        const auto frame = [&] {
            ImGui::NewFrame();
            panel.render(false);
            ImGui::Render();
            const auto* window = ImGui::FindWindowByName("Telescopio LX200###Telescope");
            return window ? window->ContentSize.y : -1.f;
        };
        astro::ui::TelescopePanelLayoutTestAccess::setLiveSample(panel);
        frame();
        frame();
        const auto resting = frame();
        std::promise<std::string> refresh;
        astro::ui::TelescopePanelLayoutTestAccess::beginRefresh(panel,refresh.get_future());
        frame();
        EXPECT_GT(resting,0);
        EXPECT_NEAR(frame(),resting,1);
        refresh.set_value({});
        astro::ui::TelescopePanelLayoutTestAccess::finishRefresh(panel);
    }
    ImGui::DestroyContext(context);
}

TEST(TelescopePanel, CatalogFitsCompactAndWideDisplays) {
    auto* context=ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    unsigned char* pixels{};
    int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    {
        astro::ui::TelescopePanel panel;
        int frame=0;
        for (const ImVec2 size : {ImVec2{1920,1080},ImVec2{400,320},ImVec2{340,280},ImVec2{1920,1080}}) {
            io.DisplaySize=size;
            for (int i=0;i<4;++i) {
                ImGui::NewFrame();
                ImGui::Begin("Owner");
                astro::ui::TelescopePanelLayoutTestAccess::catalog(panel,frame++==0);
                ImGui::End();
                ImGui::Render();
            }
            const auto* modal=ImGui::FindWindowByName("###MountGotoCatalog");
            EXPECT_TRUE(modal && modal->Active);
            if (!modal) break;
            EXPECT_NEAR(modal->Pos.x + modal->Size.x*.5f,size.x*.5f,1.f);
            EXPECT_NEAR(modal->Pos.y + modal->Size.y*.5f,size.y*.5f,1.f);
            EXPECT_LE(modal->Size.x,std::min(550.f,size.x));
            EXPECT_LE(modal->Size.y,std::min(440.f,size.y));
            EXPECT_LE(modal->ScrollMax.y,1.f);
            EXPECT_LE(modal->ScrollMax.x,1.f);
        }
    }
    ImGui::DestroyContext(context);
}

TEST(TelescopePanel, OpensAsFloatingNonDockableWindow) {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1024, 760};
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    {
        astro::ui::TelescopePanel panel;
        panel.visible = true;
        for (int frame = 0; frame < 2; ++frame) {
            ImGui::NewFrame();
            panel.render(false);
            ImGui::Render();
        }
        const auto* window = ImGui::FindWindowByName("Telescopio LX200###Telescope");
        EXPECT_TRUE(window && (window->Flags & ImGuiWindowFlags_NoDocking) && !window->DockNode);
        if (window) {
            const auto centre = ImGui::GetMainViewport()->GetWorkCenter();
            EXPECT_NEAR(window->Rect().GetCenter().x,centre.x,1.f);
            EXPECT_NEAR(window->Rect().GetCenter().y,centre.y,1.f);
        }
    }
    ImGui::DestroyContext(context);
}

TEST(ImageViewport, WheelKeepsPointerAnchoredAndPanStaysInsideImage) {
    astro::ui::ImageViewport view;
    view.wheel(4, .3, .4);
    EXPECT_NEAR(view.left() + .3 * view.span(), .3, 1e-12);
    EXPECT_NEAR(view.top() + .4 * view.span(), .4, 1e-12);
    view.pan(100, -100);
    EXPECT_GE(view.left(), 0);
    EXPECT_LE(view.top() + view.span(), 1);
    view.wheel(100, .5, .5);
    EXPECT_EQ(view.zoom, 32);
    view.wheel(-100, .5, .5);
    EXPECT_EQ(view.zoom, 1);
    EXPECT_DOUBLE_EQ(view.cx, .5);
    EXPECT_DOUBLE_EQ(view.cy, .5);
}

namespace {
TEST(DisplayedFrameRate, CountsDisplayedFramesInsteadOfUiRedrawsOrCameraSequenceGaps) {
    astro::ui::DisplayedFrameRate fps;
    EXPECT_EQ(fps.update(10, 0), 0);
    EXPECT_EQ(fps.update(10, .01), 0);
    EXPECT_NEAR(fps.update(20, .1), 10, 1e-9);
    EXPECT_NEAR(fps.update(40, .2), 10, 1e-9);
    EXPECT_NEAR(fps.update(40, .25), 8, 1e-9);
    EXPECT_EQ(fps.update(40, 1.3), 0);
    EXPECT_EQ(fps.update(50, 1.4), 0);
    EXPECT_NEAR(fps.update(60, 1.5), 10, 1e-9);
}
TEST(DisplayedFrameRate, ResetsAcrossDisconnectClockResetAndRevisionRestart) {
    astro::ui::DisplayedFrameRate fps;
    fps.update(100, 5);
    EXPECT_NEAR(fps.update(101, 5.05), 20, 1e-8);
    EXPECT_EQ(fps.update(1, 5.1), 0);
    EXPECT_NEAR(fps.update(2, 5.15), 20, 1e-8);
    EXPECT_EQ(fps.update(3, 0), 0);
    fps.reset();
    EXPECT_EQ(fps.update(4, .05), 0);
    EXPECT_EQ(fps.update(0, .1), 0);
}
TEST(StellarFocusControls, CanStartWithZeroStarsButStillRequiresAfLiveViewAndManualExposure) {
    astro::Snapshot s;
    s.connected = true;
    s.liveView = true;
    s.manualFocusExposure = true;
    s.lensFocus.state = astro::LensFocusState::Ready;
    ASSERT_TRUE(s.stars.stars.empty());
    EXPECT_TRUE(astro::ui::widgets::canStartStarFocus(s));
    s.manualFocusExposure = false;
    EXPECT_FALSE(astro::ui::widgets::canStartStarFocus(s));
    s.manualFocusExposure = true;
    s.liveView = false;
    EXPECT_FALSE(astro::ui::widgets::canStartStarFocus(s));
    s.liveView = true;
    s.lensFocus.state = astro::LensFocusState::ManualFocus;
    EXPECT_FALSE(astro::ui::widgets::canStartStarFocus(s));
}
TEST(LensFocusControls, OnlyEnableForConnectedIdleLiveViewWithAfLens) {
    astro::Snapshot s;
    EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
    s.connected = true;
    s.liveView = true;
    for (auto state : {astro::LensFocusState::Unknown, astro::LensFocusState::NoLens,
                       astro::LensFocusState::ManualFocus, astro::LensFocusState::Unsupported}) {
        s.lensFocus.state = state;
        EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
    }
    s.lensFocus.state = astro::LensFocusState::Ready;
    EXPECT_TRUE(astro::ui::widgets::canDriveFocus(s));
    s.liveView = false;
    EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
    s.liveView = true;
    for (auto state : {astro::SequenceState::Running, astro::SequenceState::Paused, astro::SequenceState::Stopping}) {
        s.progress.state = state;
        EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
    }
    s.progress.state = astro::SequenceState::Idle;
    s.connected = false;
    EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
    s.connected = true;
    s.autofocus.phase = astro::StarFocusPhase::Sampling;
    EXPECT_FALSE(astro::ui::widgets::canDriveFocus(s));
}
TEST(PointFocusOverlay, DistinguishesOffEmptyAndSparseCoverage) {
    astro::ui::setLanguage("en");
    astro::FocusReading f;
    f.peakingMeasured = true;
    EXPECT_NE(astro::ui::focusMeasurementText(f, false).find("Peaking: off"), std::string::npos);
    EXPECT_NE(astro::ui::focusMeasurementText(f, true).find("0 pixels - no signal"), std::string::npos);
    f.peakingPixels = 1;
    f.peakingFraction = 1. / 4096;
    EXPECT_NE(astro::ui::focusMeasurementText(f, true).find("0.02% (1 px)"), std::string::npos);
    astro::ui::setLanguage("it");
    EXPECT_NE(astro::ui::focusMeasurementText(f, false).find("disattivato"), std::string::npos);
}
TEST(ImGuiProperties, ReadOnlyCurrentValueUsesItsLabelWithoutAddingChoices) {
    astro::ui::setLanguage("it");
    astro::CameraProperty p{astro::Property::ExposureMode, 3, {}, false, "M - Manuale"};
    EXPECT_EQ(astro::ui::widgets::label(p, 3), "M - Manuale");
    EXPECT_TRUE(p.choices.empty());
    EXPECT_FALSE(p.writable);
    EXPECT_EQ(astro::ui::widgets::label(p, 99), "Non disponibile");
}
// Exercise the real ImGui layout/docking engine, without a camera or GPU backend.
struct UiContext {
    UiContext(float width, float height, float scale = 1) {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.DisplaySize = {width, height};
        io.DeltaTime = 1.0f / 60;
        ImFontConfig font;
        font.SizePixels = 13 * scale;
        io.Fonts->AddFontDefault(&font);
        io.Fonts->Build();
        astro::ui::applyTheme();
        ImGui::GetStyle().ScaleAllSizes(scale);
    }
    ~UiContext() { ImGui::DestroyContext(); }
    void render(astro::ui::MainWindow& ui, float scale = 1) {
        for (int i = 0; i < 4; ++i) {
            ImGui::NewFrame();
            ui.render({}, {}, scale);
            ImGui::Render();
        }
    }
};
ImGuiWindow* panel(const char* name) {
    return ImGui::FindWindowByName(name);
}
TEST(ImGuiDesktop, EnglishLabelsKeepWindowIdentityAndLayout) {
    UiContext context(1600, 900);
    astro::Mailbox mailbox;
    astro::Config config;
    config.language = "en";
    astro::ui::MainWindow ui(mailbox, config);
    context.render(ui);
    auto* camera = panel("Camera###Camera");
    ASSERT_NE(camera, nullptr);
    EXPECT_EQ(camera, panel("Fotocamera###Camera"));
    EXPECT_STREQ(astro::ui::tr("Impostazioni"), "Settings");
    EXPECT_STREQ(astro::ui::tr("Soglia"), "Threshold");
    EXPECT_STREQ(astro::ui::tr("M - Manuale"), "M - Manual");
    EXPECT_STREQ(astro::ui::tr("RAW + JPEG L Normale"), "RAW + JPEG L Normal");
    EXPECT_EQ(astro::ui::translatedMessage("Prossimo scatto tra 12 s"), "Next capture in 12 s");
    EXPECT_EQ(astro::ui::translatedMessage("Anteprima incorporata CR2 | foto.CR2"), "Embedded CR2 preview | foto.CR2");
    astro::ui::setLanguage("it");
    EXPECT_STREQ(astro::ui::tr("Impostazioni"), "Impostazioni");
    EXPECT_EQ(astro::ui::translatedMessage("Connessa: Canon EOS 1100D"), "Connessa: Canon EOS 1100D");
    astro::ui::setLanguage("en");
    EXPECT_EQ(astro::ui::translatedMessage("Connessa: Canon EOS 1100D"), "Connected: Canon EOS 1100D");
    config.language = "it";
    ui.controlConfig(config);
    EXPECT_EQ(mailbox.logLanguage(), "it");
    EXPECT_EQ(astro::ui::translatedMessage("Connessa: Canon EOS 1100D"), "Connessa: Canon EOS 1100D");
}
TEST(ImGuiDesktop, NativeCameraControlsFitNarrowDockWithoutHorizontalOverflow) {
    UiContext context(1000, 700);
    astro::Mailbox mailbox;
    astro::Config config;
    config.language = "en";
    astro::ui::MainWindow ui(mailbox, config);
    astro::Snapshot state;
    state.connected = state.backendAvailable = true;
    state.model = "ZWO ASI662MC";
    state.cameraModule.id = "zwo_asi";
    astro::CaptureSettings capture;
    capture.sensorWidth = 1920;
    capture.sensorHeight = 1080;
    capture.value.width = 1920;
    capture.value.height = 1080;
    capture.bins = {1, 2};
    capture.pixelFormats = {{0, "RAW8"}, {1, "RGB24"}, {2, "RAW16"}, {3, "MONO8"}};
    capture.outputFormats = {"fits", "png", "tiff", "ser"};
    state.capture = capture;
    state.deviceControls = {
        {0, "Gain", "Gain", 0, 600, 226, false, true, true},
        {1, "Exposure", "Exposure Time(us)", 32, 2000000000, 33333, false, true, true},
        {12, "AutoExpTargetBrightness", "Auto exposure target brightness", 50, 160, 100, false, false, true}};
    state.deviceControls[1].unit = "us";
    state.deviceControls[1].logarithmic = true;
    state.deviceControls[2].category = "Auto exposure and miscellaneous";
    for (int i = 0; i < 4; ++i) {
        ImGui::NewFrame();
        ui.render(state, {}, 1);
        ImGui::Render();
    }
    auto* camera = panel("Camera###Camera");
    ASSERT_NE(camera, nullptr);
    EXPECT_LE(camera->ContentSize.x, camera->InnerRect.GetWidth() + 1);
    EXPECT_EQ(camera->ScrollMax.x, 0);
    EXPECT_TRUE(mailbox.take().empty());
    const auto presentation = ui.controlConfig().nativeControlUi;
    ASSERT_EQ(presentation.size(), 3);
    EXPECT_TRUE(presentation.at("zwo_asi/ZWO ASI662MC/1").logarithmic);
}
TEST(ImGuiDesktop, ZwoCaptureUsesDedicatedPanelAndPreservesCanonPlan) {
    UiContext context(1000, 700);
    astro::Mailbox mailbox;
    astro::Config config;
    config.language = "en";
    config.sequence.push_back({astro::FrameType::Dark, 3});
    astro::ui::MainWindow ui(mailbox, config);
    astro::Snapshot state;
    state.connected = state.backendAvailable = true;
    state.cameraModule.id = "zwo_asi";
    state.capture = astro::CaptureSettings{};
    state.lastCapture.revision = 1;
    state.liveView = true;
    for (int i = 0; i < 5; ++i) {
        ImGui::NewFrame();
        ui.render(state, {}, 1);
        ImGui::Render();
    }
    auto* capture = panel("ZWO Capture###Sequence");
    ASSERT_NE(capture, nullptr);
    EXPECT_EQ(std::string(capture->Name), "ZWO Capture###Sequence");
    EXPECT_LE(capture->ContentSize.x, capture->InnerRect.GetWidth() + 1);
    EXPECT_EQ(capture->ScrollMax.x, 0);
    ASSERT_EQ(ui.controlConfig().sequence.size(), 1);
    EXPECT_EQ(ui.controlConfig().sequence[0].type, astro::FrameType::Dark);
    EXPECT_TRUE(mailbox.take().empty());
    EXPECT_TRUE(ui.controlState().viewLive);
    state.capture.reset();
    state.cameraModule.id = "canon_1100d";
    for (int i = 0; i < 3; ++i) {
        ImGui::NewFrame();
        ui.render(state, {}, 1);
        ImGui::Render();
    }
    EXPECT_EQ(std::string(panel("###Sequence")->Name), "Sequences###Sequence");
}
TEST(ImGuiWorkspace, AllPanelsDockInsideOneContainer) {
    UiContext context(1920, 1080);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    ASSERT_NE(panel("###Toolbar"), nullptr);
    for (const auto* name : {"###Camera", "###LiveView", "###Sequence", "###Output", "###Log"}) {
        const auto* p = panel(name);
        ASSERT_NE(p, nullptr);
        EXPECT_NE(p->DockId, 0u);
        EXPECT_EQ(p->Viewport, ImGui::GetMainViewport());
    }
    EXPECT_EQ(ImGui::GetPlatformIO().Viewports.Size, 1);
    EXPECT_FALSE(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable);
}
TEST(ImGuiWorkspace, CanonSequenceAndLogRemainVisibleInSeparateAutomaticDocks) {
    for (const auto size : {ImVec2{900, 650}, ImVec2{1400, 900}, ImVec2{1920, 1080}}) {
        UiContext context(size.x, size.y);
        astro::Mailbox mailbox;
        astro::ui::MainWindow ui(mailbox, {});
        astro::Snapshot state;
        state.connected = true;
        state.cameraModule.id = "canon_eos_1100d";
        for(int i = 0; i < 5; ++i) { ImGui::NewFrame(); ui.render(state, {}, 1); ImGui::Render(); }
        ASSERT_NE(panel("###Sequence"), nullptr);
        EXPECT_FALSE(panel("###Sequence")->Hidden);
        EXPECT_NE(panel("###Sequence")->DockId, panel("###Log")->DockId);
        auto saved = ui.controlState(); saved.panels[3] = false; ui.controlState(saved);
        state.connected = false;
        ImGui::NewFrame(); ui.render(state, {}, 1); ImGui::Render();
        state.connected = true;
        for(int i = 0; i < 5; ++i) { ImGui::NewFrame(); ui.render(state, {}, 1); ImGui::Render(); }
        EXPECT_TRUE(ui.controlState().panels[3]);
        EXPECT_FALSE(panel("###Sequence")->Hidden);
    }
}
TEST(ImGuiDesktop, ImageTabsFollowClicksAndExternalViewChangesWithoutCameraCommands) {
    UiContext context(1280, 780);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    auto* image = panel("###LiveView");
    ASSERT_NE(image, nullptr);
    auto* tabs = GImGui->TabBars.GetByKey(image->GetID("Image modes"));
    ASSERT_NE(tabs, nullptr);
    ASSERT_GE(tabs->Tabs.Size, 3);
    auto click = [&](int index) {
        const auto& tab = tabs->Tabs[index];
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(tabs->BarRect.Min.x + tab.Offset + tab.Width * .5f, tabs->BarRect.GetCenter().y);
        context.render(ui);
        io.AddMouseButtonEvent(0, true);
        context.render(ui);
        io.AddMouseButtonEvent(0, false);
        context.render(ui);
    };
    click(1);
    EXPECT_TRUE(ui.controlState().viewLive);
    click(2);
    EXPECT_TRUE(ui.controlState().viewStack);
    auto state = ui.controlState();
    state.viewLive = false;
    state.viewStack = false;
    ui.controlState(state);
    context.render(ui);
    EXPECT_EQ(tabs->SelectedTabId, tabs->Tabs[0].ID);
    EXPECT_TRUE(mailbox.take().empty());
}
TEST(ImGuiDesktop, FocusControlsStayToTheRightOfThePreview) {
    UiContext context(1600, 900);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    ImGuiWindow* preview = nullptr;
    ImGuiWindow* controls = nullptr;
    for (auto* window : GImGui->Windows) {
        std::string name = window->Name;
        if (name.find("/Preview_") != std::string::npos) preview = window;
        if (name.find("/Focus controls_") != std::string::npos) controls = window;
    }
    ASSERT_NE(preview, nullptr);
    ASSERT_NE(controls, nullptr);
    EXPECT_LE(preview->Pos.x + preview->Size.x, controls->Pos.x);
    EXPECT_NEAR(preview->Pos.y, controls->Pos.y, 1);
    EXPECT_GT(preview->Size.x, controls->Size.x);
}
TEST(ImGuiWorkspace, CustomizedTabsSurviveRestartAndResize) {
    std::string settings;
    {
        UiContext context(1920, 1080);
        astro::Mailbox mailbox;
        astro::ui::MainWindow ui(mailbox, {});
        context.render(ui);
        ui.automaticLayout(false);
        ImGui::DockBuilderDockWindow("###Camera", panel("###LiveView")->DockId);
        context.render(ui);
        ASSERT_EQ(panel("###Camera")->DockId, panel("###LiveView")->DockId);
        std::size_t size{};
        const char* data = ImGui::SaveIniSettingsToMemory(&size);
        settings.assign(data, size);
    }
    {
        UiContext context(1280, 800);
        ImGui::LoadIniSettingsFromMemory(settings.data(), settings.size());
        astro::Mailbox mailbox;
        astro::ui::MainWindow ui(mailbox, {}, true);
        ui.automaticLayout(false);
        context.render(ui);
        EXPECT_EQ(panel("###Camera")->DockId, panel("###LiveView")->DockId);
        ImGui::GetIO().DisplaySize = {1100, 720};
        context.render(ui);
        EXPECT_EQ(panel("###Camera")->DockId, panel("###LiveView")->DockId);
        ui.resetLayout();
        context.render(ui);
        EXPECT_NE(panel("###Camera")->DockId, panel("###LiveView")->DockId);
    }
}
TEST(ImGuiWorkspace, CameraSpansLeftEdgeBesideImageAndTools) {
    for (auto size : {ImVec2{800, 600}, ImVec2{1280, 780}, ImVec2{1920, 1080}}) {
        for (bool zwo : {false, true}) {
            UiContext context(size.x, size.y);
            astro::Mailbox mailbox;
            astro::ui::MainWindow ui(mailbox, {});
            astro::Snapshot s;
            s.connected = true;
            s.cameraModule.id = zwo ? "zwo_asi" : "canon_eos_1100d";
            for (int i = 0; i < 5; ++i) {
                ImGui::NewFrame();
                ui.render(s, {}, 1);
                ImGui::Render();
            }
            const auto* image = panel("###LiveView");
            ASSERT_NE(image, nullptr);
            EXPECT_FALSE(image->Hidden);
            const auto* camera = panel("###Camera");
            ASSERT_NE(camera, nullptr);
            EXPECT_FALSE(camera->Hidden);
            EXPECT_EQ(panel("###Connection"), nullptr);
            EXPECT_LT(camera->Size.x, 270.f);
            EXPECT_TRUE(ui.controlState().panels[0]);
            EXPECT_NEAR(camera->Pos.y, image->Pos.y, 1);
            EXPECT_NEAR(camera->Rect().Max.y, panel("###Sequence")->Rect().Max.y, 1);
            EXPECT_LE(camera->Rect().Max.x, image->Pos.x);
            const auto* acquisition = panel("###Sequence");
            EXPECT_FALSE(acquisition->Hidden);
            if (zwo) {
                EXPECT_GE(acquisition->Pos.x, image->Rect().Max.x);
                EXPECT_NEAR(acquisition->Pos.y, camera->Pos.y, 1);
                EXPECT_NEAR(acquisition->Size.y, camera->Size.y, 1);
                EXPECT_GT(image->Size.x, size.x * .42f);
            } else {
                EXPECT_GE(acquisition->Pos.y, image->Rect().Max.y);
                EXPECT_GT(image->Size.x, size.x * .60f);
            }
            for (auto* name : {"###Output", "###Log"}) {
                const auto* window = panel(name);
                ASSERT_NE(window, nullptr);
                EXPECT_NE(window->DockId, image->DockId);
                if (!window->Hidden) {
                    EXPECT_GE(window->Pos.x, camera->Rect().Max.x);
                    EXPECT_GE(window->Pos.y, image->Rect().Max.y);
                    if (zwo)
                        EXPECT_LE(window->Rect().Max.x, acquisition->Pos.x);
                    else
                        EXPECT_NEAR(window->Pos.y, acquisition->Pos.y, 1);
                    EXPECT_LT(window->Size.y, image->Size.y);
                }
            }
            EXPECT_TRUE(mailbox.take().empty());
        }
    }
}
TEST(ImGuiWorkspace, RecordingControlsStayFixedDuringExposureReadoutAndIdle) {
    UiContext context(1440, 900);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    astro::Snapshot s;
    s.connected = true;
    s.cameraModule.id = "zwo_asi";
    auto render = [&] {
        for (int i = 0; i < 4; ++i) {
            ImGui::NewFrame();
            ui.render(s, {}, 1);
            ImGui::Render();
        }
        return panel("###Sequence")->ContentSize.y;
    };
    const float idle = render();
    EXPECT_GT(idle, 100);
    s.streamExposure.active = true;
    s.streamExposure.seconds = 2;
    s.streamExposure.started = std::chrono::steady_clock::now();
    EXPECT_EQ(render(), idle);
    s.streamExposure.started -= std::chrono::seconds(3);
    EXPECT_EQ(render(), idle);
    s.streamExposure.seconds = .1;
    EXPECT_EQ(render(), idle);
    s.streamExposure.active = false;
    EXPECT_EQ(render(), idle);
    s.cameraModule.id = "canon_eos_1100d";
    render();
    EXPECT_GE(panel("###Sequence")->Pos.y, panel("###LiveView")->Rect().Max.y);
    EXPECT_TRUE(mailbox.take().empty());
}
TEST(ImGuiWorkspace, AutomaticLayoutRegroupsAtNarrowWidthsAndRestoresColumns) {
    UiContext context(1920, 1080);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    EXPECT_NE(panel("###Camera")->DockId, panel("###LiveView")->DockId);
    ImGui::GetIO().DisplaySize = {800, 600};
    context.render(ui);
    EXPECT_EQ(panel("###Output")->DockId, panel("###Log")->DockId);
    EXPECT_NE(panel("###Output")->DockId, panel("###Camera")->DockId);
    EXPECT_NE(panel("###Camera")->DockId, panel("###LiveView")->DockId);
    EXPECT_NE(panel("###Sequence")->DockId, panel("###LiveView")->DockId);
    EXPECT_FALSE(panel("###Sequence")->Hidden);
    EXPECT_FALSE(panel("###LiveView")->Hidden);
    ImGui::GetIO().DisplaySize = {1920, 1080};
    context.render(ui);
    EXPECT_NE(panel("###Camera")->DockId, panel("###LiveView")->DockId);
    EXPECT_NE(panel("###Sequence")->DockId, panel("###LiveView")->DockId);
}
TEST(ImGuiWorkspace, ClosedPanelsReopenAndUndockedPanelsReturnToContainer) {
    UiContext context(1600, 900);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    auto state = ui.controlState();
    state.panels[1] = false;
    ui.controlState(state);
    context.render(ui);
    state.panels[1] = true;
    ui.controlState(state);
    context.render(ui);
    EXPECT_NE(panel("###Camera")->DockId, 0u);
    ImGui::DockBuilderDockWindow("###Camera", 0);
    context.render(ui);
    EXPECT_NE(panel("###Camera")->DockId, 0u);
    EXPECT_EQ(panel("###Camera")->Viewport, ImGui::GetMainViewport());
}
TEST(ImGuiWorkspace, VisiblePanelsStayInsideClientAreaWithoutOverlapAtDifferentDpi) {
    for (const auto size :
         {ImVec2{640, 480}, ImVec2{800, 600}, ImVec2{1280, 720}, ImVec2{1920, 1080}, ImVec2{2560, 1440}})
        for (float dpi : {.75f, 1.f, 1.5f, 2.f}) {
            UiContext context(size.x, size.y, dpi);
            astro::Mailbox mailbox;
            astro::ui::MainWindow ui(mailbox, {});
            context.render(ui, dpi);
            const ImRect work({0, 0}, size);
            std::vector<ImRect> visible;
            for (const auto* name :
                 {"###Camera", "###LiveView", "###Sequence", "###Output", "###Log"}) {
                const auto* p = panel(name);
                ASSERT_NE(p, nullptr);
                SCOPED_TRACE(std::string(name) + " " + std::to_string(size.x) + " dpi=" + std::to_string(dpi));
                EXPECT_NE(p->DockId, 0u);
                EXPECT_EQ(p->Viewport, ImGui::GetMainViewport());
                if (p->Hidden) continue;
                EXPECT_TRUE(work.Contains(p->Rect()));
                for (const auto& other : visible)
                    EXPECT_FALSE(p->Rect().Overlaps(other));
                visible.push_back(p->Rect());
            }
        }
}
TEST(ImGuiWorkspace, NarrowPreviewPlacesFocusBelowImage) {
    UiContext context(640, 600);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    context.render(ui);
    ImGuiWindow *preview = nullptr, *controls = nullptr;
    for (auto* w : GImGui->Windows) {
        std::string name = w->Name;
        if (name.find("/Preview_") != std::string::npos) preview = w;
        if (name.find("/Focus controls_") != std::string::npos) controls = w;
    }
    ASSERT_NE(preview, nullptr);
    ASSERT_NE(controls, nullptr);
    EXPECT_LE(preview->Pos.y + preview->Size.y, controls->Pos.y);
    EXPECT_NEAR(preview->Pos.x, controls->Pos.x, 1);
}
TEST(ImGuiDesktop, RoundedStyleSurvivesThemeChange) {
    UiContext context(1600, 900);
    EXPECT_GT(ImGui::GetStyle().FrameRounding, 0);
    EXPECT_GT(ImGui::GetStyle().WindowRounding, 0);
    astro::ui::applyTheme(true);
    EXPECT_GT(ImGui::GetStyle().FrameRounding, 0);
    EXPECT_GT(ImGui::GetStyle().WindowRounding, 0);
}
TEST(ImGuiWorkspace, StackPhaseAndExposureUseOneFixedRow) {
    UiContext context(1440, 900);
    astro::Mailbox mailbox;
    astro::ui::MainWindow ui(mailbox, {});
    auto state = ui.controlState();
    state.viewStack = true;
    ui.controlState(state);
    astro::Snapshot s;
    auto height = [&] {
        for (int i = 0; i < 4; ++i) {
            ImGui::NewFrame();
            ui.render(s, {}, 1);
            ImGui::Render();
        }
        for (auto* child : GImGui->Windows)
            if (std::string(child->Name).find("/Stack controls_") != std::string::npos)
                return child->ContentSize.y;
        return -1.f;
    };
    const float idle = height();
    ASSERT_GT(idle, 0);
    s.stack.active = true;
    s.stack.exposureSeconds = 12;
    s.stack.exposureElapsed = 6;
    s.stack.phase = "exposing";
    EXPECT_EQ(height(), idle);
    s.stack.phase = "registering";
    EXPECT_EQ(height(), idle);
    EXPECT_TRUE(mailbox.take().empty());
}
TEST(ImGuiWorkspace, LiveStackIsAModeInsideImageWithoutAnotherDockPanel) {
    for (const auto size : {ImVec2{1920, 1080}, ImVec2{640, 600}}) {
        UiContext context(size.x, size.y);
        astro::Mailbox mailbox;
        astro::ui::MainWindow ui(mailbox, {});
        auto state = ui.controlState();
        state.viewStack = true;
        ui.controlState(state);
        context.render(ui);
        EXPECT_EQ(panel("###LiveStack"), nullptr);
        auto* image = panel("###LiveView");
        ASSERT_NE(image, nullptr);
        ImGuiWindow *preview = nullptr, *controls = nullptr;
        for (auto* w : GImGui->Windows) {
            std::string name = w->Name;
            if (w->ParentWindow == image && name.find("/Preview_") != std::string::npos) preview = w;
            if (w->ParentWindow == image && name.find("/Stack controls_") != std::string::npos) controls = w;
        }
        ASSERT_NE(preview, nullptr);
        ASSERT_NE(controls, nullptr);
        EXPECT_EQ(preview->ParentWindow, image);
        EXPECT_EQ(controls->ParentWindow, image);
        if (size.x > 1000)
            EXPECT_LE(preview->Pos.x + preview->Size.x, controls->Pos.x);
        else
            EXPECT_LE(preview->Pos.y + preview->Size.y, controls->Pos.y);
    }
}
}  // namespace
