#include <astro/control/api/ControlApi.hpp>
#ifdef ASTRO_WITH_ZWO
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#endif
#include <astro/configuration/persistence/ConfigManager.hpp>
#include <astro/cameras/models/registry/CameraModule.hpp>
#include <astro/localization/messages/Localization.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <cmath>
#include <thread>
namespace astro {
using J = ControlJson;
namespace {
const std::map<std::string, Action> actions{{"stack_pause", Action::PauseStack},
                                            {"stack_resume", Action::ResumeStack},
                                            {"stack_start", Action::StartStack},
                                            {"stack_stop", Action::StopStack},
                                            {"stack_stretch", Action::StackStretch},
                                            {"connect", Action::Connect},
                                            {"disconnect", Action::Disconnect},
                                            {"refresh", Action::Refresh},
                                            {"set_property", Action::SetProperty},
                                            {"set_device_control", Action::SetDeviceControl},
                                            {"configure_capture", Action::ConfigureCapture},
                                            {"frame_capture_start", Action::StartFrameRecording},
                                            {"frame_capture_stop", Action::StopFrameRecording},
                                            {"sequence_start", Action::Start},
                                            {"capture_single", Action::CaptureSingle},
                                            {"sequence_pause", Action::Pause},
                                            {"sequence_resume", Action::Resume},
                                            {"stop", Action::Stop},
                                            {"live_view", Action::LiveView},
                                            {"lens_move", Action::Focus},
                                            {"zoom", Action::Zoom},
                                            {"save_config", Action::SaveConfig},
                                            {"autofocus_start", Action::StartStarFocus},
                                            {"autofocus_stop", Action::StopStarFocus},
                                            {"point_focus_start", Action::StartPointFocus},
                                            {"point_focus_stop", Action::StopPointFocus}};
const char* panelIds[]{"Toolbar", "Connection", "Camera", "LiveView", "Sequence", "Output", "Log"};
std::string utf8(const std::filesystem::path& p) {
    auto u = p.u8string();
    return {u.begin(), u.end()};
}
void keys(const J& j, std::initializer_list<const char*> names) {
    if (!j.is_object()) throw std::invalid_argument("Expected a JSON object");
    for (auto it = j.begin(); it != j.end(); ++it)
        if (std::none_of(names.begin(), names.end(), [&](const char* n) { return it.key() == n; }))
            throw std::invalid_argument("Unknown field: " + it.key());
}
int integer(const J& j) {
    if (!j.is_number_integer()) throw std::invalid_argument("Expected integer");
    const auto n = j.get<std::int64_t>();
    if (n < INT_MIN || n > INT_MAX) throw std::invalid_argument("Integer out of range");
    return static_cast<int>(n);
}
Property property(const std::string& name) {
    for (auto p : {Property::Gain, Property::ExposureMicroseconds, Property::Iso, Property::Aperture, Property::Shutter,
                   Property::ExposureMode, Property::WhiteBalance, Property::ColorTemperature, Property::PictureStyle,
                   Property::ImageQuality})
        if (propertyName(p) == name) return p;
    throw std::invalid_argument("Unknown camera property");
}
J uiState(const ui::ControlState& s) {
    J panels = J::object();
    for (int i = 0; i < 6; ++i)
        panels[panelIds[i + 1]] = s.panels[i];
    return {{"view", s.viewZwo     ? "zwo"
                     : s.viewStack ? "stack"
                     : s.viewLive  ? "live"
                                   : "capture"},
            {"histogram", s.histogram},
            {"select_focus", s.selectFocus},
            {"auto_focus_point", s.autoFocusPoint},
            {"focus_step", s.focusStep},
            {"selected_row", s.selectedRow},
            {"log_level", s.logLevel},
            {"log_filter", s.logFilter},
            {"auto_scroll", s.autoScroll},
            {"panels", panels},
            {"focus_target",
             {{"enabled", s.target.enabled}, {"u", s.target.u}, {"v", s.target.v}, {"revision", s.target.revision},
              {"size", s.target.size}, {"area_percent", s.target.areaPercent}}},
            {"error", s.error},
            {"sections", s.sections},
            {"focus_scroll_y", s.focusScroll}};
}
J snapshot(const Snapshot& s) {
    J modules = J::array();
    for (const auto* m : camera_models::modules()) {
        const auto i = m->info();
        modules.push_back({{"id", i.id},
                           {"name", i.name},
                           {"zoom_ratios", i.zoomRatios},
                           {"focus_steps", i.focusSteps},
                           {"raw_format", i.rawFormat}});
    }
    modules.push_back({{"id", "zwo_asi"},
                       {"name", "ZWO ASI"},
                       {"zoom_ratios", {1}},
                       {"focus_steps", J::array()},
                       {"raw_format", "FITS RAW16"}});
    J props = J::array();
    for (const auto& p : s.properties) {
        J choices = J::array();
        for (const auto& c : p.choices)
            choices.push_back({{"value", c.value}, {"label", c.label}});
        props.push_back({{"id", propertyName(p.id)},
                         {"value", p.value},
                         {"label", p.currentLabel},
                         {"writable", p.writable},
                         {"choices", choices}});
    }
    J native = J::array();
    for (auto& c : s.deviceControls) {
        J nativeChoices = J::array();
        for (const auto& choice : c.choices)
            nativeChoices.push_back({{"value", choice.value}, {"label", choice.label}});
        native.push_back({{"id", c.id},
                          {"name", c.name},
                          {"description", c.description},
                          {"min", c.minimum},
                          {"max", c.maximum},
                          {"value", c.value},
                          {"automatic", c.automatic},
                          {"auto_supported", c.autoSupported},
                          {"writable", c.writable},
                          {"category", c.category},
                          {"unit", c.unit},
                          {"display_scale", c.displayScale},
                          {"choices", nativeChoices},
                          {"default", c.defaultValue},
                          {"logarithmic", c.logarithmic}});
    }
    J pixelFormats = J::array();
    if (s.capture)
        for (const auto& choice : s.capture->pixelFormats)
            pixelFormats.push_back({{"value", choice.value}, {"label", choice.label}});
    J stars = J::array();
    for (const auto& x : s.stars.stars)
        stars.push_back({{"x", x.x},
                         {"y", x.y},
                         {"hfd", x.hfd},
                         {"flux", x.flux},
                         {"snr", x.snr},
                         {"roundness", x.roundness},
                         {"peak", x.peak},
                         {"background", x.background}});
    const auto& f = s.autofocus;
    J curve = J::array();
    for (const auto& p : f.curve)
        curve.push_back({{"position", p.position}, {"hfd", p.hfd}, {"scatter", p.scatter}});
    J observations = J::array();
    for (const auto& o : f.observations)
        observations.push_back({{"position", o.position},
                                {"motor_step", o.motorStep},
                                {"commands", o.commands},
                                {"direction", o.direction},
                                {"frames", o.frames},
                                {"elapsed_ms", o.elapsedMs},
                                {"hfd", o.hfd},
                                {"noise", o.noise},
                                {"delta", o.delta},
                                {"threshold", o.threshold},
                                {"purpose", o.purpose}});
    const char* phases[]{"idle",      "homing",    "baseline", "searching", "reanchoring", "moving", "sampling",
                         "returning", "verifying", "complete", "failed",    "cancelled",   "warning"};
    const char* lenses[]{"unknown", "no_lens", "manual_focus", "ready", "unsupported"};
    const char* pointPhases[]{"idle", "running", "complete", "failed", "cancelled"};
    const auto& point = s.pointAutofocus;
    const auto& st = s.stack;
    const auto stretch = st.preview ? st.preview->display.stretch : PreviewStretch{};
    J files = J::array();
    for (const auto& p : s.lastCapture.files)
        files.push_back(utf8(p));
    return {
        {"stream_exposure",
         {{"active", s.streamExposure.active},
          {"seconds", s.streamExposure.seconds},
          {"elapsed_seconds", s.streamExposure.elapsed(std::chrono::steady_clock::now())},
          {"fraction", s.streamExposure.fraction(std::chrono::steady_clock::now())},
          {"estimated", true},
          {"native_frames", s.streamExposure.frame}}},
        {"frame_capture",
         {{"active", s.recording.active},
          {"finishing", s.recording.finishing},
          {"complete", s.recording.complete},
          {"received", s.recording.received},
          {"written", s.recording.written},
          {"sdk_dropped", s.recording.sdkDropped},
          {"queue_dropped", s.recording.queueDropped},
          {"elapsed_seconds", s.recording.elapsed},
          {"fps", s.recording.fps},
          {"frame_limit", s.recording.frameLimit},
          {"time_limit", s.recording.timeLimit},
          {"directory", s.recording.directory},
          {"file", s.recording.file},
          {"error", s.recording.error}}},
        {"live_stack",
         {{"phase", st.phase},
          {"active", st.active},
          {"stopping", st.stopping},
          {"paused", st.paused},
          {"pause_requested", st.pauseRequested},
          {"detail", st.detail},
          {"directory", st.directory},
          {"final_file", st.finalFile},
          {"result_summary", st.resultSummary},
          {"captured", st.captured},
          {"accepted", st.accepted},
          {"rejected", st.rejected},
          {"target", st.target},
          {"astrometry", st.astrometry},
          {"hfd", st.hfd},
          {"fwhm", st.fwhm},
          {"stack_hfd", st.stackHfd},
          {"stack_fwhm", st.stackFwhm},
          {"stars", st.stars},
          {"matches", st.matches},
          {"rms", st.rms},
          {"overlap", st.overlap},
          {"elapsed_seconds", st.elapsedSeconds},
          {"exposure_seconds", st.exposureSeconds},
          {"exposure_elapsed", st.exposureElapsed},
          {"delay_remaining", st.delayRemaining},
          {"integrated_seconds", st.integratedSeconds},
          {"revision", st.preview ? st.preview->revision : 0},
          {"auto_stretch", stretch.automatic},
          {"stretch_target", int(stretch.target)},
          {"stretch_strength", stretch.strength},
          {"stretch_mask", int(stretch.hydrogenAlpha) | (stretch.hydrogenBeta << 1) |
                           (stretch.oxygenIII << 2) | (stretch.sulphurII << 3)},
          {"asinh", st.preview ? st.preview->display.asinh : false},
          {"low", st.preview ? st.preview->display.low : 0.f},
          {"mid", st.preview ? st.preview->display.mid : .25f},
          {"high", st.preview ? st.preview->display.high : 1.f},
          {"histogram", st.preview ? J(st.preview->histogram) : J::array()}}},
        {"backend_available", s.backendAvailable},
        {"backend_status", s.backendStatus},
        {"connected", s.connected},
        {"model", s.model},
        {"live_view", s.liveView},
        {"reconnecting", s.reconnecting},
        {"sleep_inhibited", s.sleepInhibited},
        {"camera_modules", modules},
        {"camera_module",
         {{"id", s.cameraModule.id},
          {"name", s.cameraModule.name},
          {"zoom_ratios", s.cameraModule.zoomRatios},
          {"focus_steps", s.cameraModule.focusSteps},
          {"raw_format", s.cameraModule.rawFormat},
          {"point_autofocus", s.cameraModule.pointAutofocus}}},
        {"point_autofocus",
         {{"phase", pointPhases[static_cast<int>(point.phase)]},
          {"active", point.active()},
          {"u", point.u},
          {"v", point.v},
          {"detail", point.detail}}},
        {"properties", props},
        {"device_controls", native},
        {"capture_settings", s.capture ? J{{"width", s.capture->value.width},
                                           {"height", s.capture->value.height},
                                           {"x", s.capture->value.x},
                                           {"y", s.capture->value.y},
                                           {"bin", s.capture->value.bin},
                                           {"pixel_format", s.capture->value.pixelFormat},
                                           {"hardware_bin", s.capture->value.hardwareBin},
                                           {"high_speed", s.capture->value.highSpeed},
                                           {"debayer_preview", s.capture->value.debayerPreview},
                                           {"preview_fps", s.capture->value.previewFps},
                                           {"sensor_width", s.capture->sensorWidth},
                                           {"sensor_height", s.capture->sensorHeight},
                                           {"bins", s.capture->bins},
                                           {"output_formats", s.capture->outputFormats},
                                           {"pixel_formats", pixelFormats}}
                                       : J(nullptr)},
        {"lens",
         {{"state", lenses[static_cast<int>(s.lensFocus.state)]},
          {"detail", s.lensFocus.detail},
          {"manual_exposure", s.manualFocusExposure}}},
        {"sequence",
         {{"state", stateName(s.progress.state)},
          {"row", s.progress.row},
          {"completed", s.progress.completed},
          {"total", s.progress.total},
          {"pause_requested", s.progress.pauseRequested},
          {"exposure_active", s.progress.exposureActive},
          {"exposure_seconds", s.progress.exposureSeconds},
          {"exposure_elapsed", s.progress.exposureElapsed},
          {"detail", s.progress.detail}}},
        {"frame",
         {{"revision", s.frame.revision},
          {"jpeg_bytes", s.frame.jpeg.size()},
          {"zoom", s.frame.zoom},
          {"coordinate_width", s.frame.coordinateWidth},
          {"coordinate_height", s.frame.coordinateHeight},
          {"image_x", s.frame.imageX},
          {"image_y", s.frame.imageY},
          {"zoom_rect", {s.frame.zoomRect.x, s.frame.zoomRect.y, s.frame.zoomRect.width, s.frame.zoomRect.height}}}},
        {"live_performance",
         {{"polls", s.livePerformance.polls},
          {"frames", s.livePerformance.frames},
          {"empty_polls", s.livePerformance.emptyPolls},
          {"analyses", s.livePerformance.analyses},
          {"pump_ms", s.livePerformance.pumpMs},
          {"download_ms", s.livePerformance.downloadMs},
          {"analysis_ms", s.livePerformance.analysisMs}}},
        {"last_capture",
         {{"revision", s.lastCapture.revision}, {"type", frameName(s.lastCapture.type)}, {"files", files}}},
        {"stars",
         {{"width", s.stars.width},
          {"height", s.stars.height},
          {"saturated", s.stars.saturated},
          {"rejected", s.stars.rejected},
          {"broad_candidates", s.stars.acquisitionCandidates},
          {"background", s.stars.background},
          {"noise", s.stars.noise},
          {"clipped_fraction", s.stars.clippedFraction},
          {"samples", stars}}},
        {"autofocus",
         {{"required_frames", f.requiredFrames},
          {"settled_ms", f.settledMs},
          {"small_diagnostic", f.smallDiagnostic},
          {"stationary_noise", f.stationaryNoise},
          {"response_per_command", f.responsePerCommand},
          {"response_threshold", f.responseThreshold},
          {"backlash_near", f.backlashNear},
          {"backlash_far", f.backlashFar},
          {"backlash_repeatable", f.backlashRepeatable},
          {"backlash_return_verified", f.backlashReturnVerified},
          {"observations", observations},
          {"survey_used", f.surveyUsed},
          {"survey_return_verified", f.surveyReturnVerified},
          {"survey_moves", f.surveyMoves},
          {"survey_position", f.surveyPosition},
          {"survey_best_position", f.surveyBestPosition},
          {"survey_best_stars", f.surveyBestStars},
          {"survey_best_hfd", f.surveyBestHfd},
          {"homing_moves", f.homingMoves},
          {"homing_leg", f.homingLeg},
          {"homed", f.homed},
          {"near_limit_known", f.nearLimitKnown},
          {"far_limit_known", f.farLimitKnown},
          {"coarse_range", f.coarseRange},
          {"travel_change", f.travelChange},
          {"travel_threshold", f.travelThreshold},
          {"limit_source", "optical_estimate"},
          {"phase", phases[static_cast<int>(f.phase)]},
          {"active", f.active()},
          {"position", f.position},
          {"moves", f.moves},
          {"frames", f.frames},
          {"stars", f.stars},
          {"search_moves", f.searchMoves},
          {"pass", f.pass},
          {"stride", f.stride},
          {"motor_step", f.motorStep},
          {"missing_points", f.missingPoints},
          {"paired_stars", f.pairedStars},
          {"bracketed", f.bracketed},
          {"restored", f.restored},
          {"stage_best", f.stageBest},
          {"baseline", f.baseline},
          {"current", f.current},
          {"best", f.best},
          {"verified", f.verified},
          {"curve_r2", f.curveR2},
          {"fit_valid", f.fitValid},
          {"fit_minimum", f.fitMinimum},
          {"fit_uncertainty", f.fitUncertainty},
          {"fit_parameters", f.fitParameters},
          {"detail", f.detail},
          {"curve", curve}}}};
}
}  // namespace
ControlJson previewTelemetry(const Histogram& h, const FocusReading& f) {
    return {{"histogram", {{"bins", h.bins}, {"pixels", h.pixels}}},
            {"focus",
             {{"valid", f.valid},
              {"bracketed", f.bracketed},
              {"near_best", f.nearBest},
              {"score", f.score},
              {"best", f.best},
              {"samples", f.samples},
              {"roi", {f.x, f.y, f.width, f.height}},
              {"peaking_measured", f.peakingMeasured},
              {"peaking_fraction", f.peakingFraction},
              {"peaking_pixels", f.peakingPixels}}}};
}
ControlJson ControlApi::call(const J& request, const std::function<J(const J&)>& image) {
    keys(request, {"method", "params"});
    const auto method = request.at("method").get<std::string>();
    const auto p = request.value("params", J::object());
    const auto s = mailbox_.snapshot();
    if (method == "state") {
        auto camera = snapshot(s);
#ifdef ASTRO_WITH_ZWO
        camera["plate_solve"] = J::parse(ui::zwoNorthControl(R"({"action":"state"})"));
#endif
        return {
            {"ok", true},
            {"state", std::move(camera)},
            {"ui", uiState(ui_.controlState())},
            {"preview_performance", previewPerformance_},
            {"ui_frame", ImGui::GetFrameCount()},
            {"core_tick", s.coreTick},
            {"threads", {{"ui", std::hash<std::thread::id>{}(std::this_thread::get_id())}, {"core", s.coreThreadId}}}};
    }
#ifdef ASTRO_WITH_ZWO
    if (method == "true_north") {
        ui::bindNorthCamera(mailbox_, ui_.controlConfig());
        const auto action = p.value("action", std::string{});
        if (action == "demo" || action == "solve" || action == "capture_review") {
            auto view = ui_.controlState();
            view.viewZwo = true;
            view.panels[2] = true;
            ui_.controlState(view);
        }
        return J::parse(ui::zwoNorthControl(p.dump()));
    }
#endif
    if (method == "telescope") {
        auto result = J::parse(ui_.telescopeControl(p.dump()));
        result["ok"] = true;
        return result;
    }
    if (method == "config") return {{"ok", true}, {"config", J::parse(ConfigManager::toJson(ui_.controlConfig()))}};
    if (method == "config_patch") {
        if (s.stack.active || s.pointAutofocus.active() || s.autofocus.active() ||
            s.progress.state == SequenceState::Running || s.progress.state == SequenceState::Paused ||
            s.progress.state == SequenceState::Stopping)
            throw std::logic_error("Stop capture/autofocus before changing configuration via MCP");
        if (!p.is_object()) throw std::invalid_argument("Expected configuration patch object");
        auto j = J::parse(ConfigManager::toJson(ui_.controlConfig()));
        j.merge_patch(p);
        if (p.value("night_theme", false) && !p.contains("light_theme")) j["light_theme"] = false;
        if (p.value("light_theme", false) && !p.contains("night_theme")) j["night_theme"] = false;
        auto c = ConfigManager::fromJson(j.dump());
        if ((s.connected || s.reconnecting) && c.cameraModule != ui_.controlConfig().cameraModule)
            throw std::logic_error("Disconnect before selecting a camera module");
        if (c.starFocus.step != 1 || c.starFocus.searchStep != 3 || c.starFocus.maxPasses < 3)
            throw std::invalid_argument(
                "Autofocus requires large -> medium -> small (search_step=3, step=1, max_passes>=3)");
        ui_.controlConfig(c);
        return {{"ok", true},
                {"config", j},
                {"persisted", false},
                {"note",
                 "Use save_config to persist. Worker timing/retry/connection settings and initial window dimensions "
                 "take effect after app restart."}};
    }
    if (method == "ui_patch") {
        if ((p.contains("auto_focus_point") || p.contains("select_focus") || p.contains("focus_target") ||
             p.contains("focus_step")) &&
            (s.stack.active || s.pointAutofocus.active() || s.autofocus.active() ||
             s.progress.state == SequenceState::Running || s.progress.state == SequenceState::Paused ||
             s.progress.state == SequenceState::Stopping))
            throw std::logic_error("Stop capture/autofocus before changing focus controls");
        if (p.value("auto_focus_point", false) && p.value("select_focus", false))
            throw std::invalid_argument("Select either focus measurement or automatic point focus");
        keys(p, {"view", "histogram", "select_focus", "auto_focus_point", "focus_step", "selected_row", "log_level",
                 "log_filter", "auto_scroll", "panels", "focus_target", "reset_focus", "sections", "focus_scroll_y"});
        auto u = ui_.controlState();
        if (p.contains("auto_focus_point")) {
            u.autoFocusPoint = p.at("auto_focus_point").get<bool>();
            if (u.autoFocusPoint) u.selectFocus = false;
        }
        if (p.contains("sections")) {
            const auto entries = p.at("sections").get<std::map<std::string, bool>>();
            for (const auto& [id, open] : entries)
                u.sections[id] = open;
        }
        if (p.contains("focus_scroll_y")) u.focusScroll = p.at("focus_scroll_y").get<float>();
        if (p.contains("view")) {
            auto v = p.at("view").get<std::string>();
            if (v != "live" && v != "capture" && v != "stack" && v != "zwo")
                throw std::invalid_argument("view must be live, capture, stack or zwo");
            u.viewLive = v == "live";
            u.viewStack = v == "stack";
            u.viewZwo = v == "zwo";
        }
        if (p.contains("histogram")) u.histogram = p.at("histogram").get<bool>();
        if (p.contains("select_focus")) {
            u.selectFocus = p.at("select_focus").get<bool>();
            if (u.selectFocus) u.autoFocusPoint = false;
            u.target.enabled = false;
            ++u.target.revision;
        }
        if (p.contains("focus_step")) u.focusStep = integer(p.at("focus_step"));
        if (p.contains("selected_row")) u.selectedRow = integer(p.at("selected_row"));
        if (p.contains("log_level")) u.logLevel = integer(p.at("log_level"));
        if (p.contains("log_filter")) u.logFilter = p.at("log_filter").get<std::string>();
        if (p.contains("auto_scroll")) u.autoScroll = p.at("auto_scroll").get<bool>();
        if (p.contains("panels")) {
            const auto& panels = p.at("panels");
            keys(panels, {"Connection", "Camera", "LiveView", "Sequence", "Output", "Log"});
            for (int i = 0; i < 6; ++i)
                if (panels.contains(panelIds[i + 1])) u.panels[i] = panels.at(panelIds[i + 1]).get<bool>();
        }
        if (p.contains("focus_target")) {
            const auto& t = p.at("focus_target");
            keys(t, {"enabled", "u", "v", "size", "area_percent"});
            if (t.contains("size")) {
                const int size = integer(t.at("size"));
                if (size < FocusTarget::minSize || size > FocusTarget::maxSize)
                    throw std::invalid_argument("Focus area size must be 8–512 pixels");
                u.target.size = size;
                u.target.areaPercent = 0;
            }
            if (t.contains("area_percent")) {
                const auto percent = t.at("area_percent").get<float>();
                if (!std::isfinite(percent) || percent < 0 || percent > 100)
                    throw std::invalid_argument("Focus area percentage must be between 0 and 100");
                u.target.areaPercent = percent;
            }
            u.target.enabled = t.value("enabled", true);
            u.target.u = t.value("u", u.target.u);
            u.target.v = t.value("v", u.target.v);
            u.selectFocus = u.target.enabled;
            if (u.selectFocus) u.autoFocusPoint = false;
            ++u.target.revision;
        }
        if (p.value("reset_focus", false)) ++u.target.revision;
        ui_.controlState(u);
        return {{"ok", true}, {"ui", uiState(u)}};
    }
    if (method == "logs") {
        keys(p, {"limit", "level", "contains"});
        const int limit = p.contains("limit") ? integer(p.at("limit")) : 100;
        if (limit < 1 || limit > 1000) throw std::invalid_argument("limit must be 1..1000");
        J logs = J::array();
        const auto level = p.value("level", std::string{}), text = p.value("contains", std::string{}),
                   language = ui_.controlConfig().language;
        for (auto it = s.logs.rbegin(); it != s.logs.rend() && logs.size() < static_cast<std::size_t>(limit); ++it) {
            const auto message = localizeMessage(it->message, language);
            if ((level.empty() || it->level == level) && (text.empty() || message.find(text) != std::string::npos))
                logs.push_back({{"time", it->time},
                                {"level", it->level},
                                {"level_label", localizeLogLevel(it->level, language)},
                                {"message", message}});
        }
        std::reverse(logs.begin(), logs.end());
        return {{"ok", true}, {"language", language}, {"logs", logs}};
    }
    if (method == "command_status") {
        keys(p, {"id"});
        auto result = mailbox_.result(p.at("id").get<std::uint64_t>());
        if (!result) throw std::invalid_argument("Command not found (history limited to 512 commands in this process)");
        return {{"ok", true},
                {"id", result->id},
                {"status", !result->finished       ? "queued"
                           : result->error.empty() ? "completed"
                                                   : "failed"},
                {"error", result->error},
                {"note",
                 "completed acknowledges the command; inspect sequence/autofocus state for long-running operation "
                 "outcome"}};
    }
    if (method == "command") {
        keys(p, {"action", "value", "property", "u", "v", "timeout_seconds", "asinh", "control_id", "control_value",
                 "automatic"});
        auto name = p.at("action").get<std::string>();
        auto it = actions.find(name);
        if (it == actions.end()) throw std::invalid_argument("Unknown action");
        Command c;
        c.action = it->second;
        c.config = ui_.controlConfig();
        if (c.action == Action::StackStretch) {
            c.pointU = p.at("u").get<double>();
            c.pointV = p.at("v").get<double>();
            const auto high = p.at("value").get<float>();
            c.asinhStretch = p.value("asinh", s.stack.preview ? s.stack.preview->display.asinh : false);
            auto& stretch = c.previewStretch;
            stretch.automatic = p.value("auto_stretch", false);
            stretch.target = PreviewStretch::Target(p.contains("stretch_target") ? integer(p.at("stretch_target")) : 0);
            stretch.strength = p.value("stretch_strength", 1.f);
            const int mask = p.contains("stretch_mask") ? integer(p.at("stretch_mask")) : 0;
            if (mask < 0 || mask > 15) throw std::invalid_argument("Invalid RGB emphasis mask");
            stretch.hydrogenAlpha = mask & 1;
            stretch.hydrogenBeta = mask & 2;
            stretch.oxygenIII = mask & 4;
            stretch.sulphurII = mask & 8;
            validateStackDisplay({float(c.pointU), float(c.pointV), high, c.asinhStretch, stretch});
            c.value = std::uint32_t(high * 1000000);
        }
        if (c.action == Action::StartPointFocus) {
            c.pointU = p.at("u").get<double>();
            c.pointV = p.at("v").get<double>();
            c.pointTimeoutSeconds = p.contains("timeout_seconds") ? integer(p.at("timeout_seconds")) : 30;
            if (!std::isfinite(c.pointU) || !std::isfinite(c.pointV) || c.pointU < 0 || c.pointU > 1 || c.pointV < 0 ||
                c.pointV > 1 || c.pointTimeoutSeconds < 3 || c.pointTimeoutSeconds > 60)
                throw std::invalid_argument("Invalid point autofocus coordinates or timeout");
        }
        if (c.action == Action::SetDeviceControl) {
            c.controlId = integer(p.at("control_id"));
            if (!p.at("control_value").is_number_integer())
                throw std::invalid_argument("Native control requires an integer");
            c.controlValue = p.at("control_value").get<std::int64_t>();
            c.controlAutomatic = p.value("automatic", false);
        }
        if (c.action == Action::SetProperty) {
            c.property = property(p.at("property").get<std::string>());
            const auto& value = p.at("value");
            if (!value.is_number_integer() || value.get<std::int64_t>() < 0 || value.get<std::uint64_t>() > UINT32_MAX)
                throw std::invalid_argument("Invalid property code");
            c.value = value.get<std::uint32_t>();
        }
        if (c.action == Action::LiveView) c.value = p.at("value").get<bool>() ? 1 : 0;
        if (c.action == Action::Zoom) {
            const auto ratio = integer(p.at("value"));
            const auto& choices = s.cameraModule.zoomRatios;
            if (std::find(choices.begin(), choices.end(), ratio) == choices.end())
                throw std::invalid_argument("Zoom is not supported by the connected camera module");
            c.value = ratio;
        }
        if (c.action == Action::Focus) {
            const int step = integer(p.at("value"));
            if (step == 0 || step < -3 || step > 3) throw std::invalid_argument("Lens move must be -3,-2,-1,1,2,3");
            c.value = step + 3;
        }
        if (c.action == Action::Start || c.action == Action::CaptureSingle) {
            validate(c.config);
            for (const auto& prop : s.properties)
                if (prop.id == Property::Iso || prop.id == Property::Aperture || prop.id == Property::Shutter) {
                    if (c.action == Action::CaptureSingle)
                        c.config.singleCapture.settings[prop.id] = prop.value;
                    else
                        for (auto& row : c.config.sequence)
                            if (!row.settings.contains(prop.id)) row.settings[prop.id] = prop.value;
                }
        }
        auto id = mailbox_.submit(std::move(c));
        auto u = ui_.controlState();
        if (name == "live_view" || name == "autofocus_start" || name == "frame_capture_start") u.viewLive = true;
        if (name == "capture_single") u.viewLive = false;
        if (name == "stack_start")
            u.viewStack = true;
        else if (name == "live_view" || name == "autofocus_start" || name == "capture_single" ||
                 name == "frame_capture_start")
            u.viewStack = false;
        ui_.controlState(u);
        if (name == "point_focus_start") {
            u.autoFocusPoint = true;
            u.selectFocus = false;
            u.viewLive = true;
            ui_.controlState(u);
        }
        return {{"ok", true}, {"id", id}, {"status", "queued"}};
    }
    if (method == "layout") {
        keys(p, {"reset", "automatic", "panel", "dock_with", "split", "ratio", "x", "y", "width", "height", "collapsed",
                 "scroll_y"});
        if (p.value("reset", false)) ui_.resetLayout();
        if (p.contains("automatic")) ui_.automaticLayout(p.at("automatic").get<bool>());
        if (p.contains("panel")) {
            const auto id = p.at("panel").get<std::string>();
            if (std::none_of(std::begin(panelIds), std::end(panelIds), [&](const char* n) { return id == n; }))
                throw std::invalid_argument("Unknown panel");
            auto* w = ImGui::FindWindowByName(("###" + id).c_str());
            if (!w) throw std::invalid_argument("Panel has not been rendered");
            float x = p.value("x", w->Pos.x), y = p.value("y", w->Pos.y), width = p.value("width", w->Size.x),
                  height = p.value("height", w->Size.y), scroll = p.value("scroll_y", w->Scroll.y);
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
                !std::isfinite(scroll) || std::abs(x) > 100000 || std::abs(y) > 100000 || width < 32 || height < 32 ||
                width > 16384 || height > 16384 || scroll < 0)
                throw std::invalid_argument("Invalid panel geometry");
            if (p.contains("x") || p.contains("y") || p.contains("width") || p.contains("height") ||
                p.contains("collapsed"))
                throw std::invalid_argument(
                    "Workspace panels use docking: use dock_with/split/ratio instead of desktop geometry");
            if (p.contains("dock_with")) {
                const auto targetId = p.at("dock_with").get<std::string>();
                if (id == "Toolbar" || targetId == "Toolbar" || targetId == id ||
                    std::none_of(std::begin(panelIds), std::end(panelIds),
                                 [&](const char* n) { return targetId == n; }))
                    throw std::invalid_argument("Invalid dock target");
                auto* target = ImGui::FindWindowByName(("###" + targetId).c_str());
                if (!target || !target->DockId) throw std::invalid_argument("Dock target not available");
                const auto split = p.value("split", std::string("tab"));
                const float ratio = p.value("ratio", .3f);
                if (!std::isfinite(ratio) || ratio < .15f || ratio > .85f)
                    throw std::invalid_argument("Dock ratio must be 0.15..0.85");
                ImGuiDir dir = ImGuiDir_None;
                if (split == "left")
                    dir = ImGuiDir_Left;
                else if (split == "right")
                    dir = ImGuiDir_Right;
                else if (split == "up")
                    dir = ImGuiDir_Up;
                else if (split == "down")
                    dir = ImGuiDir_Down;
                else if (split != "tab")
                    throw std::invalid_argument("Invalid docking split");
                ui_.automaticLayout(false);
                auto dock = target->DockId;
                if (dir != ImGuiDir_None) dock = ImGui::DockBuilderSplitNode(dock, dir, ratio, nullptr, nullptr);
                ImGui::DockBuilderDockWindow(w->Name, dock);
                ImGui::DockBuilderFinish(dock);
            }
            if (p.contains("scroll_y")) ImGui::SetScrollY(w, scroll);
        }
        J panels = J::array();
        for (const auto* id : panelIds)
            if (auto* w = ImGui::FindWindowByName((std::string("###") + id).c_str()))
                panels.push_back({{"id", id},
                                  {"visible", w->Active && !w->Hidden},
                                  {"x", w->Pos.x},
                                  {"y", w->Pos.y},
                                  {"width", w->Size.x},
                                  {"height", w->Size.y},
                                  {"collapsed", w->Collapsed},
                                  {"scroll_y", w->Scroll.y},
                                  {"dpi", w->Viewport ? w->Viewport->DpiScale : 1.f}});
        J monitors = J::array();
        for (const auto& m : ImGui::GetPlatformIO().Monitors)
            monitors.push_back({{"x", m.WorkPos.x},
                                {"y", m.WorkPos.y},
                                {"width", m.WorkSize.x},
                                {"height", m.WorkSize.y},
                                {"dpi", m.DpiScale}});
        return {{"ok", true},
                {"panels", panels},
                {"monitors", monitors},
                {"automatic", ui_.automaticLayout()},
                {"container", true},
                {"note",
                 "One native window. Dock panels as tabs or split beside a target; custom layouts are saved "
                 "automatically."}};
    }
    if (method == "window") {
        keys(p, {"action"});
        const auto a = p.at("action").get<std::string>();
        if (a == "close") {
            if (s.stack.active || s.pointAutofocus.active() || s.autofocus.active() ||
                s.progress.state == SequenceState::Running || s.progress.state == SequenceState::Paused ||
                s.progress.state == SequenceState::Stopping)
                throw std::logic_error("Stop active acquisition before closing");
            ui_.controlExit();
        } else if (a == "minimize")
            ui_.controlWindow(1);
        else if (a == "restore")
            ui_.controlWindow(2);
        else
            throw std::invalid_argument("Unknown window action");
        return {{"ok", true}};
    }
    if (method == "image" || method == "analysis") return image(request);
    throw std::invalid_argument("Unknown control method: " + method);
}
}  // namespace astro
