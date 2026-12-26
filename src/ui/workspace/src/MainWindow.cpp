#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <astro/ui/workspace/MainWindow.hpp>
#include <astro/ui/version/BuildVersion.hpp>
#include <astro/ui/widgets/forms/Widgets.hpp>
#include <imgui_internal.h>
#include <cmath>
#include <optional>
#include <qrcodegen.hpp>
namespace astro::ui {
using namespace widgets;
namespace {
void pairingQr(const RemoteStatus& remote) {
    if (!remote.token.empty() && !remote.addresses.empty()) {
        ImGui::Text("QR | %d s", remote.pairingSeconds);
        static int addressIndex = 0;
        if (addressIndex >= static_cast<int>(remote.addresses.size())) addressIndex = 0;
        if (ImGui::BeginCombo(tr("Indirizzo rete"), remote.addresses[addressIndex].c_str())) {
            for (int i = 0; i < static_cast<int>(remote.addresses.size()); ++i)
                if (ImGui::Selectable(remote.addresses[i].c_str(), addressIndex == i)) addressIndex = i;
            ImGui::EndCombo();
        }
        const std::string payload = "astrophoto-pair:1|" + remote.addresses[addressIndex] + "|" + remote.token;
        static std::string cached;
        static std::optional<qrcodegen::QrCode> qr;
        if (payload != cached) {
            qr = qrcodegen::QrCode::encodeText(payload.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            cached = payload;
        }
        const int modules = qr->getSize();
        const float cell = std::max(3.f, std::floor(ImGui::GetFontSize() * 23 / (modules + 8)));
        const float edge = (modules + 8) * cell;
        const auto pos = ImGui::GetCursorScreenPos();
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(pos, {pos.x + edge, pos.y + edge}, IM_COL32_WHITE);
        for (int y = 0; y < modules; ++y)
            for (int x = 0; x < modules; ++x)
                if (qr->getModule(x, y))
                    draw->AddRectFilled({pos.x + (x + 4) * cell, pos.y + (y + 4) * cell},
                                        {pos.x + (x + 5) * cell, pos.y + (y + 5) * cell}, IM_COL32_BLACK);
        ImGui::Dummy({edge, edge});
    } else
        ImGui::TextUnformatted(tr("QR scaduto o utilizzato"));
}
constexpr const char* connectionTitle = "Connessione###Connection";
constexpr const char* cameraTitle = "Fotocamera###Camera";
constexpr const char* liveTitle = "Immagine###LiveView";
constexpr const char* sequenceTitle = "Sequenze###Sequence";
constexpr const char* outputTitle = "File e sessione###Output";
constexpr const char* logTitle = "Registro###Log";
}  // namespace
void applyTheme(bool light, bool night) {
    auto& s = ImGui::GetStyle();
    s = ImGuiStyle{};
    if (light && !night)
        ImGui::StyleColorsLight();
    else
        ImGui::StyleColorsDark();
    s.WindowPadding = {4, 4};
    s.FramePadding = {4, 1};
    s.ItemSpacing = {5, 2};
    s.ItemInnerSpacing = {3, 2};
    s.CellPadding = {3, 1};
    s.ScrollbarSize = 11;
    s.DockingSeparatorSize = 2;
    // Neutral, dark palette is converted to red by the final GPU display pass,
    // including hard-coded overlay colours and image textures.
    if (night)
        for (auto& color : s.Colors) {
            const float value = .299f * color.x + .587f * color.y + .114f * color.z;
            color.x = color.y = color.z = value;
        }
}
MainWindow::MainWindow(Mailbox& m, Config c, bool loaded) : mailbox_(m), config_(std::move(c)) {
    resetLayout_ = !loaded;
    if (ImGui::FindWindowSettingsByID(ImHashStr("###LiveStack"))) {
        ImGui::ClearWindowSettings("###LiveStack");
        resetLayout_ = true;
    }
    auto utf8 = config_.outputDirectory.u8string();
    output_ = {utf8.begin(), utf8.end()};
    if (!config_.sequence.empty()) selectedRow_ = 0;
}
void MainWindow::send(Action action, std::uint32_t value) {
    Command c;
    c.action = action;
    c.value = value;
    if (action == Action::Connect) c.config = config_;
    mailbox_.send(std::move(c));
}
Config MainWindow::controlConfig() const {
    auto c = config_;
    if (zwoCaptureDirty_) c.zwo = zwoCaptureDraft_;
    c.outputDirectory = pathFromUtf8(output_);
    return c;
}
void MainWindow::controlConfig(const Config& c) {
    validate(c);
    if (!(c.zwo == config_.zwo)) {
        zwoCaptureDraft_ = c.zwo;
        zwoCaptureDirty_ = true;
    }
    config_ = c;
    mailbox_.setLogLanguage(c.language);
    setLanguage(c.language);
    auto utf8 = c.outputDirectory.u8string();
    output_ = {utf8.begin(), utf8.end()};
    if (selectedRow_ >= static_cast<int>(c.sequence.size())) selectedRow_ = c.sequence.empty() ? -1 : 0;
    error_.clear();
}
ControlState MainWindow::controlState() const {
    return {viewLive_,    showHistogram_,
            selectFocus_, autoScroll_,
            focusStep_,   selectedRow_,
            logLevel_,    filter_,
            error_,       {showConnection_, showSettings_, showLive_, showSequence_, showOutput_, showLog_},
            focusTarget_, sections_,
            focusScroll_, autoFocusPoint_,
            viewStack_,   viewZwo_};
}
void MainWindow::controlState(const ControlState& s) {
    for (const auto& [id, open] : s.sections) {
        (void)open;
        if (!sections_.contains(id)) throw std::invalid_argument("Unknown UI section: " + id);
    }
    if (!std::isfinite(s.focusScroll) || s.focusScroll < 0) throw std::invalid_argument("Invalid focus panel scroll");
    if (s.focusStep < 1 || s.focusStep > 3 || s.logLevel < 0 || s.logLevel > 3 || s.selectedRow < -1 ||
        s.selectedRow >= static_cast<int>(config_.sequence.size()) || !std::isfinite(s.target.u) ||
        !std::isfinite(s.target.v) || s.target.u < 0 || s.target.u > 1 || s.target.v < 0 || s.target.v > 1)
        throw std::invalid_argument("Invalid UI control state");
    // A view change requested over MCP must reveal the requested image too.
    if (s.panels != controlState().panels) openWorkspace(Workspace::Studio);
    if (workspace_ != Workspace::Studio &&
        (s.viewStack != viewStack_ || s.viewZwo != viewZwo_ || s.viewLive != viewLive_))
        openWorkspace(s.viewZwo ? Workspace::North : s.viewStack ? Workspace::Stack : Workspace::Capture);
    viewLive_ = s.viewLive;
    showHistogram_ = s.histogram;
    selectFocus_ = s.selectFocus;
    autoScroll_ = s.autoScroll;
    focusStep_ = s.focusStep;
    selectedRow_ = s.selectedRow;
    logLevel_ = s.logLevel;
    filter_ = s.logFilter;
    focusTarget_ = s.target;
    showConnection_ = s.panels[0];
    showSettings_ = s.panels[1];
    showLive_ = s.panels[2];
    showSequence_ = s.panels[3];
    showOutput_ = s.panels[4];
    showLog_ = s.panels[5];
    autoFocusPoint_ = s.autoFocusPoint;
    viewStack_ = s.viewStack;
    viewZwo_ = s.viewZwo;
    sections_ = s.sections;
    if (s.focusScroll != focusScroll_) pendingFocusScroll_ = s.focusScroll;
}
bool MainWindow::section(const char* id, const char* title, bool defaultOpen, bool tree) {
    if (auto it = sections_.find(id); it != sections_.end()) ImGui::SetNextItemOpen(it->second, ImGuiCond_Always);
    const bool open = tree ? ImGui::TreeNode(title)
                           : ImGui::CollapsingHeader(title, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    sections_[id] = open;
    return open;
}
void MainWindow::save() {
    try {
        config_.outputDirectory = pathFromUtf8(output_);
        validate(config_);
        Command c;
        c.action = Action::SaveConfig;
        c.config = config_;
        mailbox_.send(std::move(c));
        error_.clear();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}
void MainWindow::start(const Snapshot& s) {
    try {
        config_.outputDirectory = pathFromUtf8(output_);
        validate(config_);
        Command c;
        c.action = Action::Start;
        c.config = config_;
        if (s.capture)
            for (auto& item : c.config.sequence) {
                item.bulb = false;
                std::erase_if(item.settings, [](const auto& setting) {
                    return setting.first != Property::Gain && setting.first != Property::ExposureMicroseconds;
                });
            }
        for (auto& item : c.config.sequence)
            for (const auto& p : s.properties)
                if ((p.id == Property::Iso || p.id == Property::Aperture || p.id == Property::Shutter) &&
                    !item.settings.contains(p.id))
                    item.settings[p.id] = p.value;
        mailbox_.send(std::move(c));
        error_.clear();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}
void MainWindow::single(const Snapshot& s) {
    try {
        config_.outputDirectory = pathFromUtf8(output_);
        Command command;
        command.action = Action::CaptureSingle;
        command.config = config_;
        command.config.sequence.clear();
        if (s.capture) {
            command.config.singleCapture.bulb = false;
            std::erase_if(command.config.singleCapture.settings, [](const auto& setting) {
                return setting.first != Property::Gain && setting.first != Property::ExposureMicroseconds;
            });
        }
        validate(command.config);
        for (const auto& p : s.properties)
            if (p.id == Property::Iso || p.id == Property::Aperture || p.id == Property::Shutter)
                command.config.singleCapture.settings[p.id] = p.value;
        mailbox_.send(std::move(command));
        viewLive_ = false;
        viewStack_ = false;
        showLive_ = true;
        error_.clear();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}
void MainWindow::openWorkspace(Workspace page) {
    workspace_ = page;
    selectWorkspace_ = true;
    imageOnly_ = inspectorHidden_ = false;
    if (page == Workspace::Studio) return;
    if (page == Workspace::Session || page == Workspace::Log) return;
    viewStack_ = page == Workspace::Stack;
    viewZwo_ = page == Workspace::North;
    if (page == Workspace::Focus) viewLive_ = true;
}

void MainWindow::navigation(const Snapshot& s) {
    const bool en = config_.language == "en";
    const bool zwo = s.cameraModule.id == "zwo_asi";
    const char* names[]{en ? "Capture" : "Scatto",
                        "Focus",
                        "Live Stack",
                        zwo ? "ZWO Capture" : tr("Sequenza"),
                        "Plate Solve",
                        tr("Sessione"),
                        tr("Registro"),
                        "Studio"};
    const bool canExpand = workspace_ != Workspace::Session && workspace_ != Workspace::Log && !viewZwo_;
    if (!ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
        if (canExpand && ImGui::IsKeyPressed(ImGuiKey_F11, false)) imageOnly_ = !imageOnly_;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) imageOnly_ = false;
    }
    if (imageOnly_) {
        selectWorkspace_ = true;
        return;
    }
    if (ImGui::BeginTabBar("##workspace", ImGuiTabBarFlags_FittingPolicyScroll)) {
        const auto requested = workspace_;
        const bool sync = std::exchange(selectWorkspace_, false);
        for (int i = 0; i < IM_ARRAYSIZE(names); ++i) {
            const auto page = Workspace(i);
#ifndef ASTRO_WITH_ZWO
            if (page == Workspace::North) continue;
#endif
            const auto title = std::string(names[i]) + "###page" + std::to_string(i);
            if (ImGui::BeginTabItem(title.c_str(), nullptr,
                                    sync && requested == page ? ImGuiTabItemFlags_SetSelected : 0)) {
                if (!sync && page != workspace_) openWorkspace(page);
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
}

void MainWindow::workspaceBody(const Snapshot& s, Preview live, Preview captured, Preview stacked) {
    const bool wide = ImGui::GetContentRegionAvail().x >= em(54);
    const bool camera = workspace_ == Workspace::Capture;
    const bool sequencePage = workspace_ == Workspace::Sequence;
    const bool session = workspace_ == Workspace::Session;
    if (workspace_ == Workspace::Log) {
        ImGui::BeginChild("##activity", {}, ImGuiChildFlags_Borders);
        logs(s);
        ImGui::EndChild();
        return;
    }
    if ((camera || sequencePage || session) && !imageOnly_ && (!inspectorHidden_ || session)) {
        const float width = em(sequencePage ? 32.f : 21.f);
        if (wide)
            ImGui::SetNextWindowSizeConstraints({em(18), 0}, {ImGui::GetContentRegionAvail().x * .62f, FLT_MAX});
        else
            ImGui::SetNextWindowSizeConstraints({0, em(5)},
                                                {FLT_MAX, std::max(em(5), ImGui::GetContentRegionAvail().y * .65f)});
        ImGui::BeginChild(wide ? (sequencePage ? "##plan" : "##inspector") : "##compact",
                          wide ? ImVec2(width, 0) : ImVec2(0, ImGui::GetContentRegionAvail().y * .43f),
                          ImGuiChildFlags_Borders | (wide ? ImGuiChildFlags_ResizeX : ImGuiChildFlags_ResizeY));
        if (camera || session) {
            if (session || !s.connected) {
                ImGui::SeparatorText(tr("Connessione"));
                connection(s);
            } else if (ImGui::CollapsingHeader(tr("Connessione"))) {
                connection(s);
            }
            if (camera) {
                ImGui::SeparatorText(tr("Fotocamera"));
                settings(s);
            }
        } else {
            if (s.cameraModule.id == "zwo_asi") {
                ImGui::SeparatorText("ZWO Capture");
                zwoRecording(s);
            } else {
                ImGui::SeparatorText(tr("Sequenze"));
                sequence(s);
            }
        }
        ImGui::EndChild();
        if (wide) ImGui::SameLine();
    }
    ImGui::BeginChild("##workbench", {}, session ? ImGuiChildFlags_Borders : 0);
    if (session) {
        ImGui::SeparatorText(tr("File e sessione"));
        output(s);

    } else {
        liveView(s, live, captured, stacked);
    }
    ImGui::EndChild();
}
void MainWindow::render(const Snapshot& s, Preview preview, float monitorScale, Preview captured, DesktopArea desktop,
                        Preview stacked) {
    if (recordingCommand_) {
        if (auto result = mailbox_.result(recordingCommand_); result && result->finished) {
            if (!result->error.empty()) error_ = result->error;
            recordingCommand_ = 0;
        }
    }
    setLanguage(config_.language);
    mailbox_.setLogLanguage(config_.language);
    const int processed = s.stack.accepted + s.stack.rejected;
    if (s.stack.directory != stackDirectory_ || processed < lastProcessed_) {
        stackDirectory_ = s.stack.directory;
        stackImageView_.reset();
        qualityHistory_.clear();
        hadStackPreview_ = false;
        lastProcessed_ = 0;
    }
    if (processed > lastProcessed_) {
        lastProcessed_ = processed;
        if (s.stack.hfd > 0) {
            if (qualityHistory_.size() == 120) qualityHistory_.erase(qualityHistory_.begin());
            qualityHistory_.push_back(float(s.stack.hfd));
        }
    }
    if ((workspace_ == Workspace::North && !viewZwo_) || (workspace_ == Workspace::Stack && !viewStack_))
        openWorkspace(Workspace::Capture);
    const bool running = active(s);
    const bool zwo = s.cameraModule.id == "zwo_asi";
    if (s.connected && (!previousConnected_ || previousZwo_ != zwo)) {
        showSequence_ = true;
        revealSequenceFrames_ = 3;
        if (automaticLayout_) resetLayout_ = true;
    }
    previousConnected_ = s.connected;
    previousZwo_ = zwo;
    (void)desktop;  // All panels use client coordinates, never desktop positions.
    auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin(ToolbarTitle, nullptr,
                 ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus);
    ImGui::PopStyleVar(2);
    if (ImGui::BeginMenuBar()) {
        const bool compactMenu = viewport->WorkSize.x < ImGui::GetFontSize() * 50;
        if (!compactMenu || ImGui::BeginMenu("Menu")) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem(tr("Salva piano"), "Ctrl+S")) save();
                ImGui::Separator();
                if (ImGui::MenuItem(tr("Esci"))) exitRequested_ = true;
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(tr("Fotocamera"))) {
                if (!zwo && ImGui::MenuItem(tr("Scatto singolo"), nullptr, false, s.connected && !running))
                    single(s);
                if (ImGui::MenuItem(s.connected ? tr("Disconnetti") : tr("Connetti"), nullptr, false,
                                    s.backendAvailable && !running))
                    send(s.connected ? Action::Disconnect : Action::Connect);
                if (ImGui::MenuItem(tr("Aggiorna proprieta"), nullptr, false, s.connected && !running))
                    send(Action::Refresh);
                if (!zwo && ImGui::MenuItem("Live View", nullptr, s.liveView, s.connected && !running))
                    send(Action::LiveView, !s.liveView);
                ImGui::EndMenu();
            }
            if (zwo && ImGui::BeginMenu(config_.language == "en" ? "Capture" : "Acquisizione")) {
                if (ImGui::MenuItem(config_.language == "en" ? "Start capture" : "Avvia acquisizione", nullptr, false,
                                    !running && s.connected))
                    startRecording();
                if (ImGui::MenuItem("Stop", nullptr, false, s.recording.active)) send(Action::StopFrameRecording);
                ImGui::EndMenu();
            }
            if (!zwo && ImGui::BeginMenu(tr("Sequenza"))) {
                if (ImGui::MenuItem(config_.language == "en" ? "Open sequence editor" : "Apri editor sequenze")) {
                    if (workspace_ != Workspace::Studio) openWorkspace(Workspace::Sequence);
                    showSequence_ = true;
                    revealSequenceFrames_ = 3;
                }
                ImGui::Separator();
                if (ImGui::MenuItem(tr("Avvia"), nullptr, false, s.connected && !running && !config_.sequence.empty()))
                    start(s);
                if (ImGui::MenuItem(tr("Pausa"), nullptr, false, s.progress.state == SequenceState::Running))
                    send(Action::Pause);
                if (ImGui::MenuItem(tr("Riprendi"), nullptr, false, s.progress.state == SequenceState::Paused))
                    send(Action::Resume);
                if (ImGui::MenuItem("Stop", nullptr, false, running)) send(Action::Stop);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(tr("Finestre"))) {
                if (ImGui::MenuItem("Studio", nullptr, workspace_ == Workspace::Studio))
                    openWorkspace(Workspace::Studio);
                ImGui::Separator();
                const auto before = controlState().panels;
                ImGui::MenuItem(tr("Connessione"), nullptr, &showConnection_);
                ImGui::MenuItem(tr("Fotocamera"), nullptr, &showSettings_);
                ImGui::MenuItem("Live View", nullptr, &showLive_);
                ImGui::MenuItem(zwo ? "ZWO Capture" : tr("Sequenze"), nullptr, &showSequence_);
                ImGui::MenuItem(tr("File e sessione"), nullptr, &showOutput_);
                ImGui::MenuItem(tr("Registro"), nullptr, &showLog_);
                if (before != controlState().panels) openWorkspace(Workspace::Studio);
                ImGui::Separator();
                if (ImGui::MenuItem(tr("Layout automatico"), nullptr, automaticLayout_)) {
                    openWorkspace(Workspace::Studio);
                    automaticLayout(true);
                }
                if (ImGui::MenuItem(tr("Layout personalizzato"), nullptr, !automaticLayout_)) {
                    openWorkspace(Workspace::Studio);
                    automaticLayout(false);
                }
                ImGui::TextWrapped(
                    "%s",
                    tr("Trascina le schede e i separatori. Il layout personalizzato viene salvato automaticamente."));
                if (ImGui::MenuItem(tr("Ripristina disposizione"))) {
                    openWorkspace(Workspace::Studio);
                    resetLayout_ = true;
                    showConnection_ = showSettings_ = showLive_ = showSequence_ = showOutput_ = showLog_ = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(tr("Impostazioni"))) {
                if (ImGui::BeginMenu("MCP")) {
                    ImGui::TextWrapped("%s", mcpStatus_.c_str());
                    if (ImGui::Button(config_.language == "en" ? "Copy endpoint" : "Copia endpoint"))
                        ImGui::SetClipboardText(mcpStatus_.c_str());
                    ImGui::TextWrapped("%s",
                                       config_.language == "en"
                                           ? "If Windows reserves the configured port, a free loopback port is saved "
                                             "in MCP/settings.json. Update your MCP client URL to match."
                                           : "Se Windows riserva la porta configurata, una porta locale libera viene "
                                             "salvata in MCP/settings.json. Aggiorna l'URL nel client MCP.");
                    ImGui::EndMenu();
                }
                if (ImGui::BeginMenu("Android / WebSocket")) {
                    ImGui::TextUnformatted(remote_.host.c_str());
                    ImGui::BeginDisabled(remote_.running || remote_.busy);
                    ImGui::SetNextItemWidth(120);
                    if (ImGui::InputInt(tr("Porta"), &remotePort_)) remotePortEdited_ = true;
                    if (ImGui::Button(tr("Avvia server WS")) && remotePort_ >= 1024 && remotePort_ <= 65535)
                        remoteAction_ = 1;
                    ImGui::EndDisabled();
                    ImGui::BeginDisabled(!remote_.running || remote_.busy);
                    if (ImGui::Button(tr("Ferma server WS"))) remoteAction_ = 2;
                    if (ImGui::Button(tr("Nuovo QR (disconnette i dispositivi)"))) remoteAction_ = 3;
                    ImGui::EndDisabled();
                    for (const auto& address : remote_.addresses) {
                        ImGui::TextUnformatted(address.c_str());
                        ImGui::SameLine();
                        ImGui::PushID(address.c_str());
                        if (ImGui::SmallButton(tr("Copia"))) ImGui::SetClipboardText(address.c_str());
                        ImGui::PopID();
                    }
                    if (remote_.running) {
                        pairingQr(remote_);
                        ImGui::Checkbox(tr("Mostra chiave di abbinamento"), &showRemoteKey_);
                        if (showRemoteKey_) ImGui::TextUnformatted(remote_.token.c_str());
                        if (ImGui::Button(tr("Copia chiave"))) ImGui::SetClipboardText(remote_.token.c_str());
                        ImGui::TextWrapped("%s", tr("Solo rete locale fidata. Traffico autenticato e cifrato."));
                    }
                    for (const auto& peer : remote_.peers)
                        ImGui::BulletText("%s (%s)", peer.name.c_str(), peer.address.c_str());
                    if (!remote_.error.empty()) ImGui::TextWrapped("%s", remote_.error.c_str());
                    ImGui::EndMenu();
                }
                if (ImGui::BeginMenu(tr("Lingua"))) {
                    if (ImGui::MenuItem("Italiano", nullptr, config_.language == "it")) {
                        config_.language = "it";
                        setLanguage(config_.language);
                        mailbox_.setLogLanguage(config_.language);
                    }
                    if (ImGui::MenuItem("English", nullptr, config_.language == "en")) {
                        config_.language = "en";
                        setLanguage(config_.language);
                        mailbox_.setLogLanguage(config_.language);
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem(tr("Tema Dark"), nullptr, !config_.lightTheme && !config_.nightTheme)) {
                    config_.lightTheme = false;
                    config_.nightTheme = false;
                }
                if (ImGui::MenuItem(tr("Tema Light"), nullptr, config_.lightTheme)) {
                    config_.lightTheme = true;
                    config_.nightTheme = false;
                }
                if (ImGui::MenuItem(config_.language == "en" ? "Night theme (red)" : "Tema Notte (rosso)", nullptr,
                                    config_.nightTheme)) {
                    config_.lightTheme = false;
                    config_.nightTheme = true;
                }
                ImGui::Text(tr("DPI monitor: %.0f%%"), monitorScale * 100);
                ImGui::Separator();
                for (float scale : {0.75f, 0.85f, 1.0f, 1.15f, 1.25f, 1.5f}) {
                    char title[48];
                    std::snprintf(title, sizeof(title), tr("Scala UI %.0f%%%s"), scale * 100,
                                  scale == 1 ? tr(" (automatica)") : "");
                    if (ImGui::MenuItem(title, nullptr, config_.uiScale == scale)) config_.uiScale = scale;
                }
                ImGui::Separator();
                ImGui::Text("AstroPhoto %s", ApplicationVersion);
                if (ImGui::MenuItem("Check for updates")) updateCheckRequested_ = true;
                ImGui::Separator();
                if (ImGui::MenuItem(tr("Salva preferenze"))) save();
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(tr("Esci"))) exitRequested_ = true;
            if (compactMenu) ImGui::EndMenu();
        }
        if (imageOnly_) {
            if (ImGui::MenuItem("Esc")) imageOnly_ = false;
        } else if (workspace_ == Workspace::Capture || workspace_ == Workspace::Sequence ||
                   workspace_ == Workspace::Focus || workspace_ == Workspace::Stack) {
            if (ImGui::MenuItem(config_.language == "en" ? "Controls" : "Controlli", nullptr, !inspectorHidden_))
                inspectorHidden_ = !inspectorHidden_;
            if (ImGui::MenuItem("F11")) imageOnly_ = true;
            ImGui::SetItemTooltip("%s", config_.language == "en" ? "Image only" : "Solo immagine");
        }
        if (ImGui::GetContentRegionAvail().x > em(16)) {
            ImGui::Separator();
            ImGui::TextDisabled("%s", s.connected ? s.model.c_str() : tr("Disconnessa"));
            if (s.stack.active) {
                char progress[80];
                std::snprintf(progress, sizeof(progress), "Stack %d/%d  %.1fs", s.stack.accepted, s.stack.captured,
                              s.stack.integratedSeconds);
                if (ImGui::MenuItem(progress)) openWorkspace(Workspace::Stack);
            } else if (s.recording.active) {
                if (ImGui::MenuItem("REC")) openWorkspace(Workspace::Sequence);
            } else if (s.progress.total) {
                ImGui::Text("%s %llu/%llu", tr(stateName(s.progress.state).c_str()),
                            static_cast<unsigned long long>(s.progress.completed),
                            static_cast<unsigned long long>(s.progress.total));
            }
        }
        ImGui::EndMenuBar();
    }
    if (!error_.empty() && workspace_ != Workspace::Studio) {
        if (ImGui::SmallButton("x##error")) error_.clear();
        ImGui::SameLine();
        ImGui::TextWrapped("%s", error_.c_str());
    }
    navigation(s);
    const auto dockId = ImGui::GetID("AstroPhotoWorkspace");
    const bool studio = workspace_ == Workspace::Studio && !imageOnly_;
    if (!studio) {
        ImGui::DockSpace(dockId, {0, 0}, ImGuiDockNodeFlags_KeepAliveOnly);
        workspaceBody(s, preview, captured, stacked);
    } else {
        const auto size = ImGui::GetContentRegionAvail();
        const auto pos = ImGui::GetCursorScreenPos();
        const auto kind = workspaceLayout(size.x, size.y, ImGui::GetFontSize());
        auto* root = ImGui::DockBuilderGetNode(dockId);
        // KeepAliveOnly can create an empty root before Studio has ever been opened.
        if (!root || resetLayout_ ||
            (automaticLayout_ && (kind != layoutKind_ || (!root->IsSplitNode() && kind != WorkspaceLayout::Compact)))) {
            ImGui::DockBuilderRemoveNode(dockId);
            ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodePos(dockId, pos);
            ImGui::DockBuilderSetNodeSize(dockId, size);
            ImGuiID center = dockId;
            panelDocks_.fill(dockId);
            if (kind == WorkspaceLayout::Wide) {
                const auto bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, .20f, nullptr, &center);
                const auto left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, .20f, nullptr, &center);
                const auto right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, .27f, nullptr, &center);
                ImGuiID camera = left;
                const auto connection = ImGui::DockBuilderSplitNode(camera, ImGuiDir_Up, .30f, nullptr, &camera);
                ImGuiID sequence = right;
                const auto output = ImGui::DockBuilderSplitNode(sequence, ImGuiDir_Down, .36f, nullptr, &sequence);
                panelDocks_ = {connection, camera, center, sequence, output, bottom};
            } else if (kind == WorkspaceLayout::Medium) {
                const auto left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, .27f, nullptr, &center);
                auto bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, .30f, nullptr, &center);
                if (!zwo) {
                    const auto log = ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Right, .33f, nullptr, &bottom);
                    panelDocks_ = {left, left, center, bottom, left, log};
                } else
                    panelDocks_ = {left, left, center, bottom, left, bottom};
            } else if (!zwo) {
                const auto sequence = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, .35f, nullptr, &center);
                panelDocks_ = {center, center, center, sequence, center, center};
            }
            const char* titles[]{connectionTitle, cameraTitle, liveTitle, sequenceTitle, outputTitle, logTitle};
            for (int i = 0; i < 6; ++i)
                ImGui::DockBuilderDockWindow(titles[i], panelDocks_[i]);
            ImGui::DockBuilderFinish(dockId);
            selectDefaultTabs_ = 3;  // Tab bars populate over the first docking frames.
        }
        layoutKind_ = kind;
        ImGui::DockSpace(dockId, {0, 0});
    }
    ImGui::End();
    if (openPairing_) {
        ImGui::OpenPopup("Android pairing###RemotePairing");
        openPairing_ = false;
    }
    ImGui::SetNextWindowSize({420, 0}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Android pairing###RemotePairing", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!remote_.peers.empty()) ImGui::CloseCurrentPopup();
        ImGui::TextWrapped("%s", tr("Scansiona il QR con AstroPhoto Remote"));
        pairingQr(remote_);
        if (!remote_.peers.empty())
            ImGui::Text("%s: %s", tr("Dispositivo collegato"), remote_.peers.back().name.c_str());
        if (ImGui::Button(tr("Chiudi"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (openUpdatePopup_) {
        ImGui::OpenPopup("Software update###UpdateCheck");
        openUpdatePopup_ = false;
    }
    ImGui::SetNextWindowSize({480, 0}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Software update###UpdateCheck", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (updateNotice_.failed) {
            ImGui::TextUnformatted("Update check failed. Please try again later.");
            if (!updateNotice_.error.empty()) ImGui::TextWrapped("%s", updateNotice_.error.c_str());
        } else if (updateNotice_.available) {
            ImGui::Text("AstroPhoto %s is available.", updateNotice_.latestVersion.c_str());
            ImGui::Text("You are using %s.", updateNotice_.currentVersion.c_str());
            if (!updateNotice_.notes.empty()) {
                ImGui::Spacing();
                ImGui::TextUnformatted("Release notes");
                ImGui::BeginChild("##UpdateNotes", {0, 120}, ImGuiChildFlags_Borders);
                ImGui::TextWrapped("%s", updateNotice_.notes.c_str());
                ImGui::EndChild();
            }
            ImGui::Spacing();
            if (ImGui::Button("Open release page")) {
                const std::wstring url(updateNotice_.releaseUrl.begin(), updateNotice_.releaseUrl.end());
                ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Later")) ImGui::CloseCurrentPopup();
            ImGui::SameLine();
            if (ImGui::Button("Skip this version")) {
                config_.skippedUpdateVersion = updateNotice_.latestVersion;
                save();
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::Text("AstroPhoto %s is the latest version.", ApplicationVersion);
            if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S)) save();
    if (!studio) return;
    auto window = [&](const char* title, bool& visible, int slot, auto draw) {
        if (!visible) return;
        auto* existing = ImGui::FindWindowByName(title);
        // A detached panel stays inside the one native window while dragging,
        // then returns to the workspace if dropped outside a docking target.
        if (existing && !existing->DockId && !ImGui::GetIO().MouseDown[0]) {
            auto* target = ImGui::DockBuilderGetCentralNode(dockId);
            ImGui::SetNextWindowDockID(target ? target->ID : dockId, ImGuiCond_Always);
        } else
            ImGui::SetNextWindowDockID(panelDocks_[slot - 1] ? panelDocks_[slot - 1] : dockId, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints({32, 32}, viewport->WorkSize);
        if (ImGui::Begin(tr(title), &visible)) draw();
        ImGui::End();
    };
    window(connectionTitle, showConnection_, 1, [&] { connection(s); });
    window(cameraTitle, showSettings_, 2, [&] { settings(s); });
    window(liveTitle, showLive_, 3, [&] { liveView(s, preview, captured, stacked); });
    window(zwo ? "ZWO Capture###Sequence" : sequenceTitle, showSequence_, 4, [&] {
        if (zwo)
            zwoRecording(s);
        else
            sequence(s);
    });
    window(outputTitle, showOutput_, 5, [&] { output(s); });
    window(logTitle, showLog_, 6, [&] { logs(s); });
    if (selectDefaultTabs_ > 0) {
        for (const auto* title : {cameraTitle, sequenceTitle, liveTitle})
            if (auto* w = ImGui::FindWindowByName(title); w && w->DockNode && w->DockNode->TabBar)
                w->DockNode->TabBar->NextSelectedTabId = w->TabId;
        if (showLive_) ImGui::SetWindowFocus(liveTitle);
        --selectDefaultTabs_;
    }
    if (revealSequenceFrames_ > 0 && showSequence_) {
        if (auto* w = ImGui::FindWindowByName(sequenceTitle); w && w->DockNode && w->DockNode->TabBar)
            w->DockNode->TabBar->NextSelectedTabId = w->TabId;
        ImGui::SetWindowFocus(sequenceTitle);
        --revealSequenceFrames_;
    }
    resetLayout_ = false;
}
}  // namespace astro::ui
