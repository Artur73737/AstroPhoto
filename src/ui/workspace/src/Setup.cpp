#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <winsqlite/winsqlite3.h>
#include <astro/ui/workspace/Setup.hpp>
#include <astro/ui/panels/telescope/TelescopePanel.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <memory>
#include <stdexcept>

namespace astro::ui {
namespace {
using Statement = std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;
struct Database {
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db{nullptr,sqlite3_close};
    void check(int result) {
        if (result != SQLITE_OK) throw std::runtime_error(db ? sqlite3_errmsg(db.get()) : "Cannot open setup database");
    }
    void exec(const char* sql) { check(sqlite3_exec(db.get(),sql,nullptr,nullptr,nullptr)); }
    Statement prepare(const char* sql) {
        sqlite3_stmt* stmt{};
        check(sqlite3_prepare_v2(db.get(),sql,-1,&stmt,nullptr));
        return Statement(stmt,sqlite3_finalize);
    }
    explicit Database(const std::filesystem::path& path) {
        if (path.empty()) throw std::runtime_error("Setup folder unavailable");
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
        sqlite3* handle{};
        const auto result = sqlite3_open16(path.c_str(),&handle);
        db.reset(handle);
        check(result);
        check(sqlite3_busy_timeout(handle,500));
        exec("CREATE TABLE IF NOT EXISTS profiles("
             "id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT UNIQUE COLLATE NOCASE NOT NULL,"
             "latitude REAL NOT NULL, longitude REAL NOT NULL, elevation REAL NOT NULL,"
             "focal_mm REAL NOT NULL, aperture_mm REAL NOT NULL, pixel_um REAL NOT NULL,"
             "width INTEGER NOT NULL, height INTEGER NOT NULL, active INTEGER NOT NULL DEFAULT 0)");
        exec("PRAGMA foreign_keys=ON");
        exec("CREATE TABLE IF NOT EXISTS finder_settings("
             "profile INTEGER PRIMARY KEY REFERENCES profiles(id) ON DELETE CASCADE,"
             "minutes INTEGER NOT NULL, degrees REAL NOT NULL)");
    }
    SetupLibrary list() {
        SetupLibrary library;
        auto query = prepare("SELECT id,name,latitude,longitude,elevation,focal_mm,aperture_mm,pixel_um,width,height,active,minutes,degrees "
                             "FROM profiles LEFT JOIN finder_settings ON profile=id ORDER BY name COLLATE NOCASE");
        auto* q = query.get();
        int rc;
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            SetupProfile p;
            p.id = sqlite3_column_int64(q,0);
            p.name = reinterpret_cast<const char*>(sqlite3_column_text(q,1));
            p.latitude = sqlite3_column_double(q,2);
            p.longitude = sqlite3_column_double(q,3);
            p.elevation = sqlite3_column_double(q,4);
            auto& o = p.optics;
            o.focalMm = sqlite3_column_double(q,5);
            o.apertureMm = sqlite3_column_double(q,6);
            o.pixelUm = sqlite3_column_double(q,7);
            o.width = o.sensorWidth = sqlite3_column_int(q,8);
            o.height = o.sensorHeight = sqlite3_column_int(q,9);
            if (sqlite3_column_type(q,11) != SQLITE_NULL) {
                p.checkMinutes = sqlite3_column_int(q,11);
                p.driftDegrees = sqlite3_column_double(q,12);
            }
            library.profiles.push_back(p);
            if (sqlite3_column_int(q,10)) library.active = p;
        }
        if (rc != SQLITE_DONE) check(rc);
        return library;
    }
};
}

SetupLibrary readSetups(const std::filesystem::path& path) { return Database(path).list(); }

