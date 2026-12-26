#include <astro/ui/workspace/MainWindow.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>
#include <string>
#include <astro/ui/widgets/forms/Widgets.hpp>
#include <astro/ui/widgets/analysis/AnalysisOverlay.hpp>
#include <astro/ui/widgets/image/ImageViewport.hpp>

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
            EXPECT_GT(image->Size.x, size.x * .60f);
            for (auto* name : {"###Output", "###Log", "###Sequence"}) {
                const auto* window = panel(name);
                ASSERT_NE(window, nullptr);
                EXPECT_NE(window->DockId, image->DockId);
                if (!window->Hidden) {
                    EXPECT_GE(window->Pos.x, camera->Rect().Max.x);
                    EXPECT_GE(window->Pos.y, image->Rect().Max.y);
                    EXPECT_NEAR(window->Pos.y, panel("###Sequence")->Pos.y, 1);
                    EXPECT_LT(window->Size.y, image->Size.y);
                }
            }
            EXPECT_TRUE(mailbox.take().empty());
        }
    }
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
