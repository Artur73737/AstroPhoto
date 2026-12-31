#include <astro/ui/panels/telescope/TelescopePanel.hpp>
#include <astro/features/telescope/serial/WinSerial.hpp>
#include <astro/features/telescope/centering/MountAstrometry.hpp>

#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <imgui.h>

namespace astro::ui {
TelescopePanel::~TelescopePanel() {
    cancelCentering_.store(true);
    if (pending_.valid()) pending_.wait();
    if (session_.controller) {
        try { session_.controller->stop(); } catch (...) {}
    }
}

void TelescopePanel::submit(std::function<std::string()> operation, bool refreshOnly) {
    if (pending_.valid()) {
        if (refreshOnly_ && !refreshOnly) queuedCommand_ = std::move(operation);
        return;
    }
    refreshOnly_ = refreshOnly;
    pending_ = std::async(std::launch::async, [this,operation = std::move(operation)] {
        std::string result;
        std::exception_ptr error;
        try { result = operation(); } catch (...) { error = std::current_exception(); }
        try {
            if (session_.controller) sampleTelemetry();
        } catch (const std::exception& e) {
            if (!error) throw std::runtime_error(std::string("OnStep readback: ")+e.what());
        }
        if (error) std::rethrow_exception(error);
        return result;
    });
}

bool TelescopePanel::commandBusy() const {
    return (pending_.valid() && !refreshOnly_) || static_cast<bool>(queuedCommand_);
}

void TelescopePanel::sampleTelemetry() {
    auto& controller = *session_.controller;
    const Telemetry sample{controller.status(),controller.position(),controller.motorRates()};
    std::lock_guard lock(telemetryMutex_);
    latestTelemetry_ = sample;
    latestSample_ = std::chrono::steady_clock::now();
}

void TelescopePanel::poll() {
    using namespace std::chrono_literals;
    if (!pending_.valid() || pending_.wait_for(0ms) != std::future_status::ready) return;
    try {
        const auto result = pending_.get();
        if (!refreshOnly_) status_ = result;
    } catch (const std::exception& e) {
        status_ = e.what();
        if (autoEnabled_) disableAuto();
    }
    if (autoRunning_) {
        autoRunning_ = false;
        if (autoEnabled_) {
            if (const auto p = activeSetup()) nextCheck_ = std::chrono::steady_clock::now()+std::chrono::minutes(p->checkMinutes);
            else disableAuto();
        }
    }
    connected_ = static_cast<bool>(session_.controller);
    if (!connected_) {
        levelConfirmed_ = false;
        std::lock_guard lock(telemetryMutex_);
        latestTelemetry_.reset();
    }
    lastTelemetry_ = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(measurementMutex_);
        centeringStatus_.clear();
    }
    if (stopPending_) {
        stopPending_ = false;
        queuedCommand_ = {};
        if (session_.controller) submit([this] {
            session_.controller->stop();
            return std::string("STOP");
        });
    } else if (pendingRelease_) {
        const auto direction = *pendingRelease_;
        pendingRelease_.reset();
        if (connected_) submit([this,direction] {
            session_.controller->stopManual(direction);
            return std::string("Guide stopped");
        });
    } else if (queuedCommand_) {
        auto action = std::move(queuedCommand_);
        queuedCommand_ = {};
        submit(std::move(action));
    }
}