SetupLibrary saveSetup(const std::filesystem::path& path, SetupProfile p, bool remove) {
    auto& o = p.optics;
    if (!remove) {
        if (p.name.find_first_not_of(" \t") == std::string::npos || p.name.size()>120)
            throw std::invalid_argument("Nome profilo / Profile name (1–120)");
        p.name = p.name.substr(p.name.find_first_not_of(" \t"));
        p.name.resize(p.name.find_last_not_of(" \t")+1);
        if (!(p.latitude >= -90 && p.latitude <= 90 && p.longitude >= -180 && p.longitude <= 180 &&
              p.elevation >= -1000 && p.elevation <= 10000))
            throw std::invalid_argument("Lat ±90°, Lon ±180°, WGS84 -1000…10000 m");
        o.width = o.sensorWidth;
        o.height = o.sensorHeight;
        o.bin = 1;
        if (p.checkMinutes < 1 || p.checkMinutes > 1440 || !(p.driftDegrees >= .001 && p.driftDegrees < 5))
            throw std::invalid_argument("ASTAP: 1–1440 min, 0.001° ≤ errore < 5°");
        o.fieldHeight();
    }
    Database db(path);
    db.exec("BEGIN IMMEDIATE");
    // Closing a connection with an uncommitted transaction rolls back every change.
    if (!remove) db.exec("UPDATE profiles SET active=0 WHERE active=1");
    auto stmt = db.prepare(remove ? "DELETE FROM profiles WHERE id=?1" : p.id ?
        "UPDATE profiles SET name=?2,latitude=?3,longitude=?4,elevation=?5,focal_mm=?6,aperture_mm=?7,"
        "pixel_um=?8,width=?9,height=?10,active=1 WHERE id=?1" :
        "INSERT INTO profiles (name,latitude,longitude,elevation,focal_mm,aperture_mm,pixel_um,width,height,active)"
        " VALUES (?2,?3,?4,?5,?6,?7,?8,?9,?10,1)");
    auto* q = stmt.get();
    db.check(sqlite3_bind_int64(q,1,p.id));
    if (!remove) {
        db.check(sqlite3_bind_text(q,2,p.name.c_str(),-1,SQLITE_TRANSIENT));
        int index=3;
        for (double v : {p.latitude,p.longitude,p.elevation,o.focalMm,o.apertureMm,o.pixelUm})
            db.check(sqlite3_bind_double(q,index++,v));
        db.check(sqlite3_bind_int(q,9,o.sensorWidth));
        db.check(sqlite3_bind_int(q,10,o.sensorHeight));
    }
    const int rc = sqlite3_step(q);
    if (rc == SQLITE_CONSTRAINT) throw std::invalid_argument("Nome già in uso / Name already in use");
    if (rc != SQLITE_DONE) db.check(rc);
    if (!sqlite3_changes(db.db.get())) throw std::runtime_error("Unknown setup");
    if (!remove) {
        const auto id = p.id ? p.id : sqlite3_last_insert_rowid(db.db.get());
        auto limits = db.prepare("INSERT OR REPLACE INTO finder_settings(profile,minutes,degrees) VALUES(?1,?2,?3)");
        db.check(sqlite3_bind_int64(limits.get(),1,id));
        db.check(sqlite3_bind_int(limits.get(),2,p.checkMinutes));
        db.check(sqlite3_bind_double(limits.get(),3,p.driftDegrees));
        const int result = sqlite3_step(limits.get());
        if (result != SQLITE_DONE) db.check(result);
    }
    auto library = db.list();
    db.exec("COMMIT");
    return library;
}

void SetupDialog::restore() {
    try {
        PWSTR path{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&path))) throw std::runtime_error("LocalAppData unavailable");
        file = std::filesystem::path(path)/"AstroPhoto"/"setup.sqlite3";
        CoTaskMemFree(path);
        if (std::filesystem::exists(file)) library = readSetups(file);
        if (library.active) applySetup(library.active);
    } catch (const std::exception& e) { error = e.what(); }
}
void SetupDialog::commit(SetupProfile profile,bool remove) {
    if (setupLocked()) throw std::logic_error("Plate solve in progress");
    library = saveSetup(file,profile,remove);
    applySetup(library.active);
    draft = library.active.value_or(SetupProfile{});
    error.clear();
}

std::string SetupDialog::remote(std::string_view request,TelescopePanel& mount) {
    using J = nlohmann::json;
    const auto args = J::parse(request);
    const auto action = args.at("action").get<std::string>();
    if (action == "finder_settings") {
        if (editing || mount.inUse() || !library.active) throw std::logic_error("Verifica il profilo Setup e disattiva il controllo ASTAP");
        auto p = *library.active;
        if (args.at("profile").get<long long>() != p.id) throw std::logic_error("Profilo cambiato");
        p.checkMinutes = args.at("minutes").get<int>();
        p.driftDegrees = args.at("degrees").get<double>();
        commit(p);
        return J{{"accepted",true}}.dump();
    }
    if (action == "setup") {
        if (editing || mount.inUse()) throw std::logic_error("Setup occupato");
        const auto id = args.at("profile").get<long long>();
        for (auto& p : library.profiles)
            if (p.id == id) { commit(p); return J{{"accepted",true}}.dump(); }
        throw std::invalid_argument("Unknown setup");
    }
    auto response = mount.remoteControl(request);
    if (action != "state" && action != "ports") return response;
    auto state = J::parse(response);
    state["profiles"] = J::array();
    for (const auto& p : library.profiles) state["profiles"].push_back({{"id",p.id},{"name",p.name}});
    if (library.active) {
        state["setup"] = library.active->name;
        state["setup_id"] = library.active->id;
        state["minutes"] = library.active->checkMinutes;
        state["degrees"] = library.active->driftDegrees;
    }
    return state.dump();
}

