#pragma once
#include <astro/core/domain/Core.hpp>
#include <astro/ui/layout/desktop/DesktopLayout.hpp>
#include <astro/ui/layout/docking/WorkspaceLayout.hpp>
#include <astro/core/imaging/model/PreviewAnalysis.hpp>
#include <astro/ui/telemetry/fps/DisplayedFrameRate.hpp>
#include <astro/core/remote/model/RemoteState.hpp>
#include <utility>
#include <astro/ui/widgets/image/ImageViewport.hpp>
namespace astro::ui {
struct Preview {
    std::uint64_t texture{};
    int width{}, height{};
    std::string status;
    const Histogram* histogram{};
    FocusReading focus;
    std::uint64_t revision{};
};
struct UpdateNotice {
    bool available{}, manual{}, failed{};
    std::string currentVersion, latestVersion, releaseUrl, notes, error;
};
struct ControlState {
    bool viewLive{}, histogram{true}, selectFocus{}, autoScroll{true};
    int focusStep{1}, selectedRow{-1}, logLevel{};
    std::string logFilter, error;
    std::array<bool, 6> panels{};
    FocusTarget target;
    std::map<std::string, bool> sections;
    float focusScroll{};
    bool autoFocusPoint{}, viewStack{}, viewZwo{};
};
enum class Workspace { Capture, Focus, Stack, Sequence, North, Session, Log, Studio };
class MainWindow {
public:
    MainWindow(Mailbox&, Config, bool layoutLoaded = false);
    void openWorkspace(Workspace);
    Workspace workspace() const { return workspace_; }
    bool& zwoView() { return viewZwo_; }
    void render(const Snapshot&, Preview, float monitorScale, Preview captured = {}, DesktopArea desktop = {},
                Preview stacked = {});
    bool lightTheme() const { return config_.lightTheme; }
    bool nightTheme() const { return config_.nightTheme; }
    bool focusPeaking() const { return config_.focusPeaking; }
    bool starPeaking() const { return config_.starPeaking; }
    float peakingThreshold() const { return config_.peakingThreshold; }
    int takeWindowAction() {
        const int action = windowAction_;
        windowAction_ = 0;
        return action;
    }
    float uiScale() const { return config_.uiScale; }
    bool exitRequested() const { return exitRequested_; }
    FocusTarget focusTarget() const { return focusTarget_; }
    void resetLayout() {
        openWorkspace(Workspace::Studio);
        resetLayout_ = true;
    }
    bool automaticLayout() const { return automaticLayout_; }
    void automaticLayout(bool value) {
        if (value && !automaticLayout_) resetLayout_ = true;
        automaticLayout_ = value;
    }
    Config controlConfig() const;
    void controlConfig(const Config&);
    ControlState controlState() const;
    void controlState(const ControlState&);
    void controlWindow(int action) { windowAction_ = action; }
    void controlExit() { exitRequested_ = true; }
    void remoteStatus(RemoteStatus state) {
        if (!remote_.running && state.running) openPairing_ = true;
        remote_ = std::move(state);
        if (!remotePortEdited_) remotePort_ = remote_.port;
    }
    int takeRemoteAction() { return std::exchange(remoteAction_, 0); }
    int remotePort() const { return remotePort_; }
    void mcpStatus(std::string value) { mcpStatus_ = std::move(value); }
    void showUpdateNotice(UpdateNotice notice) {
        updateNotice_ = std::move(notice);
        openUpdatePopup_ = updateNotice_.available || updateNotice_.manual;
    }
    bool takeUpdateCheckRequest() { return std::exchange(updateCheckRequested_, false); }

private:
    struct NativeControlEdit {
        std::int64_t value{};
        bool automatic{}, initialized{}, dirty{};
        std::uint64_t pending{};
        double lastSentAt{-1};
        std::int64_t sentValue{};
        bool sentAutomatic{}, sent{};
    };
    std::map<int, NativeControlEdit> nativeControlEdits_;
    std::string nativeControlModel_;
    Workspace workspace_{Workspace::Studio};
    bool imageOnly_{}, inspectorHidden_{}, selectWorkspace_{true};
    void navigation(const Snapshot&);
    void workspaceBody(const Snapshot&, Preview, Preview, Preview);
    ImageViewport liveImageView_, captureImageView_, stackImageView_;
    std::string stackDirectory_;
    int lastProcessed_{};
    bool hadStackPreview_{};
    std::vector<float> qualityHistory_;
    Config::ZwoCapture zwoCaptureDraft_;
    bool zwoCaptureDirty_{}, selectRoi_{}, roiDragging_{};
    std::uint64_t captureCommand_{};
    double roiStartU_{}, roiStartV_{};
    int zoomImageWidth_{}, zoomImageHeight_{}, zoomSdkRatio_{};
    bool viewZwo_{};
    void send(Action, std::uint32_t value = 0);
    void save();
    void start(const Snapshot&);
    void single(const Snapshot&);
    void connection(const Snapshot&);
    void settings(const Snapshot&);
    void nativeControls(const Snapshot&);
    void captureControls(const Snapshot&);
    void sequence(const Snapshot&);
    void zwoRecording(const Snapshot&);
    void startRecording(bool singleFrame = false);
    void recordingFormat();
    std::uint64_t recordingCommand_{};
    void stackControls(const Snapshot&);
    void stackLevels(const Snapshot&);
    void liveView(const Snapshot&, Preview, Preview, Preview);
    void focusControls(const Snapshot&);
    void logs(const Snapshot&);
    void captureLogs(const Snapshot&);
    void output(const Snapshot&);
    void openSessionFolder();
    bool section(const char* id, const char* title, bool defaultOpen = true, bool tree = false);
    Mailbox& mailbox_;
    Config config_;
    RemoteStatus remote_;
    int remoteAction_{}, remotePort_{47654};
    bool remotePortEdited_{}, showRemoteKey_{};
    bool openPairing_{};
    UpdateNotice updateNotice_;
    bool openUpdatePopup_{}, updateCheckRequested_{};
    std::string mcpStatus_;
    std::string output_, error_, filter_;
    int windowAction_{};
    bool viewLive_{};
    std::uint64_t seenCapture_{};
    int selectedRow_{-1}, logLevel_{};
    bool autoScroll_{true};
    bool showConnection_{true}, showSettings_{true}, showLive_{true}, showSequence_{true}, showOutput_{true},
        showLog_{true};
    bool viewStack_{};
    StackDisplay stackDisplay_;
    std::uint64_t stretchRevision_{};
    bool resetLayout_{true}, exitRequested_{};
    bool showHistogram_{true}, selectFocus_{};
    bool autoFocusPoint_{};
    int focusStep_{1};
    FocusTarget focusTarget_;
    bool focusResizing_{};
    DisplayedFrameRate displayedFps_;
    bool automaticLayout_{true};
    WorkspaceLayout layoutKind_{WorkspaceLayout::Wide};
    std::array<unsigned int, 6> panelDocks_{};
    int selectDefaultTabs_{};
    bool previousConnected_{}, previousZwo_{};
    int revealSequenceFrames_{};
    std::map<std::string, bool> sections_{{"connection_details", false},
                                          {"single_capture", true},
                                          {"exposure", true},
                                          {"color", true},
                                          {"recording", true},
                                          {"save_destination", true},
                                          {"lens", true},
                                          {"peaking", true},
                                          {"star_autofocus", true},
                                          {"af_parameters", false},
                                          {"exposure_advice", true},
                                          {"sequence_details", true},
                                          {"sequence_camera", true},
                                          {"file_organization", false}};
    float focusScroll_{}, pendingFocusScroll_{-1};
};
void applyTheme(bool light = false, bool night = false);
}  // namespace astro::ui
