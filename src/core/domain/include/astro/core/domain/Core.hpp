#pragma once
#include <astro/core/focus/model/StarFocusData.hpp>
#include <astro/core/stacking/model/LiveStack.hpp>
#include <astro/core/imaging/model/StreamExposure.hpp>
#include <chrono>
#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace astro {
using SteadyTime = std::chrono::steady_clock::time_point;
enum class Property {
    Iso,
    Aperture,
    Shutter,
    ExposureMode,
    WhiteBalance,
    ColorTemperature,
    PictureStyle,
    ImageQuality,
    Gain,
    ExposureMicroseconds
};
std::string propertyName(Property);
double shutterSeconds(const std::string&);
std::filesystem::path pathFromUtf8(const std::string&);
struct Choice {
    std::uint32_t value{};
    std::string label;
};
struct CameraProperty {
    Property id{};
    std::uint32_t value{};
    std::vector<Choice> choices;
    bool writable{};
    std::string currentLabel;
};
enum class FrameType { Light, Dark, Flat, Bias };
std::string frameName(FrameType);
enum class SequenceState { Idle, Running, Paused, Stopping, Error };
std::string stateName(SequenceState);
struct SequenceItem {
    FrameType type{FrameType::Light};
    int count{1};
    double exposureSeconds{1};
    double delaySeconds{};
    double intervalSeconds{};
    bool bulb{};
    std::map<Property, std::uint32_t> settings;
    std::string outputFormat{"fits"};
    bool scientificRaw{};
};
enum class SaveDestination { PcOnly, PcAndCamera };
struct NativeControlUi {
    bool hidden{}, logarithmic{};
    int widget{}, order{}, exposureUnit{1};  // automatic / slider / numeric; us / ms / s
    std::int64_t step{1};
};
struct FrameRecordingOptions {
    std::uint64_t frames{1000};  // Both limits zero = until stopped.
    double seconds{};
    std::string format{"ser"};
    FrameType type{FrameType::Light};
    int memoryMiB{256};
};
struct FrameRecordingStatus {
    bool active{}, finishing{}, complete{};
    std::uint64_t received{}, written{}, sdkDropped{}, queueDropped{};
    double elapsed{}, fps{};
    std::uint64_t frameLimit{};
    double timeLimit{};
    std::string directory, file, error;
};
struct Config {
    FrameRecordingOptions recording;
    struct ZwoCapture {
        int width{}, height{}, x{}, y{}, bin{1}, pixelFormat{2};
        bool hardwareBin{}, highSpeed{true}, debayerPreview{true};
        double previewFps{};  // 0 = maximum; independent of USB bandwidth
        bool operator==(const ZwoCapture&) const = default;
    } zwo;
    std::map<std::string, NativeControlUi> nativeControlUi;
    bool nativeApplyOnRelease{true};
    std::string cameraModule{"auto"};
    std::filesystem::path outputDirectory{"output"};
    std::string sessionName{"session"};
    int tickMs{20}, liveViewMs{1}, liveAnalysisMs{250}, lensPollMs{500}, downloadTimeoutSeconds{120}, busyRetries{3},
        retryDelayMs{250};
    int keepAliveSeconds{10}, reconnectAttempts{12}, reconnectDelayMs{1000};
    int windowWidth{1400}, windowHeight{900}, maxLogEntries{1000};
    float uiScale{1.0f};
    bool lightTheme{};
    bool nightTheme{};  // desktop display only; mutually exclusive with Light
    std::string language{"it"};
    bool focusPeaking{};
    bool starPeaking{};
    bool turboLiveStream{};
    int liveViewMaxEdge{};
    float peakingThreshold{35.0f};
    SaveDestination saveDestination{SaveDestination::PcOnly};
    bool crosshairEnabled{true};
    std::string crosshairShape{"cross"};
    std::string skippedUpdateVersion;
    SequenceItem singleCapture;
    StarFocusOptions starFocus;
    StackOptions liveStack;
    std::uint64_t reserveBytes{268435456};
    std::vector<SequenceItem> sequence;
    std::map<Property, std::map<std::uint32_t, std::string>> labels;
};
void validate(const Config&);
void validateItem(const SequenceItem&);
class CameraError : public std::runtime_error {
public:
    CameraError(std::string message, bool retryable = false, bool disconnected = false)
        : std::runtime_error(std::move(message)), retryable(retryable), disconnected(disconnected) {}
    bool retryable;
    bool disconnected;
};
struct CaptureResult {
    bool complete{};
    std::vector<std::filesystem::path> files;
};
struct CapturedPhoto {
    std::uint64_t revision{};
    FrameType type{FrameType::Light};
    std::vector<std::filesystem::path> files;
    std::optional<std::chrono::system_clock::time_point> exposureMidpoint;
    std::uint64_t commandId{};
};
struct ImageRect {
    int x{}, y{}, width{}, height{};
};
struct PreviewRegion {
    double x{}, y{}, width{1}, height{1};
    std::string description;
};
struct CameraModuleInfo {
    std::string id, name;
    std::vector<int> zoomRatios, focusSteps;
    std::string rawFormat;
    bool pointAutofocus{};
};
struct LiveFrame {
    std::vector<std::uint8_t> jpeg;
    std::uint64_t revision{};
    int zoom{1}, coordinateWidth{}, coordinateHeight{}, imageX{}, imageY{};
    ImageRect zoomRect;
    PreviewRegion previewRegion;
};
enum class LensFocusState { Unknown, NoLens, ManualFocus, Ready, Unsupported };
struct LensFocusStatus {
    LensFocusState state{LensFocusState::Unknown};
    std::string detail;
};
enum class PointAfPhase { Idle, Running, Complete, Failed, Cancelled };
struct PointAfStatus {
    PointAfPhase phase{PointAfPhase::Idle};
    double u{.5}, v{.5};
    std::string detail;
    bool active() const { return phase == PointAfPhase::Running; }
};
struct DeviceControl {
    int id{};
    std::string name, description;
    std::int64_t minimum{}, maximum{}, value{};
    bool automatic{}, autoSupported{}, writable{};
    std::string category{"Camera controls"}, unit;
    double displayScale{1};
    std::vector<Choice> choices;
    std::int64_t defaultValue{};
    bool logarithmic{};
};
struct CaptureSettings {
    Config::ZwoCapture value;
    int sensorWidth{}, sensorHeight{};
    std::vector<int> bins;
    std::vector<Choice> pixelFormats;
    std::vector<std::string> outputFormats;
};
class ICamera {
public:
    virtual ~ICamera() = default;
    virtual std::string connect() = 0;
    virtual std::vector<DeviceControl> deviceControls() { return {}; }
    virtual std::optional<CaptureSettings> captureSettings() { return {}; }
    virtual void configureCapture(const Config::ZwoCapture&) { throw CameraError("Capture geometry unavailable"); }
    virtual void startFrameRecording(const FrameRecordingOptions&, const std::filesystem::path&, std::uint64_t) {
        throw CameraError("Continuous frame capture unavailable");
    }
    virtual void stopFrameRecording() {}
    virtual void failFrameRecording(const std::string&) {}
    virtual FrameRecordingStatus frameRecordingStatus() { return {}; }
    virtual StreamExposure streamExposure() { return {}; }
    virtual void setDeviceControl(int, std::int64_t, bool) { throw CameraError("Native controls unavailable"); }
    virtual void selectModule(const std::string& selection) {
        if (selection != "auto") throw CameraError("Camera module selection not supported by this backend");
    }
    virtual CameraModuleInfo activeModule() const { return {}; }
    virtual void disconnect() = 0;
    virtual bool connected() const = 0;
    virtual void pump() = 0;
    virtual std::vector<CameraProperty> properties() = 0;
    virtual void set(Property, std::uint32_t) = 0;
    virtual void prepareHost(std::uint64_t availableBytes, SaveDestination destination) = 0;
    virtual void beginCapture(const SequenceItem&, const std::filesystem::path& stem) = 0;
    virtual CaptureResult pollCapture() = 0;
    virtual void abortCapture() = 0;
    virtual void setLiveView(bool) = 0;
    virtual LiveFrame liveFrame() = 0;
    virtual void focus(int step) = 0;
    virtual LensFocusStatus lensFocusStatus() = 0;
    virtual bool manualExposureForFocus() = 0;
    virtual void zoom(int ratio) = 0;
    virtual void startPointAutofocus(double, double) {
        throw CameraError("Point autofocus is not supported by this camera");
    }
    virtual PointAfStatus pollPointAutofocus() { return {}; }
    virtual void stopPointAutofocus() {}
};
class IClock {
public:
    virtual ~IClock() = default;
    virtual SteadyTime steadyNow() const = 0;
    virtual std::chrono::system_clock::time_point utcNow() const = 0;
};
class IFileSystem {
public:
    virtual ~IFileSystem() = default;
    virtual void createDirectories(const std::filesystem::path&) = 0;
    virtual std::uint64_t available(const std::filesystem::path&) = 0;
    virtual bool exists(const std::filesystem::path&) const = 0;
    virtual std::vector<std::filesystem::path> rawFiles(const std::filesystem::path&) const {
        throw std::runtime_error("RAW folder enumeration unavailable");
    }
};
class FileOrganizer {
public:
    FileOrganizer(IFileSystem&, IClock&);
    std::filesystem::path stem(const Config&, const SequenceItem&, std::uint64_t counter);
    void prepare(const Config&);
    std::filesystem::path session(const Config&) const;

private:
    IFileSystem& files_;
    IClock& clock_;
};
// Output / local date (YYYY-MM-DD) / session name: where captures of `now` are saved.
std::filesystem::path sessionDirectory(const Config&, std::chrono::system_clock::time_point now);
// The path itself if it is a directory, else its closest existing parent; empty when none exists.
std::filesystem::path nearestExistingDirectory(std::filesystem::path);
struct Progress {
    SequenceState state{SequenceState::Idle};
    std::size_t row{};
    std::uint64_t completed{}, total{};
    bool pauseRequested{};
    std::string detail;
    double exposureSeconds{}, exposureElapsed{};
    bool exposureActive{};
    std::uint64_t commandId{};
};
using Log = std::function<void(const std::string&, const std::string&)>;
class SequenceEngine {
public:
    SequenceEngine(ICamera&, IFileSystem&, IClock&, Log);
    void start(const Config&, std::uint64_t commandId = 0);
    void startSingle(const Config&, std::uint64_t commandId = 0);
    void tick();
    void pause();
    void resume();
    void stop();
    void reportError(const std::string& message) { fail(message); }
    const Progress& progress() const { return progress_; }
    const CapturedPhoto& lastCapture() const { return lastCapture_; }
    bool active() const;

private:
    enum class Phase { Configure, Delay, Capture, Download };
    void fail(const std::string&);
    ICamera& camera_;
    IFileSystem& files_;
    IClock& clock_;
    Log log_;
    FileOrganizer organizer_;
    Config config_;
    Progress progress_;
    Phase phase_{Phase::Configure};
    SteadyTime deadline_{}, retryAt_{};
    SteadyTime nextCaptureAt_{}, exposureStarted_{};
    std::chrono::system_clock::time_point exposureUtc_{};
    CapturedPhoto lastCapture_;
    std::uint64_t captureCommandId_{};
    std::uint64_t counter_{};
    int shotInRow_{}, retries_{};
    bool captureStarted_{};
};
struct LogEntry {
    std::string time, level, message;
};
struct LivePerformance {
    std::uint64_t polls{}, frames{}, emptyPolls{}, analyses{};
    double pumpMs{}, downloadMs{}, analysisMs{};
};
struct Snapshot {
    StreamExposure streamExposure;
    FrameRecordingStatus recording;
    StackStatus stack;
    LivePerformance livePerformance;
    std::uint64_t coreThreadId{}, coreTick{};
    bool backendAvailable{}, connected{}, liveView{};
    bool reconnecting{}, sleepInhibited{};
    std::string model, backendStatus;
    CameraModuleInfo cameraModule;
    std::vector<CameraProperty> properties;
    std::vector<DeviceControl> deviceControls;
    std::optional<CaptureSettings> capture;
    Progress progress;
    LiveFrame frame;
    CapturedPhoto lastCapture;
    LensFocusStatus lensFocus;
    bool manualFocusExposure{};
    StarField stars;
    StarFocusProgress autofocus;
    PointAfStatus pointAutofocus;
    std::deque<LogEntry> logs;
};
enum class Action {
    Connect,
    Disconnect,
    Refresh,
    SetProperty,
    SetDeviceControl,
    Start,
    CaptureSingle,
    Pause,
    Resume,
    Stop,
    LiveView,
    Focus,
    Zoom,
    SaveConfig,
    StartStarFocus,
    StopStarFocus,
    StartPointFocus,
    StopPointFocus,
    SetTurboLive,
    StartStack,
    StopStack,
    StackStretch,
    PauseStack,
    ResumeStack,
    ConfigureCapture,
    StartFrameRecording,
    StopFrameRecording
};
struct Command {
    Action action{};
    Property property{};
    std::uint32_t value{};
    Config config;
    std::uint64_t id{};
    double pointU{.5}, pointV{.5};
    int pointTimeoutSeconds{30};
    bool asinhStretch{};
    PreviewStretch previewStretch;
    int controlId{};
    std::int64_t controlValue{};
    bool controlAutomatic{};
    bool liveEdit{};
};
struct CommandResult {
    std::uint64_t id{};
    bool finished{};
    std::string error;
};
class Mailbox {
public:
    void setLogLanguage(std::string_view language) { englishLogs_.store(language == "en", std::memory_order_relaxed); }
    std::string_view logLanguage() const { return englishLogs_.load(std::memory_order_relaxed) ? "en" : "it"; }
    void send(Command);
    std::vector<Command> take();
    Snapshot snapshot() const;
    LiveFrame livePreview() const;
    void publish(const Snapshot&);
    std::uint64_t submit(Command);
    std::uint64_t submitLatestControl(Command);
    void complete(std::uint64_t, const std::string& error = {});
    std::optional<CommandResult> result(std::uint64_t) const;

private:
    std::atomic<bool> englishLogs_{};
    mutable std::mutex mutex_;
    std::vector<Command> commands_;
    Snapshot snapshot_;
    std::uint64_t nextId_{};
    std::map<std::uint64_t, CommandResult> results_;
};
}  // namespace astro
