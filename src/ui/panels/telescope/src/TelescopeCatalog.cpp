#include <astro/ui/panels/telescope/TelescopePanel.hpp>

#include <astro/features/telescope/centering/MountAstrometry.hpp>
#include <algorithm>
#include <chrono>
#include <imgui.h>

namespace astro::ui {
namespace {
std::string_view primaryAlias(const telescope::SkyObject& object) {
    const std::string_view aliases(object.aliases);
    return aliases.substr(0,aliases.find(','));
}

std::string catalogId(const telescope::SkyObject& object) {
    const auto alias = primaryAlias(object);
    if (alias.size() >= 2 && alias.front() == 'M' && alias.find_first_not_of("0123456789",1) == std::string_view::npos)
        return std::string(alias)+" / "+object.id;
    return object.id;
}

const char* objectType(const telescope::SkyObject& object,bool english) {
    const auto& type = object.type;
    if (type == "G") return english ? "Galaxy" : "Galassia";
    if (type == "OCl" || type == "GCl" || type == "Cl+N") return english ? "Cluster" : "Ammasso";
    if (type == "PN" || type == "Neb" || type == "HII" || type == "RfN" || type == "DrkN" || type == "SNR")
        return english ? "Nebula" : "Nebulosa";
    if (type == "Star" || type == "*" || type == "**") return english ? "Star" : "Stella";
    return type.c_str();
}
} // namespace

bool TelescopePanel::gotoSelected(telescope::Equatorial target, std::string name, bool finder) {
    try {
        if (commandBusy() || !connected_) throw std::logic_error("Connetti OnStep / Connect OnStep");
        if (finder) {
            startCentering(target);
        } else {
            submit([this,target,site = setupSite()] {
                auto& mount = *session_.controller;
                const auto reference = mount.reference(site);
                mount.gotoTarget(telescope::nativePointing(target,reference,
                    std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now())));
                return std::string("GoTo accepted");
            });
        }
        selectedTarget_ = target;
        ra_ = target.ra;
        dec_ = target.dec;
        targetName_ = std::move(name);
        return true;
    } catch (const std::exception& e) {
        status_ = e.what();
        return false;
    }
}

void TelescopePanel::pollCatalog() {
    using namespace std::chrono_literals;
    if (loadingCatalog_.valid() && loadingCatalog_.wait_for(0ms) == std::future_status::ready) {
        try {
            catalog_.emplace(loadingCatalog_.get());
            matches_ = catalog_->find(search_.data(),catalogFilter_ != 1,catalogFilter_ != 2);
        } catch (const std::exception& e) {
            catalogError_ = e.what();
        }
    }

}

void TelescopePanel::loadCatalog() {
    if (!catalog_ && !loadingCatalog_.valid() && catalogError_.empty()) {
        loadingCatalog_ = std::async(std::launch::async, [] {
            return telescope::SkyCatalog(telescope::installedSkyCatalog());
        });
    }
}

