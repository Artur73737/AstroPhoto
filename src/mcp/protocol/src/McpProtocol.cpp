#include <astro/mcp/protocol/McpProtocol.hpp>
#include <astro/ui/version/BuildVersion.hpp>
#include <astro/configuration/persistence/ConfigManager.hpp>
#include <astro/cameras/models/registry/CameraModule.hpp>
#include <cmath>
#include <thread>
namespace astro::mcp {
namespace {
Json object(Json properties = Json::object(), Json required = Json::array()) {
    return {{"type", "object"},
            {"properties", std::move(properties)},
            {"required", std::move(required)},
            {"additionalProperties", false}};
}
Json type(const char* name) {
    return {{"type", name}};
}
Json enumeration(std::initializer_list<const char*> values) {
    return {{"type", "string"}, {"enum", values}};
}
Json range(const char* name, double minimum, double maximum) {
    return {{"type", name}, {"minimum", minimum}, {"maximum", maximum}};
}
Json infer(const Json& value) {
    if (value.is_object()) {
        Json properties = Json::object();
        for (auto it = value.begin(); it != value.end(); ++it)
            properties[it.key()] = infer(it.value());
        return object(properties);
    }
    if (value.is_array()) return {{"type", "array"}};
    return type(value.is_boolean()          ? "boolean"
                : value.is_number_integer() ? "integer"
                : value.is_number()         ? "number"
                                            : "string");
}
Json settingsSchema() {
    auto c = ConfigManager::toJson(Config{});
    auto schema = infer(Json::parse(c));
    auto& p = schema["properties"];
    p.erase("schema_version");
    p["live_view_max_edge"] = range("integer", 0, 4096);
    p["language"] = enumeration({"it", "en"});
    p["save_destination"] = enumeration({"pc_only", "pc_and_camera"});
    p["crosshair_shape"] = enumeration({"cross", "gap_cross", "circle", "target", "thirds"});
    p["ui_scale"] = range("number", .75, 2);
    p["peaking_threshold"] = range("number", 10, 100);
    Json moduleIds = Json::array({"auto"});
    for (const auto* m : camera_models::modules())
        moduleIds.push_back(m->info().id);
    moduleIds.push_back("zwo_asi");
    p["camera_module"] = {
        {"type", "string"},
        {"enum", moduleIds},
        {"description",
         "Select while disconnected; applied on the next connection. auto matches the exact detected model."}};
    p["property_labels"] = {{"type", "object"},
                            {"additionalProperties",
                             {{"type", Json::array({"object", "null"})},
                              {"additionalProperties", {{"type", Json::array({"string", "null"})}}}}}};
    auto nativeSetting = range("integer", 0, UINT32_MAX);
    nativeSetting["type"] = Json::array({"integer", "null"});
    auto& single = p["single_capture"];
    single["properties"]["type"] = enumeration({"Light", "Dark", "Flat", "Bias"});
    single["properties"]["settings"] = {{"type", "object"}, {"additionalProperties", nativeSetting}};
    auto row = single;
    row["required"] = {"type", "count", "exposure_seconds", "delay_seconds", "interval_seconds", "bulb", "settings"};
    p["sequence"] = {{"type", "array"}, {"items", row}};
    auto& stack = p["live_stack"]["properties"];
    stack["frame_type"] = enumeration({"Light", "Dark", "Flat", "Bias", "Dark-flat"});
    stack["solver_fov"] = range("number", 0, 180);
    stack["solver_timeout_seconds"] = range("integer", 5, 300);
    stack["drizzle_scale"] = {{"type", "number"}, {"enum", {1, 1.5, 2, 3}}};
    stack["drizzle_pixfrac"] = range("number", .1, 1);
    stack["checkpoint_frames"] = range("integer", 0, 1000);
    stack["banding_strength"] = range("number", 0, 1);
    stack["banding_radius"] = range("integer", 2, 256);
    stack["banding_max_offset"] = range("number", .0001, .1);
    stack["frames"] = range("integer", 0, 100000);
    stack["delay_seconds"] = range("number", 2, 3600);
    stack["detection_snr"] = range("number", 3, 30);
    stack["minimum_stars"] = range("integer", 8, 100);
    stack["maximum_rms"] = range("number", .1, 2);
    stack["sigma"] = range("number", 3, 10);
    stack["memory_limit_mb"] = range("integer", 512, 16384);
    auto& af = p["star_autofocus"]["properties"];
    for (auto [key, lo, hi] :
         std::initializer_list<std::tuple<const char*, int, int>>{{"small_frames_per_point", 7, 21},
                                                                  {"small_settle_timeout_ms", 1000, 15000},
                                                                  {"backlash_probe_limit", 2, 32},
                                                                  {"acquisition_near_moves", 2, 64},
                                                                  {"acquisition_far_moves", 2, 128}})
        af[key] = range("integer", lo, hi);
    af["small_response_sigma"] = range("number", 2, 6);
    af["small_stability_fraction"] = range("number", .001, .05);
    af["step"] = {{"type", "integer"}, {"enum", {1}}};
    af["search_step"] = {{"type", "integer"}, {"enum", {3}}};
    for (auto [key, lo, hi] : std::initializer_list<std::tuple<const char*, int, int>>{{"homing_max_moves", 20, 500},
                                                                                       {"homing_stable_points", 3, 8},
                                                                                       {"homing_probe_moves", 1, 5},
                                                                                       {"search_span", 2, 40},
                                                                                       {"max_passes", 3, 8},
                                                                                       {"max_stride", 1, 16},
                                                                                       {"positions", 7, 21},
                                                                                       {"frames_per_point", 3, 15},
                                                                                       {"min_stars", 3, 20},
                                                                                       {"settle_ms", 200, 5000},
                                                                                       {"backlash", 1, 10},
                                                                                       {"max_moves", 20, 1000},
                                                                                       {"timeout_seconds", 30, 600}})
        af[key] = range("integer", lo, hi);
    for (auto [key, lo, hi] :
         std::initializer_list<std::tuple<const char*, double, double>>{{"homing_noise_factor", 2, 10},
                                                                        {"homing_min_change", .0001, .05},
                                                                        {"homing_min_contrast", .1, 10},
                                                                        {"detection_snr", 4, 20},
                                                                        {"match_radius", 2, 30},
                                                                        {"max_scatter", .02, .25},
                                                                        {"verification_tolerance", .02, .2},
                                                                        {"fit_min_r_squared", .5, .9999},
                                                                        {"fit_max_uncertainty", .1, 3}})
        af[key] = range("number", lo, hi);
    return schema;
}
Json uiSchema() {
    return object(
        {{"view", enumeration({"live", "capture", "stack", "zwo"})},
         {"histogram", type("boolean")},
         {"select_focus", type("boolean")},
         {"auto_focus_point", type("boolean")},
         {"reset_focus", type("boolean")},
         {"focus_step", range("integer", 1, 3)},
         {"selected_row", range("integer", -1, INT_MAX)},
         {"log_level", range("integer", 0, 3)},
         {"log_filter", type("string")},
         {"auto_scroll", type("boolean")},
         {"panels", object({{"Connection", type("boolean")},
                            {"Camera", type("boolean")},
                            {"LiveView", type("boolean")},
                            {"Sequence", type("boolean")},
                            {"Output", type("boolean")},
                            {"Log", type("boolean")}})},
         {"sections", {{"type", "object"}, {"additionalProperties", type("boolean")}}},
         {"focus_scroll_y", range("number", 0, 100000)},
         {"focus_target",
          object({{"enabled", type("boolean")}, {"u", range("number", 0, 1)}, {"v", range("number", 0, 1)},
                  {"size", range("integer", 8, 512)}, {"area_percent", range("number", 0, 100)}})}});
}
Json catalog() {
    Json tools = Json::array();
    auto add = [&](const char* name, const char* description, Json schema, bool read = true) {
        tools.push_back(
            {{"name", name},
             {"description", description},
             {"inputSchema", std::move(schema)},
             {"annotations", {{"readOnlyHint", read}, {"destructiveHint", false}, {"openWorldHint", false}}}});
    };
    const auto empty = object();
    const auto panels = enumeration({"Toolbar", "Connection", "Camera", "LiveView", "Sequence", "Output", "Log"});
    add("app_status", "Check the real application, without launching or connecting a camera.", empty);
    add("app_launch",
        "Report this already-running UI host. MCP is internal: never starts a second application/camera session.",
        empty, false);
    add("plate_capture_solve", "Capture one camera image and start plate solving.",
        object({{"fov", range("number", 0, 180)}, {"review_on_pc", type("boolean")}}));
    add("true_north_state", "Read True North demo/solve status and numeric results; no camera actions.", empty);
    add("telescope_control", "Read and operate the USB LX200 mount connected to AstroPhoto.",
        object({{"action", enumeration({"state","ports","catalog","connect","disconnect","jog","hold","release","goto","finder","sync","tracking","setup","auto_center","level","finder_settings","stop"})},
                {"minutes",range("integer",1,1440)},{"degrees",range("number",.001,5)},{"profile",type("integer")},{"enabled",type("boolean")},{"token",type("string")},{"begin",type("boolean")},
                {"port",type("string")}, {"baud",range("integer",1200,2000000)},
                {"direction",enumeration({"n","s","e","w","ne","nw","se","sw"})}, {"preset",range("integer",-1,9)},
                {"ra",range("number",0,360)}, {"dec",range("number",-90,90)},
                {"center",type("boolean")}, {"fov",range("number",0,89)}, {"name",type("string")},
                {"query",type("string")}, {"offset",range("integer",0,200000)},
                {"filter",enumeration({"all","deep","stars"})}},{"action"}),false);
    add("true_north_demo",
        "Load and solve a user-provided planetarium image. The legacy degrees argument is an image index, not FOV. "
        "Section 3.6 is not "
        "physically asserted.",
        object({{"degrees", range("integer", 1, 3)}, {"run", type("boolean")}}, {"degrees"}), false);
    add("true_north_solve",
        "Solve the currently configured True North file. Requires verified metadata and physical contract outside demo "
        "mode.",
        object({{"options", object({{"file", type("string")},
                                    {"solver", type("string")},
                                    {"catalog", type("string")},
                                    {"epoch_utc", type("string")},
                                    {"fov", range("number", 0, 180)},
                                    {"plate_only", type("boolean")},
                                    {"latitude", range("number", -89.9, 89.9)},
                                    {"longitude", range("number", -180, 180)},
                                    {"height_m", type("number")},
                                    {"roll_deg", type("number")},
                                    {"physical_contract", type("boolean")},
                                    {"rigid", type("boolean")},
                                    {"original_geometry", type("boolean")},
                                    {"metadata_verified", type("boolean")}})}}),
        false);
    add("get_state",
        "Full camera state, properties and choices, sequence progress, star samples, all AF phases/curves/three stages "
        "and UI state.",
        empty);
    add("get_settings",
        "Read every current configuration value, including single capture, sequence rows, all AF and presentation "
        "options.",
        empty);
    add("get_control_schema", "Discover all settings/UI schemas and restart semantics.", empty);
    add("update_settings",
        "Atomically validate and merge the real UI configuration. Sequence arrays replace all rows. Save separately. "
        "Stop acquisition before editing.",
        object({{"patch", settingsSchema()}}, {"patch"}), false);
    add("save_settings", "Persist current UI configuration to user.json. Check command_status for disk write errors.",
        empty, false);
    add("update_ui",
        "Control preview, point focus coordinates/reset, peaking histogram visibility, lens step, panels, expandable "
        "sections and log filters.",
        object({{"patch", uiSchema()}}, {"patch"}), false);
    add("camera_connection",
        "Connect, disconnect, or refresh the physical Canon. Command returns an ID, not a completion claim.",
        object({{"action", enumeration({"connect", "disconnect", "refresh"})}}, {"action"}), false);
    add("camera_properties",
        "Read camera-reported supported values and readable labels, writable flags and lens AF status.", empty);
    add("camera_configure_capture",
        "Apply current zwo_capture settings on the camera worker. Inspect command_status and "
        "get_state.capture_settings; acquisition locks apply.",
        empty, false);
    add("frame_capture_control",
        "Start or stop ZWO continuous native-frame acquisition. Set zwo_recording first; read get_state.frame_capture "
        "for actual disk completion.",
        object({{"action", enumeration({"start", "stop"})}}, {"action"}), false);
    add("camera_set_native_control",
        "Set an SDK-native camera control using the ID/range from get_state.device_controls. Inspect command_status "
        "and authoritative readback.",
        object({{"id", {{"type", "integer"}}}, {"value", {{"type", "integer"}}}, {"automatic", {{"type", "boolean"}}}},
               {"id", "value"}));
    add("camera_set_property",
        "Set one camera property by an exact reported label OR native integer value. Get choices first.",
        object({{"property", enumeration({"ISO", "Av", "Tv", "AE", "WB", "Kelvin", "PictureStyle", "ImageQuality"})},
                {"value", range("integer", 0, UINT32_MAX)},
                {"label", type("string")}},
               {"property"}),
        false);
    add("live_view", "Enable/disable actual camera Live View. Stopping cancels AF. Also selects the live preview.",
        object({{"enabled", type("boolean")}}, {"enabled"}), false);
    add("lens_move",
        "ONE physical lens move: negative near, positive infinity; 1 small, 2 medium, 3 large. Requires AF-ready "
        "lens/Live View. Not degrees.",
        object({{"step", {{"type", "integer"}, {"enum", {-3, -2, -1, 1, 2, 3}}}}}, {"step"}), false);
    Json zooms = Json::array();
    for (const auto* module : camera_models::modules())
        for (int ratio : module->info().zoomRatios)
            if (std::find(zooms.begin(), zooms.end(), ratio) == zooms.end()) zooms.push_back(ratio);
    add("live_zoom",
        "Set live preview magnification supported by the connected camera module; read camera_module.zoom_ratios "
        "first.",
        object({{"ratio", {{"type", "integer"}, {"enum", zooms}}}}, {"ratio"}), false);
    add("capture_single",
        "Take one real photo using single_capture and current camera ISO/Av/Tv, matching the UI. Follow state until "
        "download completes.",
        empty, false);
    add("stack_control",
        "Start RAW live stacking or stop gracefully after the current exposure. Configure live_stack using "
        "update_settings; zero frames means until stopped.",
        object({{"action", enumeration({"start", "stop", "pause", "resume"})}}, {"action"}), false);
    add("stack_stretch", "Display-only black level, midtone transfer and white level; never changes linear FITS data.",
        object({{"asinh", type("boolean")},
                {"auto_stretch", type("boolean")},
                {"stretch_target", range("integer", 0, 5)},
                {"stretch_mask", range("integer", 0, 15)},
                {"stretch_strength", range("number", .25, 4)},
                {"low", range("number", 0, .9999)},
                {"mid", range("number", .002, .998)},
                {"high", range("number", .0001, 1)}},
               {"low", "mid", "high"}),
        false);
    add("sequence_control",
        "Start/pause/resume/stop the configured real sequence. Stop also cancels AF; pause waits for a safe boundary.",
        object({{"action", enumeration({"start", "pause", "resume", "stop"})}}, {"action"}), false);
    add("autofocus_control",
        "Start/cancel stellar autofocus with current parameters. Requires live view, AF lens, M, fixed ISO, non-Bulb "
        "Tv. Large -> medium -> small.",
        object({{"action", enumeration({"start", "stop"})}}, {"action"}), false);
    add("point_focus_control",
        "Start/cancel camera Live AF at a normalized image point (u,v). Requires fresh 1x Live View and an AF lens. "
        "Inspect state.point_autofocus; command acceptance is not focus success.",
        object({{"action", enumeration({"start", "stop"})},
                {"u", range("number", 0, 1)},
                {"v", range("number", 0, 1)},
                {"timeout_seconds", range("integer", 3, 60)}},
               {"action"}),
        false);
    add("command_status",
        "Read queued/completed/failed command acknowledgement. completed does not mean exposure/AF finished: inspect "
        "get_state.",
        object({{"id", range("integer", 1, 9007199254740991.)}}, {"id"}));
    add("get_logs", "Real application log tail (chronological). Filter by level/text.",
        object({{"limit", range("integer", 1, 1000)},
                {"level", enumeration({"", "Info", "Warning", "Error"})},
                {"contains", type("string")}}));
    add("get_analysis",
        "Get unmodified RGB/Y histogram bins and measured point-focus/peaking score, validity and bracket flags.",
        object({{"source", enumeration({"live", "capture", "stack", "zwo"})}}));
    add("get_image",
        "Real MCP image: rendered UI panel including all overlays, processed live texture, original camera JPEG or "
        "last captured preview. No desktop screenshot.",
        object({{"source", enumeration({"panel", "live", "raw_live", "capture", "stack"})}, {"panel", panels}}));
    add("get_layout", "Read all panel positions, sizes, visibility, collapse/scroll and monitor work areas/DPI.",
        empty);
    add("set_layout",
        "Arrange panels inside the workspace. dock_with groups tabs; optional split and ratio create a division beside "
        "the target. Custom layouts persist.",
        object({{"panel", panels},
                {"dock_with", panels},
                {"split", enumeration({"tab", "left", "right", "up", "down"})},
                {"ratio", range("number", .15, .85)},
                {"automatic", type("boolean")},
                {"scroll_y", range("number", 0, 100000)},
                {"reset", type("boolean")}}),
        false);
    add("app_window",
        "Minimize/restore/close the UI group. Close refuses active acquisition. Save settings first if desired.",
        object({{"action", enumeration({"minimize", "restore", "close"})}}, {"action"}), false);
    return tools;
}
void validateSchema(const Json& value, const Json& schema, const std::string& path = "arguments") {
    const auto declared = schema.value("type", Json(""));
    if (declared.is_array() && value.is_null() && std::find(declared.begin(), declared.end(), "null") != declared.end())
        return;
    const auto t = declared.is_array() ? declared.at(0).get<std::string>() : declared.get<std::string>();
    const bool valid = t == "object"    ? value.is_object()
                       : t == "array"   ? value.is_array()
                       : t == "string"  ? value.is_string()
                       : t == "boolean" ? value.is_boolean()
                       : t == "integer" ? value.is_number_integer()
                       : t == "number"  ? value.is_number()
                                        : true;
    if (!valid) throw std::invalid_argument(path + ": expected " + t);
    if (schema.contains("enum") &&
        std::find(schema["enum"].begin(), schema["enum"].end(), value) == schema["enum"].end())
        throw std::invalid_argument(path + ": unsupported value");
    if (value.is_number()) {
        double n = value.get<double>();
        if (!std::isfinite(n) || (schema.contains("minimum") && n < schema["minimum"].get<double>()) ||
            (schema.contains("maximum") && n > schema["maximum"].get<double>()))
            throw std::invalid_argument(path + ": out of range");
    }
    if (value.is_object()) {
        const auto properties = schema.value("properties", Json::object());
        for (const auto& key : schema.value("required", Json::array()))
            if (!value.contains(key.get<std::string>()))
                throw std::invalid_argument(path + ": missing " + key.get<std::string>());
        for (auto it = value.begin(); it != value.end(); ++it) {
            if (properties.contains(it.key()))
                validateSchema(it.value(), properties[it.key()], path + "." + it.key());
            else if (schema.contains("additionalProperties") && schema["additionalProperties"].is_object())
                validateSchema(it.value(), schema["additionalProperties"], path + "." + it.key());
            else if (schema.value("additionalProperties", Json(true)) == false)
                throw std::invalid_argument(path + ": unknown field " + it.key());
        }
    }
    if (value.is_array() && schema.contains("items"))
        for (const auto& item : value)
            validateSchema(item, schema["items"], path + "[]");
}
Json content(Json data) {
    return {{"content", Json::array({{{"type", "text"}, {"text", data.dump()}}})},
            {"structuredContent", std::move(data)},
            {"isError", false}};
}
}  // namespace
Json error(const Json& id, int code, const std::string& message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}
Protocol::Protocol(Control control, std::function<Json()> launch)
    : control_(std::move(control)), launch_(std::move(launch)) {}
Json Protocol::tools() const {
    static const auto result = catalog();
    return result;
}
std::optional<Json> Protocol::dispatch(const Json& request) {
    if (!request.is_object() || request.value("jsonrpc", Json{}) != "2.0" || !request.contains("method") ||
        !request["method"].is_string())
        return error(nullptr, -32600, "Invalid JSON-RPC request");
    const bool notification = !request.contains("id");
    const auto id = request.value("id", Json{});
    if (!notification && !id.is_string() && !id.is_number_integer())
        return error(nullptr, -32600, "Invalid request ID");
    const auto method = request["method"].get<std::string>();
    if (notification) return {};  // No response to initialized/cancelled/progress notifications.
    try {
        const auto p = request.value("params", Json::object());
        if (!p.is_object()) return error(id, -32602, "params must be an object");
        Json result;
        if (method == "initialize") {
            auto version = p.value("protocolVersion", std::string("2025-11-25"));
            if (version != "2025-11-25" && version != "2025-06-18" && version != "2025-03-26" &&
                version != "2024-11-05")
                version = "2025-11-25";
            result = {{"protocolVersion", version},
                      {"capabilities", {{"tools", {{"listChanged", false}}}}},
                      {"serverInfo", {{"name", "AstroPhoto"}, {"version", ApplicationVersion}}},
                      {"instructions",
                       "Native C++ control inside the real AstroPhoto UI process, using one selected transport. "
                       "Inspect state before hardware actions. Commands return IDs; poll command_status then get_state "
                       "for operation results. Never repeat a timed-out shutter/lens command blindly. AF accuracy "
                       "still requires real-camera validation."}};
        } else if (method == "ping")
            result = Json::object();
        else if (method == "tools/list")
            result = {{"tools", tools()}};
        else if (method == "tools/call") {
            const auto name = p.at("name").get<std::string>();
            const auto args = p.value("arguments", Json::object());
            auto all = tools();
            auto it = std::find_if(all.begin(), all.end(), [&](const Json& t) { return t["name"] == name; });
            if (it == all.end()) return error(id, -32602, "Unknown tool: " + name);
            try {
                validateSchema(args, (*it)["inputSchema"]);
                result = invoke(name, args);
            } catch (const std::exception& e) {
                result = {{"content", Json::array({{{"type", "text"}, {"text", e.what()}}})}, {"isError", true}};
            }
        } else
            return error(id, -32601, "Method not found");
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
    } catch (const std::exception& e) {
        return error(id, -32602, e.what());
    }
}
Json Protocol::invoke(const std::string& name, const Json& a) {
    auto call = [&](const std::string& method, const Json& p = Json{}) {
        auto result = control_(method, p.is_null() ? Json::object() : p);
        if (!result.value("ok", false))
            throw std::runtime_error(result.value("error", std::string("Application rejected command")));
        return result;
    };
    auto command = [&](const std::string& action, Json extra = Json{}) {
        extra["action"] = action;
        return content(call("command", extra));
    };
    if (name == "app_launch") return content(launch_());
    if (name == "app_status") {
        try {
            auto state = call("state");
            return content(
                {{"running", true}, {"connected", state["state"]["connected"]}, {"model", state["state"]["model"]}});
        } catch (const std::exception& e) {
            return content({{"running", false}, {"detail", e.what()}});
        }
    }
    if (name == "get_control_schema")
        return content(
            {{"settings", settingsSchema()},
             {"ui", uiSchema()},
             {"restart_required_settings",
              {"tick_ms", "live_view_ms", "live_analysis_ms", "lens_poll_ms", "download_timeout_seconds",
               "busy_retries", "retry_delay_ms", "keep_alive_seconds", "reconnect_attempts", "reconnect_delay_ms",
               "max_log_entries", "window_width", "window_height", "property_labels"}},
             {"notes",
              "Settings patches change the UI in memory; save_settings persists. Restart to apply worker/connection "
              "settings. Camera properties require camera_set_property. Read command_status; completed acknowledges "
              "command handling, not completion of autofocus/exposure."}});
    if (name == "plate_capture_solve")
        return content(call("true_north", {{"action", a.value("review_on_pc", false) ? "capture_review" : "capture_plate"}, {"fov", a.value("fov", 0.)}}));
    if (name == "true_north_state") return content(call("true_north", {{"action", "state"}}));
    if (name == "telescope_control") return content(call("telescope",a));
    if (name == "true_north_demo")
        return content(
            call("true_north", {{"action", "demo"}, {"degrees", a.at("degrees")}, {"run", a.value("run", true)}}));
    if (name == "true_north_solve") {
        Json p = {{"action", "solve"}};
        if (a.contains("options")) p["options"] = a.at("options");
        return content(call("true_north", p));
    }
    if (name == "get_state") return content(call("state"));
    if (name == "get_settings") return content(call("config"));
    if (name == "update_settings") return content(call("config_patch", a.at("patch")));
    if (name == "save_settings") return command("save_config");
    if (name == "update_ui") return content(call("ui_patch", a.at("patch")));
    if (name == "camera_properties") {
        auto s = call("state")["state"];
        return content({{"connected", s["connected"]}, {"properties", s["properties"]}, {"lens", s["lens"]}});
    }
    if (name == "camera_set_native_control")
        return command(
            "set_device_control",
            {{"control_id", a.at("id")}, {"control_value", a.at("value")}, {"automatic", a.value("automatic", false)}});
    if (name == "camera_configure_capture") return command("configure_capture", {});
    if (name == "frame_capture_control")
        return command(a.at("action") == "start" ? "frame_capture_start" : "frame_capture_stop", {});
    if (name == "camera_set_property") {
        if (a.contains("value") == a.contains("label"))
            throw std::invalid_argument("Supply exactly one of value or label");
        Json p = {{"property", a.at("property")}};
        if (a.contains("value"))
            p["value"] = a["value"];
        else {
            int matches = 0;
            const auto state = call("state");
            for (const auto& property : state["state"]["properties"])
                if (property["id"] == a["property"])
                    for (const auto& choice : property["choices"])
                        if (choice["label"] == a["label"]) {
                            p["value"] = choice["value"];
                            ++matches;
                        }
            if (matches != 1) throw std::invalid_argument("Label not found or ambiguous; inspect camera_properties");
        }
        return command("set_property", p);
    }
    if (name == "camera_connection") return command(a.at("action"));
    if (name == "live_view") return command("live_view", {{"value", a.at("enabled")}});
    if (name == "lens_move") return command("lens_move", {{"value", a.at("step")}});
    if (name == "live_zoom") return command("zoom", {{"value", a.at("ratio")}});
    if (name == "capture_single") return command("capture_single");
    if (name == "stack_control") return command("stack_" + a.at("action").get<std::string>());
    if (name == "stack_stretch") {
        Json p = {{"action", "stack_stretch"}, {"u", a.at("low")}, {"v", a.at("mid")}, {"value", a.at("high")}};
        for (auto key : {"asinh", "auto_stretch", "stretch_target", "stretch_mask", "stretch_strength"})
            if (a.contains(key)) p[key] = a.at(key);
        return content(call("command", p));
    }
    if (name == "sequence_control") {
        auto action = a.at("action").get<std::string>();
        return command(action == "stop" ? "stop" : "sequence_" + action);
    }
    if (name == "autofocus_control") return command("autofocus_" + a.at("action").get<std::string>());
    if (name == "point_focus_control") {
        auto p = a;
        const auto action = p.at("action").get<std::string>();
        p.erase("action");
        if (action == "start" && (!p.contains("u") || !p.contains("v")))
            throw std::invalid_argument("Point autofocus start requires u and v");
        return command("point_focus_" + action, p);
    }
    if (name == "command_status") return content(call("command_status", a));
    if (name == "get_logs") return content(call("logs", a));
    if (name == "get_analysis") {
        auto p = a;
        if (!p.contains("source")) p["source"] = "live";
        return content(call("analysis", p));
    }
    if (name == "get_layout") return content(call("layout"));
    if (name == "set_layout") return content(call("layout", a));
    if (name == "app_window") return content(call("window", a));
    if (name == "get_image") {
        auto result = call("image", a);
        const auto data = result.at("data");
        result.erase("data");
        return {{"content", Json::array({{{"type", "text"}, {"text", result.dump()}},
                                         {{"type", "image"}, {"data", data}, {"mimeType", result.at("mime_type")}}})},
                {"isError", false}};
    }
    throw std::invalid_argument("Unknown tool");
}
}  // namespace astro::mcp
