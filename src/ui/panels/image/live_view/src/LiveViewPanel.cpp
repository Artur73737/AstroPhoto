#include <astro/ui/workspace/MainWindow.hpp>
#include <astro/ui/widgets/forms/Widgets.hpp>
#include <astro/ui/widgets/reticle/Reticle.hpp>
#include <astro/ui/widgets/analysis/AnalysisOverlay.hpp>
#include <cstdio>
#include <imgui_internal.h>
#ifdef ASTRO_WITH_ZWO
#include <astro/features/true_north/workspace/ZwoWorkspace.hpp>
#endif
namespace astro::ui {
using namespace widgets;
void MainWindow::liveView(const Snapshot& s, Preview live, Preview captured, Preview stack) {
    const bool asi = s.cameraModule.id == "zwo_asi";
    if (asi) viewLive_ = true;
    if (!asi && !viewZwo_ && s.lastCapture.revision != seenCapture_) {
        seenCapture_ = s.lastCapture.revision;
        captureImageView_.reset();
        viewLive_ = false;
    }

    // Camera events and MCP can switch views independently of mouse input.
    enum Mode { Shot, Stream, Stack, North };
    const Mode requested = viewZwo_ ? North : viewStack_ ? Stack : viewLive_ ? Stream : Shot;
    auto* storage = ImGui::GetStateStorage();
    const auto key = ImGui::GetID("Last image mode");
    const bool sync = storage->GetInt(key, -1) != requested;
    Mode selected = requested;
    if (ImGui::BeginTabBar("Image modes", ImGuiTabBarFlags_FittingPolicyScroll)) {
        auto tab = [&](const char* title, Mode mode) {
            const auto flags = sync && requested == mode ? ImGuiTabItemFlags_SetSelected : 0;
            const auto id = std::string(title) + "###mode" + std::to_string(mode);
            if (ImGui::BeginTabItem(id.c_str(), nullptr, flags)) {
                if (!sync) selected = mode;
                ImGui::EndTabItem();
            }
        };
        if (!asi) tab(tr("Scatto corrente"), Shot);
        tab(asi ? (config_.language == "en" ? "Sensor stream" : "Flusso sensore") : "Live View", Stream);
        tab("Live stacking", Stack);
#ifdef ASTRO_WITH_ZWO
        tab("Plate solve / True North", North);
#endif
        ImGui::EndTabBar();
    }
    storage->SetInt(key, selected);
    if (selected != requested) {
        viewZwo_ = selected == North;
        viewStack_ = selected == Stack;
        viewLive_ = asi || selected == Stream;
        if (selected == Stream) seenCapture_ = s.lastCapture.revision;
    }
#ifdef ASTRO_WITH_ZWO
    if (viewZwo_) {
        bindNorthCamera(mailbox_, config_);
        zwoNorthWorkspace();
        return;
    }
#endif
    if (viewStack_) {
        displayedFps_.reset();
        const auto available = ImGui::GetContentRegionAvail();
        const bool narrow = available.x < em(50);
        const float controlsWidth = std::min(em(25), available.x * .32f);
        const float previewHeight = narrow ? std::max(em(12), available.y * .6f) : available.y;
        auto controls = [&] {
            ImGui::BeginChild(
                "Stack controls",
                {narrow ? 0 : controlsWidth, narrow ? std::max(em(6), ImGui::GetContentRegionAvail().y) : available.y},
                ImGuiChildFlags_Borders);
            stackControls(s);
            ImGui::Separator();
            stackLevels(s);
            ImGui::EndChild();
        };
        const float width = narrow ? 0.f : available.x - controlsWidth - ImGui::GetStyle().ItemSpacing.x;
        ImGui::BeginChild("Preview", {width, previewHeight}, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const auto pos = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
        if (s.stack.preview && stack.texture && stack.width > 0 && stack.height > 0) {
            float scale = std::min(size.x / stack.width, size.y / stack.height);
            ImVec2 imageSize{stack.width * scale, stack.height * scale};
            ImGui::SetCursorScreenPos({pos.x + (size.x - imageSize.x) / 2, pos.y + (size.y - imageSize.y) / 2});
            ImGui::Image(static_cast<ImTextureID>(stack.texture), imageSize);
        } else {
            ImGui::TextWrapped("%s", config_.language == "en"
                                         ? "The accumulated RAW image appears here after the first accepted frame."
                                         : "L'immagine RAW accumulata appare qui dopo il primo frame accettato.");
        }
        auto& draw = *ImGui::GetWindowDrawList();
        char count[150];
        if (s.stack.target)
            std::snprintf(count, sizeof(count), "%d / %d frames | %d shots\n%d rejected | %.1f s integrated",
                          s.stack.accepted, s.stack.target, s.stack.captured, s.stack.rejected,
                          s.stack.integratedSeconds);
        else
            std::snprintf(count, sizeof(count), "%d frames | %d shots | %.0f s\n%d rejected | %.1f s integrated",
                          s.stack.accepted, s.stack.captured, s.stack.elapsedSeconds, s.stack.rejected,
                          s.stack.integratedSeconds);
        const auto label = ImGui::CalcTextSize(count);
        ImVec2 at{pos.x + 6, pos.y + size.y - label.y - 6};
        draw.AddRectFilled({at.x - 4, at.y - 3}, {at.x + label.x + 4, at.y + label.y + 3}, IM_COL32(0, 0, 0, 210), 4);
        draw.AddText(at, IM_COL32_WHITE, count);
        ImGui::EndChild();
        if (!narrow) ImGui::SameLine();
        controls();
        return;
    }
    if (!viewLive_ && !captured.status.empty())
        ImGui::TextWrapped("%s", translatedMessage(captured.status).c_str());
    const auto p = viewLive_ ? live : captured;
    if (!viewLive_ || !s.connected || !s.liveView || !p.texture) displayedFps_.reset();
    const double fps =
        viewLive_ && s.connected && s.liveView && p.texture ? displayedFps_.update(p.revision, ImGui::GetTime()) : 0;
    const auto available = ImGui::GetContentRegionAvail();
    const bool stacked = available.x < em(50);
    const float sidebar = std::min(em(25), std::max(em(14), available.x * .32f));
    const float previewHeight = stacked ? std::max(em(8), available.y * .55f) : std::max(em(6), available.y);
    ImGui::BeginChild(
        "Preview",
        {stacked ? 0 : std::max(em(4), available.x - sidebar - ImGui::GetStyle().ItemSpacing.x), previewHeight},
        ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    auto pos = ImGui::GetCursorScreenPos();
    auto size = ImGui::GetContentRegionAvail();
    if ((!viewLive_ || s.liveView) && p.texture && p.width > 0 && p.height > 0) {
        float scale = std::min(size.x / static_cast<float>(p.width), size.y / static_cast<float>(p.height));
        ImVec2 imageSize{p.width * scale, p.height * scale};
        ImVec2 origin{pos.x + (size.x - imageSize.x) * 0.5f, pos.y + (size.y - imageSize.y) * 0.5f};
        ImGui::SetCursorScreenPos(origin);
        auto& viewport = viewLive_ ? liveImageView_ : captureImageView_;
        if (viewLive_ &&
            (zoomImageWidth_ != p.width || zoomImageHeight_ != p.height || zoomSdkRatio_ != s.frame.zoom)) {
            viewport.reset();
            zoomImageWidth_ = p.width;
            zoomImageHeight_ = p.height;
            zoomSdkRatio_ = s.frame.zoom;
        }
        const auto mousePosition = ImGui::GetIO().MousePos;
        const bool inImage = mousePosition.x >= origin.x && mousePosition.y >= origin.y &&
                             mousePosition.x < origin.x + imageSize.x && mousePosition.y < origin.y + imageSize.y;
        if (inImage) {
            ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGui::GetID("image-wheel"));
            const float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0 && ImGui::GetIO().KeyShift && viewLive_ && selectFocus_ && focusTarget_.enabled && !active(s)) {
                const float percent = focusTarget_.previewPercent(p.width, p.height);
                const float resized = std::clamp(percent + wheel * 2.f, 1.f, 100.f);
                if (resized != percent) {
                    focusTarget_.areaPercent = resized;
                    ++focusTarget_.revision;
                }
            } else if (wheel != 0)
                viewport.wheel(ImGui::GetIO().MouseWheel, (mousePosition.x - origin.x) / imageSize.x,
                               (mousePosition.y - origin.y) / imageSize.y);
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
                viewport.pan(ImGui::GetIO().MouseDelta.x / imageSize.x, ImGui::GetIO().MouseDelta.y / imageSize.y);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !selectFocus_ && !autoFocusPoint_ && !selectRoi_)
                viewport.reset();
        }
        const ImVec2 uv0{float(viewport.left()), float(viewport.top())},
            uv1{float(viewport.left() + viewport.span()), float(viewport.top() + viewport.span())};
        ImGui::Image(static_cast<ImTextureID>(p.texture), imageSize, uv0, uv1);
        const ImVec2 fullSize{imageSize.x / float(viewport.span()), imageSize.y / float(viewport.span())};
        const ImVec2 fullOrigin{origin.x - uv0.x * fullSize.x, origin.y - uv0.y * fullSize.y};
        const auto histSize = histogramSize(imageSize);
        const ImVec2 histOrigin{origin.x + imageSize.x - histSize.x - 4, origin.y + 4};
        const auto mouse = ImGui::GetIO().MousePos;
        const bool onHistogram = showHistogram_ && mouse.x >= histOrigin.x && mouse.y >= histOrigin.y &&
                                 mouse.x <= histOrigin.x + histSize.x && mouse.y <= histOrigin.y + histSize.y;
        const double pointerU =
            std::clamp(viewport.left() + (mouse.x - origin.x) / imageSize.x * viewport.span(), 0., 1.);
        const double pointerV =
            std::clamp(viewport.top() + (mouse.y - origin.y) / imageSize.y * viewport.span(), 0., 1.);
        if (viewLive_ && selectRoi_ && s.capture && !active(s)) {
            if (inImage && !onHistogram && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                roiDragging_ = true;
                roiStartU_ = pointerU;
                roiStartV_ = pointerV;
            }
            if (roiDragging_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                auto current = s.capture->value;
                zwoCaptureDraft_ = current;
                zwoCaptureDraft_.width = std::max(8, int(std::abs(pointerU - roiStartU_) * current.width) / 8 * 8);
                zwoCaptureDraft_.height = std::max(2, int(std::abs(pointerV - roiStartV_) * current.height) / 2 * 2);
                zwoCaptureDraft_.x = current.x + int(std::min(pointerU, roiStartU_) * current.width);
                zwoCaptureDraft_.y = current.y + int(std::min(pointerV, roiStartV_) * current.height);
                zwoCaptureDraft_.x = std::min(zwoCaptureDraft_.x, current.x + current.width - zwoCaptureDraft_.width);
                zwoCaptureDraft_.y = std::min(zwoCaptureDraft_.y, current.y + current.height - zwoCaptureDraft_.height);
                zwoCaptureDirty_ = true;
                roiDragging_ = false;
            }
        }
        if (viewLive_ && !selectRoi_ && (selectFocus_ || autoFocusPoint_) && !active(s) && ImGui::IsItemHovered() &&
            !onHistogram && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            focusTarget_.enabled = true;
            focusTarget_.u = float(pointerU);
            focusTarget_.v = float(pointerV);
            ++focusTarget_.revision;
            focusResizing_ = selectFocus_;
            if (autoFocusPoint_ && canDriveFocus(s) && s.frame.zoom == 1) {
                Command c;
                c.action = Action::StartPointFocus;
                c.pointU = focusTarget_.u;
                c.pointV = focusTarget_.v;
                mailbox_.send(std::move(c));
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !viewLive_ || !selectFocus_ || active(s))
            focusResizing_ = false;
        if (focusResizing_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const auto radius = std::max(std::abs(pointerU - focusTarget_.u), std::abs(pointerV - focusTarget_.v));
            const float percent = std::clamp(float(200 * radius), 1.f, 100.f);
            if (percent != focusTarget_.areaPercent) {
                focusTarget_.areaPercent = percent;
                ++focusTarget_.revision;
            }
        }
        auto& draw = *ImGui::GetWindowDrawList();
        draw.PushClipRect(origin, {origin.x + imageSize.x, origin.y + imageSize.y}, true);
        if (roiDragging_) {
            const ImVec2 start{fullOrigin.x + float(roiStartU_) * fullSize.x,
                               fullOrigin.y + float(roiStartV_) * fullSize.y};
            draw.AddRect({std::min(start.x, mouse.x), std::min(start.y, mouse.y)},
                         {std::max(start.x, mouse.x), std::max(start.y, mouse.y)}, IM_COL32(255, 215, 70, 255), 0, 0,
                         2);
        }
        if (viewport.zoom > 1) {
            char text[40];
            std::snprintf(text, sizeof(text), "%.0f%% | middle: pan", viewport.zoom * 100);
            draw.AddText({origin.x + 6, origin.y + imageSize.y - 20}, IM_COL32_WHITE, text);
        }
        if (viewLive_) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.1f FPS", fps);
            const ImVec2 at{origin.x + 6, origin.y + 6}, label = ImGui::CalcTextSize(text);
            draw.AddRectFilled({at.x - 4, at.y - 2}, {at.x + label.x + 4, at.y + label.y + 2}, IM_COL32(0, 0, 0, 185),
                               3);
            draw.AddText(at, IM_COL32(235, 240, 245, 255), text);
        }
        if (config_.crosshairEnabled)
            drawReticle(*ImGui::GetWindowDrawList(), fullOrigin, fullSize, config_.crosshairShape);
        if (showHistogram_ && p.histogram) drawHistogram(draw, histOrigin, histSize, *p.histogram);
        if (viewLive_ && selectFocus_) {
            if (focusTarget_.enabled)
                drawFocusReading(draw, fullOrigin, fullSize, p.width, p.height, p.focus, focusTarget_,
                                 config_.focusPeaking);
            else
                draw.AddText({origin.x + 6, origin.y + ImGui::GetTextLineHeight() + 12}, IM_COL32(255, 205, 85, 255),
                             tr("Clicca il punto da mettere a fuoco"));
        }
        if (viewLive_ && autoFocusPoint_) {
            const auto& af = s.pointAutofocus;
            const auto color = af.phase == PointAfPhase::Complete ? IM_COL32(90, 240, 140, 255)
                               : af.phase == PointAfPhase::Failed ? IM_COL32(255, 150, 80, 255)
                                                                  : IM_COL32(255, 215, 90, 255);
            if (af.phase != PointAfPhase::Idle) {
                const ImVec2 center{fullOrigin.x + float(af.u) * fullSize.x, fullOrigin.y + float(af.v) * fullSize.y};
                draw.AddRect({center.x - fullSize.x * .1f, center.y - fullSize.y * .1f},
                             {center.x + fullSize.x * .1f, center.y + fullSize.y * .1f}, color, 3, 0, 2);
            }
            draw.AddText({origin.x + 6, origin.y + ImGui::GetTextLineHeight() + 12}, color,
                         af.detail.empty() ? tr("Tocca Live View 1x: AF della camera, OK solo dopo conferma.")
                                           : translatedMessage(af.detail).c_str());
        }
        draw.PopClipRect();
    } else {
        const char* title = viewLive_ ? (s.liveView ? tr("In attesa del frame") : tr("Live View inattivo"))
                                      : tr("Nessuno scatto visualizzato");
        const char* detail =
            viewLive_ ? tr("Avvia Live per la messa a fuoco") : tr("L'ultima foto scaricata appare qui");
        float y = pos.y + std::max(0.0f, (size.y - em(3)) * 0.5f);
        ImGui::SetCursorScreenPos({pos.x + std::max(0.0f, (size.x - ImGui::CalcTextSize(title).x) * 0.5f), y});
        ImGui::TextDisabled("%s", title);
        ImGui::SetCursorScreenPos(
            {pos.x + std::max(0.0f, (size.x - ImGui::CalcTextSize(detail).x) * 0.5f), y + em(1.5f)});
        ImGui::TextDisabled("%s", detail);
    }
    ImGui::EndChild();
    if (!stacked) ImGui::SameLine();
    if (pendingFocusScroll_ >= 0) {
        ImGui::SetNextWindowScroll({-1, pendingFocusScroll_});
        pendingFocusScroll_ = -1;
    }
    ImGui::BeginChild("Focus controls",
                      {0, stacked ? std::max(em(6), ImGui::GetContentRegionAvail().y) : std::max(em(6), available.y)},
                      ImGuiChildFlags_Borders);
    if (viewLive_) {
        if (asi) {
            ImGui::TextWrapped("%s", s.recording.active
                ? (config_.language == "en" ? "Sensor stream | saving" : "Flusso sensore | salvataggio")
                : (config_.language == "en" ? "Sensor stream | preview only" : "Flusso sensore | solo anteprima"));
        } else {
            ImGui::BeginDisabled(!s.connected || active(s));
            if (ImGui::Button(s.liveView ? tr("Ferma Live") : tr("Avvia Live"), {-1, 0}))
                send(Action::LiveView, !s.liveView);
            ImGui::EndDisabled();
        }
        if (form("Live resolution", 9)) {
            field(config_.language == "en" ? "Resolution" : "Risoluzione");
            const auto label = config_.liveViewMaxEdge ? std::to_string(config_.liveViewMaxEdge) + " px" : "Native";
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##resolution", label.c_str())) {
                for (int edge : {0, 640, 1024, 1600, 2048}) {
                    const auto name = edge ? std::to_string(edge) + " px" : "Native";
                    if (ImGui::Selectable(name.c_str(), config_.liveViewMaxEdge == edge))
                        config_.liveViewMaxEdge = edge;
                }
                ImGui::EndCombo();
            }
            ImGui::EndTable();
        }
        if (!asi) {
            ImGui::BeginDisabled(active(s));
            ImGui::Checkbox("Turbo Live Stream", &config_.turboLiveStream);
            ImGui::EndDisabled();
            help(tr("Massima frequenza disponibile. Qualita, peaking e istogrammi invariati; maggiore uso di rete e CPU."));
        }
        ImGui::Separator();
    }
    focusControls(s);
    focusScroll_ = ImGui::GetScrollY();
    ImGui::EndChild();
}
}  // namespace astro::ui