void TelescopePanel::directionPad(bool english) {
    const auto origin = ImGui::GetCursorScreenPos();
    const float available = ImGui::GetContentRegionAvail().x;
    const float diameter = std::min(available,ImGui::GetFontSize()*13.f);
    if (diameter < 40) return;
    const ImVec2 centre{origin.x+available*.5f,origin.y+diameter*.5f};
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddCircleFilled(centre,diameter*.5f,ImGui::GetColorU32(ImGuiCol_FrameBg),64);
    draw->AddCircle(centre,diameter*.5f-1,ImGui::GetColorU32(ImGuiCol_Border),64);

    const float offset = diameter*.365f;
    auto button = [&](const char* id,const char* text,float x,float y,float radius) {
        const ImVec2 at{centre.x+x,centre.y+y};
        ImGui::SetCursorScreenPos({at.x-radius,at.y-radius});
        const bool clicked = ImGui::InvisibleButton(id,{radius*2,radius*2});
        const auto color = ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_ButtonActive :
                                            ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
        draw->AddCircleFilled(at,radius,color,32);
        if (ImGui::IsItemFocused()) draw->AddCircle(at,radius,ImGui::GetColorU32(ImGuiCol_NavHighlight),32,2);
        const auto ink = ImGui::GetColorU32(ImGuiCol_Text);
        if (text) {
            const float size = text[1] == '\0' ? std::min(ImGui::GetFontSize()*1.4f, radius*1.1f)
                                               : ImGui::GetFontSize();
            auto* font = ImGui::GetFont();
            const auto bounds = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
            draw->AddText(font, size, {at.x-bounds.x*.5f,at.y-bounds.y*.5f},ink,text);
        } else {
            // Rotate the upward SVG arrow onto the radial axis of this diagonal.
            static constexpr ImVec2 arrow[] = {
#include <MountArrow.inc>
            };
            const float scale = radius / (12.f * offset);
            for (const auto& point : arrow) {
                const float u = (point.x - 12.f) * scale, v = (point.y - 12.f) * scale;
                draw->PathLineTo({at.x - y*u - x*v, at.y + x*u - y*v});
            }
            draw->PathFillConcave(ink);
        }
        return clicked;
    };
    const auto jog = [&](const char* id,const char* cardinal,float x,float y,telescope::Direction direction) {
        button(id,cardinal,x,y,diameter*.103f);
        if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            connected_ && !commandBusy() && !remoteHold_ && !pendingRelease_) {
            disableAuto();
            heldDirection_ = remoteHold_ = direction;
            submit([this,direction,preset = guidePreset_] {
                session_.controller->startManual(direction,preset);
                return std::string("Manual slew");
            });
        }
        if (heldDirection_ == direction && (!ImGui::IsItemActive() || !ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
            !ImGui::IsItemHovered() || !ImGui::IsWindowFocused())) {
            heldDirection_.reset();
            releaseRemoteHold();
        }
    };
    const float d = offset*.707107f;
    jog("##mount-ne",nullptr,d,-d,telescope::Direction::northEast);
    jog("##mount-nw",nullptr,-d,-d,telescope::Direction::northWest);
    jog("##mount-se",nullptr,d,d,telescope::Direction::southEast);
    jog("##mount-sw",nullptr,-d,d,telescope::Direction::southWest);
    jog("##mount-north","N",0,-offset,telescope::Direction::north);
    jog("##mount-south","S",0,offset,telescope::Direction::south);
    jog("##mount-west","W",-offset,0,telescope::Direction::west);
    jog("##mount-east","E",offset,0,telescope::Direction::east);
    const bool live = telemetry_ && std::chrono::steady_clock::now()-displayedSample_ < std::chrono::seconds(1);
    const bool tracking = live && telemetry_->status.tracking;
    ImGui::BeginDisabled(!live);
    if (button("##mount-sync",tracking ? "Off" : "Sync",0,0,diameter*.144f) && !remoteHold_ && !commandBusy())
        setTracking(!tracking);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tracking ? (english ? "Disable tracking" : "Disattiva tracking") : (english ? "Sync and track" : "Sync e attiva tracking"));
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({available,diameter});
}

void TelescopePanel::refreshPorts() {
    try {
        ports_ = telescope::serialPorts();
        if (std::none_of(ports_.begin(),ports_.end(),[&](const auto& port) { return port.name == port_; }))
            port_ = ports_.empty() ? "" : ports_.front().name;
    } catch (const std::exception& e) {
        ports_.clear();
        port_.clear();
        status_ = e.what();
    }
}