void TelescopePanel::catalogDialog(bool english) {
    const auto text = [english](const char* italian,const char* en) { return english ? en : italian; };
    const auto* name = text("Catalogo GoTo###MountGotoCatalog","GoTo catalog###MountGotoCatalog");
    if (!ImGui::IsPopupOpen(name)) return;
    const auto* main = ImGui::GetMainViewport();
    const float em = ImGui::GetFontSize();
    const float row = ImGui::GetFrameHeightWithSpacing();
    ImVec2 origin = main->WorkPos, area = main->WorkSize;
    // The controller can be a separate native window on another monitor.
    if (const auto* owner = ImGui::GetWindowViewport(); owner != main) {
        const auto centre = owner->GetCenter();
        const bool inside = centre.x >= origin.x && centre.x < origin.x+area.x &&
                            centre.y >= origin.y && centre.y < origin.y+area.y;
        if (!inside) for (const auto& screen : ImGui::GetPlatformIO().Monitors) {
            const auto pos = screen.WorkPos, size = screen.WorkSize;
            if (centre.x < pos.x || centre.x >= pos.x+size.x || centre.y < pos.y || centre.y >= pos.y+size.y) continue;
            origin = pos;
            area = size;
            break;
        }
    }
    auto* storage = ImGui::GetStateStorage();
    const auto widthKey = ImGui::GetID("##CatalogAreaWidth");
    const auto heightKey = ImGui::GetID("##CatalogAreaHeight");
    const bool resized = storage->GetFloat(widthKey) != area.x || storage->GetFloat(heightKey) != area.y;
    storage->SetFloat(widthKey,area.x);
    storage->SetFloat(heightKey,area.y);
    const auto placement = resized ? ImGuiCond_Always : ImGuiCond_Appearing;
    const ImVec2 limit{std::max(1.f,area.x-2*em),std::max(1.f,area.y-2*em)};
    ImGui::SetNextWindowSizeConstraints({std::min(23*em,limit.x),std::min(11*row,limit.y)},limit);
    ImGui::SetNextWindowSize({std::min(40*em,limit.x),std::min(18*row,limit.y)},placement);
    ImGui::SetNextWindowPos({origin.x+area.x*.5f,origin.y+area.y*.5f},placement,{.5f,.5f});
    bool open = true;
    if (!ImGui::BeginPopupModal(name,&open,ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) return;
    loadCatalog();

    if (ImGui::BeginTabBar("##GoToSource")) {
        if (ImGui::BeginTabItem(text("Catalogo","Catalog"))) {
            if (!catalogError_.empty()) {
                ImGui::TextWrapped("%s",catalogError_.c_str());
                if (ImGui::Button(text("Riprova","Retry"))) catalogError_.clear();
            } else if (!catalog_) {
                ImGui::TextUnformatted(text("Caricamento OpenNGC e HYG…","Loading OpenNGC and HYG…"));
            } else {
                const float width = ImGui::GetContentRegionAvail().x;
                const bool narrow = width < 32*em;
                const float filterWidth = 11*em;
                ImGui::SetNextItemWidth(narrow ? -1.f : width-filterWidth-ImGui::GetStyle().ItemSpacing.x);
                const bool changed = ImGui::InputTextWithHint("##SkySearch",
                    text("Cerca M42, NGC 7000, IC 434, HIP o nome","Search M42, NGC 7000, IC 434, HIP or name"),
                    search_.data(),search_.size());
                const char* filters[]{text("Tutti","All"),text("Cielo profondo","Deep sky"),text("Stelle","Stars")};
                if (!narrow) ImGui::SameLine();
                ImGui::SetNextItemWidth(narrow ? std::min(filterWidth,width*.5f) : filterWidth);
                const bool filtered = ImGui::Combo("##SkyFilter",&catalogFilter_,filters,3);
                if (changed || filtered) {
                    matches_ = catalog_->find(search_.data(),catalogFilter_ != 1,catalogFilter_ != 2);
                    catalogSelection_.reset();
                }
                if (narrow) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%zu / %zu",matches_.size(),catalog_->objects().size());
                }
                const float tableHeight = std::max(2*row,ImGui::GetContentRegionAvail().y-row-ImGui::GetTextLineHeightWithSpacing());
                if (ImGui::BeginTable("##SkyObjects",narrow ? 2 : 3,ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_BordersInnerV,{0,tableHeight})) {
                    ImGui::TableSetupColumn("ID",ImGuiTableColumnFlags_WidthFixed,narrow ? 9*em : 11*em);
                    ImGui::TableSetupColumn(narrow ? text("Nome / tipo","Name / type") : text("Nome / alias","Name / aliases"));
                    if (!narrow) ImGui::TableSetupColumn(text("Tipo","Type"),ImGuiTableColumnFlags_WidthFixed,7*em);
                    ImGui::TableSetupScrollFreeze(0,1);
                    ImGui::TableHeadersRow();
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(matches_.size()));
                    while (clipper.Step()) {
                        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                            const auto index = matches_[i];
                            const auto& object = catalog_->objects()[index];
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::PushID(static_cast<int>(index));
                            if (ImGui::Selectable(catalogId(object).c_str(),catalogSelection_ == index,ImGuiSelectableFlags_SpanAllColumns))
                                catalogSelection_ = index;
                            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  %s  %s\n%s",object.id.c_str(),object.name.c_str(),objectType(object,english),object.aliases.c_str());
                            ImGui::PopID();
                            ImGui::TableSetColumnIndex(1);
                            const auto display = object.name.empty() ? primaryAlias(object) : std::string_view(object.name);
                            if (!display.empty()) ImGui::TextUnformatted(display.data(),display.data()+display.size());
                            if (!narrow) ImGui::TableSetColumnIndex(2);
                            if (!narrow || display.empty()) ImGui::TextUnformatted(objectType(object,english));
                        }
                    }
                    ImGui::EndTable();
                }
                const auto* object = catalogSelection_ ? &catalog_->objects()[*catalogSelection_] : nullptr;
                if (object && object->position)
                    ImGui::Text(narrow ? "J2000  RA %.4f°  Dec %+.4f°" : "J2000  RA %.6f°  Dec %+.6f°",object->position->ra,object->position->dec);
                else ImGui::TextDisabled("%s",object ? text("Coordinate assenti","Coordinates unavailable") :
                                                    text("Scegli un soggetto","Choose a target"));
                if (!narrow) {
                    ImGui::TextDisabled("%zu / %zu",matches_.size(),catalog_->objects().size());
                    ImGui::SameLine();
                }
                const auto select = text("Seleziona","Select");
                const auto close = text("Chiudi","Close");
                const float buttons = ImGui::CalcTextSize(select).x+ImGui::CalcTextSize(close).x+
                                      ImGui::GetStyle().FramePadding.x*4+ImGui::GetStyle().ItemSpacing.x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,ImGui::GetContentRegionAvail().x-buttons));
                ImGui::BeginDisabled(!object || !object->position);
                if (ImGui::Button(select)) {
                    selectedTarget_ = object->position;
                    targetName_ = catalogId(*object);
                    if (!object->name.empty()) targetName_ += "  " + object->name;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button(close)) ImGui::CloseCurrentPopup();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(text("Coordinate","Coordinates"))) {
            ImGui::PushItemWidth(-9*em);
            ImGui::InputDouble("RA J2000 (°)",&ra_,0,0,"%.6f");
            ImGui::InputDouble("Dec J2000 (°)",&dec_,0,0,"%.6f");
            ImGui::PopItemWidth();
            ImGui::BeginDisabled(!(ra_ >= 0 && ra_ < 360 && dec_ >= -90 && dec_ <= 90));
            if (ImGui::Button(text("Seleziona","Select"))) {
                selectedTarget_ = telescope::Equatorial{ra_,dec_};
                targetName_ = text("Coordinate manuali","Manual coordinates");
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button(text("Chiudi","Close"))) ImGui::CloseCurrentPopup();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndPopup();
}
} // namespace astro::ui