void SetupDialog::render(bool en,bool busy) {
    auto t = [en](const char* it,const char* english) { return en ? english : it; };
    if (open) {
        open = false;
        draft = library.active.value_or(SetupProfile{});
        ImGui::OpenPopup("Setup");
    }
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_Appearing,{.5f,.5f});
    ImGui::SetNextWindowSize({std::min(viewport->WorkSize.x*.96f,ImGui::GetFontSize()*41),
                              std::min(viewport->WorkSize.y*.94f,ImGui::GetFrameHeightWithSpacing()*21)},ImGuiCond_Appearing);
    bool keepOpen = true;
    editing = ImGui::BeginPopupModal("Setup",&keepOpen,ImGuiWindowFlags_NoDocking);
    if (!editing) return;
    ImGui::Text("%s  %s",t("Attivo","Active"),library.active ? library.active->name.c_str() : "—");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.58f);
    if (ImGui::BeginCombo("##profiles",draft.id ? draft.name.c_str() : t("Nuovo profilo","New profile"))) {
        for (const auto& p : library.profiles) {
            ImGui::PushID(std::to_string(p.id).c_str());
            if (ImGui::Selectable(p.name.c_str(),draft.id==p.id)) { draft=p; error.clear(); }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(t("Nuovo","New"))) { draft={}; error.clear(); }
    ImGui::SameLine();
    if (ImGui::Button(t("Duplica","Duplicate"))) { draft.id=0; draft.name.clear(); error.clear(); }
    ImGui::BeginChild("SetupFields",{0,-ImGui::GetFrameHeightWithSpacing()*3});
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x*.5f);
    ImGui::InputText(t("Nome profilo","Profile name"),&draft.name);
    ImGui::SeparatorText(t("Luogo di osservazione","Observation site"));
    ImGui::TextDisabled("%s",t("Gradi decimali, nord ed est positivi","Decimal degrees, positive north and east"));
    ImGui::InputDouble(t("Latitudine (°)","Latitude (°)"),&draft.latitude,0,0,"%.7f");
    ImGui::InputDouble(t("Longitudine (°)","Longitude (°)"),&draft.longitude,0,0,"%.7f");
    ImGui::InputDouble(t("Quota WGS84 (m)","WGS84 height (m)"),&draft.elevation,0,0,"%.1f");
    ImGui::SeparatorText(t("Ottica e sensore","Optics and sensor"));
    auto& o=draft.optics;
    ImGui::InputDouble(t("Focale effettiva (mm)","Effective focal length (mm)"),&o.focalMm,0,0,"%.2f");
    ImGui::InputDouble(t("Apertura (mm)","Aperture (mm)"),&o.apertureMm,0,0,"%.2f");
    ImGui::InputDouble(t("Pixel nativo (µm)","Native pixel (µm)"),&o.pixelUm,0,0,"%.4f");
    int dimensions[]{o.sensorWidth,o.sensorHeight};
    if (ImGui::InputInt2(t("Sensore L × H (px)","Sensor W × H (px)"),dimensions)) {
        o.sensorWidth=dimensions[0]; o.sensorHeight=dimensions[1];
    }
    o.width=o.sensorWidth; o.height=o.sensorHeight;
    try {
        const auto angle=o.fieldHeight();
        ImGui::Text("%s %.4f°    f/%.2f",t("Campo verticale","Vertical field"),angle,o.focalMm/o.apertureMm);
    } catch (const std::exception&) {}
    ImGui::SeparatorText(t("Ricentraggio automatico ASTAP","Automatic ASTAP centering"));
    ImGui::InputInt(t("Intervallo (min)","Interval (min)"),&draft.checkMinutes,1,5);
    ImGui::InputDouble(t("Tolleranza (°)","Tolerance (°)"),&draft.driftDegrees,0,0,"%.4f");
    ImGui::PopItemWidth();
    ImGui::EndChild();
    const bool locked=busy || setupLocked();
    ImGui::TextWrapped("%s",locked ? t("Operazione in corso","Operation in progress") : error.c_str());
    ImGui::BeginDisabled(locked);
    if (ImGui::Button(t("Salva e attiva","Save and activate"))) {
        try { commit(draft); ImGui::CloseCurrentPopup(); }
        catch (const std::exception& e) { error=e.what(); }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!draft.id);
    if (ImGui::Button(t("Elimina","Delete"))) ImGui::OpenPopup("##deleteSetup");
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("##deleteSetup")) {
        if (ImGui::Button(t("Conferma eliminazione","Confirm deletion"))) {
            try { commit(draft,true); } catch (const std::exception& e) { error=e.what(); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(t("Annulla","Cancel"))) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
}