void TelescopePanel::renderTelemetry(bool english,bool busy) {
    using namespace std::chrono_literals;
    const auto text = [english](const char* italian,const char* en) { return english ? en : italian; };
    std::string message = remoteHold_ ? text("Controllo manuale","Manual control") : status_;
    if (busy) {
        std::lock_guard lock(measurementMutex_);
        message = centeringStatus_.empty() ? text("Comando in corso…","Command in progress…") : centeringStatus_;
    }
    if (message.empty()) message = text("Pronto","Ready");
    ImGui::TextUnformatted(message.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",message.c_str());
    if (!telemetry_) {
        ImGui::TextDisabled("RA —    Dec —");
        ImGui::TextDisabled("%s",text("Stato montatura —","Mount status —"));
        ImGui::TextDisabled("%s",text("Assi 1 / 2 —","Axes 1 / 2 —"));
        return;
    }
    const auto& mount = telemetry_->status;
    const bool stale = std::chrono::steady_clock::now()-displayedSample_ > 1s;
    const auto* stage = mount.parked ? text("Parcheggiata","Parked") :
        mount.paused ? text("GoTo in pausa","GoTo paused") :
        !mount.stationary() ? text("In movimento","Moving") :
        text("Pronta","Ready");
    ImGui::Text("RA %09.4f   Dec %+08.4f",telemetry_->pointing.ra,telemetry_->pointing.dec);
    if (mount.fault != '0') ImGui::Text("%s: %c",text("Errore OnStep","OnStep fault"),mount.fault);
    else ImGui::Text("%s  |  Tracking %s",stage,stale ? "—" : mount.tracking ? "ON" : "OFF");
    if (!stale && mount.tracking && mount.fault == '0') {
        ImGui::SameLine();
        ImGui::Text("%.5f Hz",telemetry_->rates.trackingHz);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",text("Siderale OnStep: 60.16427 Hz","OnStep sidereal: 60.16427 Hz"));
    }
    ImGui::Text("A1 %+.1f  A2 %+.1f %s",telemetry_->rates.axis1StepsPerSecond,
                telemetry_->rates.axis2StepsPerSecond,text("passi/s","steps/s"));
}

void TelescopePanel::render(bool english) {
    processMeasurement();
    poll();
    if (remoteHold_ && !heldDirection_ && std::chrono::steady_clock::now() >= holdDeadline_) releaseRemoteHold();
    pollCatalog();
    {
        std::lock_guard lock(telemetryMutex_);
        telemetry_ = latestTelemetry_;
        displayedSample_ = latestSample_;
    }
    pollAuto();
    const bool opening = visible && !wasVisible_;
    wasVisible_ = visible;
    if (!visible) {
        if (heldDirection_) { heldDirection_.reset(); releaseRemoteHold(); }
        pollTelemetry();
        return;
    }
    const auto label = [english](const char* italian, const char* englishText) {
        return english ? englishText : italian;
    };
    if (opening) {
        if (!connected_ && !commandBusy()) refreshPorts();
        const auto* main = ImGui::GetMainViewport();

        ImGui::SetNextWindowPos(main->GetWorkCenter(),ImGuiCond_Always,{.5f,.5f});
    }
    ImGuiWindowClass floating;
    floating.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoTaskBarIcon;
    ImGui::SetNextWindowClass(&floating);
    ImGui::SetNextWindowSize({365, 575}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(label("Telescopio LX200###Telescope", "LX200 Telescope###Telescope"), &visible,
                     ImGuiWindowFlags_NoDocking)) {
        const bool busy = commandBusy() || remoteHold_.has_value();
        renderTelemetry(english,busy && !remoteHold_);
        ImGui::BeginDisabled(busy);
        if (!connected_) {
            const auto selected = std::find_if(ports_.begin(),ports_.end(),[&](const auto& port) { return port.name == port_; });
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##SerialPort",selected == ports_.end() ? label("Nessuna porta COM","No COM port") :
                                                                           selected->label.c_str())) {
                for (const auto& port : ports_) {
                    if (ImGui::Selectable(port.label.c_str(),port.name == port_)) port_ = port.name;
                    if (port.name == port_) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            ImGui::SetNextItemWidth(100);
            ImGui::InputInt("Baud", &baud_, 0);
            ImGui::BeginDisabled(port_.empty());
            if (ImGui::Button(label("Connetti", "Connect"))) {
                submit([this, port = port_, baud = baud_] {
                    auto link = telescope::openSerial(port, static_cast<unsigned>(baud));
                    auto mount = std::make_unique<telescope::OnStep>(*link);
                    auto product = mount->product();
                    session_ = {std::move(link), std::move(mount)};
                    return product + " / " + port;
                });
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button(label("Aggiorna porte","Refresh ports"))) refreshPorts();
        } else {
            if (ImGui::Button(label("Disconnetti", "Disconnect"))) {
                disableAuto();
                submit([this] {
                    auto old = std::move(session_);
                    old.controller->stop();
                    return std::string("COM closed");
                });
            }
        }
        ImGui::EndDisabled();

        ImGui::BeginDisabled(!connected_ || (busy && !heldDirection_));
        directionPad(english);
        ImGui::EndDisabled();

        ImGui::BeginDisabled(!connected_ || !telemetry_ || busy);
        const auto presets = telescope::temporaryGuidePresets(telemetry_ ? telemetry_->rates.gotoDegreesPerSecond : 0);
        const auto rateLabel = [&](const telescope::GuidePreset& preset) {
            char text[64];
            std::snprintf(text,sizeof(text),"R%d  ·  %.3f °/s",preset.code,preset.degreesPerSecond);
            return std::string(text);
        };
        auto selection = std::string(label("OnStep","OnStep"));
        if (telemetry_ && guidePreset_ < 0) {
            char detail[40];
            std::snprintf(detail,sizeof(detail),"  R%d",telemetry_->status.guidePreset);
            selection += detail;
        }
        for (const auto& rate : presets)
            if (rate.code == guidePreset_) selection = rateLabel(rate);
        ImGui::SetNextItemWidth(ImGui::GetFontSize()*13);
        if (ImGui::BeginCombo(label("Velocità frecce","Arrow speed"),selection.c_str())) {
            if (ImGui::Selectable(label("OnStep","OnStep"),guidePreset_ < 0)) guidePreset_ = -1;
            for (const auto& rate : presets) {
                if (ImGui::Selectable(rateLabel(rate).c_str(),guidePreset_ == rate.code)) guidePreset_ = rate.code;
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (telemetry_) ImGui::Text("OnStep R%d | GoTo %.2f °/s",telemetry_->status.guidePreset,
                                    telemetry_->rates.gotoDegreesPerSecond);
        else ImGui::TextDisabled("OnStep R— | GoTo — °/s");

        ImGui::SeparatorText(label("Puntamento","Pointing"));
        ImGui::BeginDisabled(busy || autoEnabled_);
        if (ImGui::Button(label("Catalogo...","Catalog...")))
            ImGui::OpenPopup(label("Catalogo GoTo###MountGotoCatalog","GoTo catalog###MountGotoCatalog"));
        ImGui::SameLine();
        ImGui::TextUnformatted(targetName_.empty() ? label("Scegli soggetto","Select target") : targetName_.c_str());
        catalogDialog(english);
        if (selectedTarget_) ImGui::Text("J2000  RA %.4f  Dec %+.4f",selectedTarget_->ra,selectedTarget_->dec);
        else ImGui::TextDisabled("J2000  RA —  Dec —");
        ImGui::SetNextItemWidth(100);
        ImGui::InputDouble(label("Campo Finder (°)","Finder FOV (°)"),&fieldHeight_,0,0,"%.4f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label("0 usa l’ottica della scheda Plate solve","0 uses optics from the Plate solve tab"));
        ImGui::BeginDisabled(!connected_);
        ImGui::Checkbox(label("Sensore in piano al polo","Sensor level at pole"),&levelConfirmed_);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label(
            "Conferma lato lungo parallelo al suolo al polo e camera rimasta fissa sul telescopio.",
            "Confirm long edge horizontal at the pole and camera fixed to telescope since then."));
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!connected_ || !selectedTarget_);
        const float width = (ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3;
        if (ImGui::Button("GoTo",{width,0})) gotoSelected(*selectedTarget_,targetName_,false);
        ImGui::SameLine();
        ImGui::BeginDisabled(!levelConfirmed_);
        if (ImGui::Button("Finder",{width,0})) gotoSelected(*selectedTarget_,targetName_,true);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label("Scatta, risolvi e centra il soggetto selezionato","Capture, solve and centre selected target"));
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!connected_);
        if (ImGui::Button("STOP",{width,0})) stopMount();
        ImGui::EndDisabled();
        ImGui::Separator();
        bool automatic = autoEnabled_;
        ImGui::BeginDisabled(!automatic && (busy || !levelConfirmed_));
        if (ImGui::Checkbox("Auto ASTAP",&automatic)) {
            if (!automatic) disableAuto();
            else try {
                if (!selectedTarget_) throw std::logic_error("Seleziona un soggetto");
                enableAuto(*selectedTarget_,targetName_,fieldHeight_);
            } catch (const std::exception& e) { status_ = e.what(); }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (const auto p = activeSetup()) ImGui::Text("%d min  /  %.4f°",p->checkMinutes,p->driftDegrees);
        else ImGui::TextDisabled("Impostazioni > Setup");
        if (autoEnabled_) {
            const int left = remainingSeconds();
            if (autoRunning_) ImGui::TextUnformatted(label("Controllo in corso","Checking"));
            else if (!left) ImGui::TextUnformatted(label("Attesa fotocamera","Waiting for camera"));
            else ImGui::Text("%s %02d:%02d",label("Prossimo controllo","Next check"),left/60,left%60);
        } else ImGui::TextDisabled("%s",label("Parametri in Impostazioni > Setup","Configure in Settings > Setup"));
    } else if (heldDirection_) {
        heldDirection_.reset();
        releaseRemoteHold();
    }
    ImGui::End();
    wasVisible_ = visible;
    pollTelemetry();
}

void TelescopePanel::pollTelemetry() {
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if ((visible || autoEnabled_ || now < remoteTelemetryUntil_) && !pending_.valid() && connected_ && now-lastTelemetry_ > 180ms)
        submit([] { return std::string{}; },true);
}
} // namespace astro::ui
