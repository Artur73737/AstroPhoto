#include <astro/ui/panels/telescope/TelescopePanel.hpp>
#include <astro/features/telescope/centering/MountAstrometry.hpp>

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace astro::ui {
namespace {
telescope::Direction directionOf(std::string_view direction) {
    using D = telescope::Direction;
    if (direction == "n") return D::north;
    if (direction == "s") return D::south;
    if (direction == "e") return D::east;
    if (direction == "w") return D::west;
    if (direction == "ne") return D::northEast;
    if (direction == "nw") return D::northWest;
    if (direction == "se") return D::southEast;
    if (direction == "sw") return D::southWest;
    throw std::invalid_argument("Invalid direction");
}
}
void TelescopePanel::connectMount(std::string port,unsigned baud) {
    submit([this,port = std::move(port),baud] {
        auto link = telescope::openSerial(port,baud);
        auto mount = std::make_unique<telescope::OnStep>(*link);
        const auto product = mount->product();
        session_ = {std::move(link),std::move(mount)};
        return product+" / "+port;
    });
}
void TelescopePanel::disconnectMount() {
    submit([this] {
        auto old = std::move(session_);
        old.controller->stop();
        return std::string("COM closed");
    });
}
void TelescopePanel::stopMount() {
    disableAuto();
    cancelCentering_.store(true);
    queuedCommand_ = {};
    heldDirection_.reset();
    remoteHold_.reset();
    holdToken_.clear();
    pendingRelease_.reset();
    if (pending_.valid()) stopPending_ = true;
    else if (connected_) submit([this] {
        session_.controller->stop();
        return std::string("STOP");
    });
}
void TelescopePanel::releaseRemoteHold() {
    if (!remoteHold_) return;
    const auto direction = *remoteHold_;
    remoteHold_.reset();
    holdToken_.clear();
    queuedCommand_ = {};
    if (pending_.valid()) pendingRelease_ = direction;
    else if (connected_) submit([this,direction] {
        session_.controller->stopManual(direction);
        return std::string("Guide stopped");
    });
}
void TelescopePanel::moveMount(telescope::Direction direction,int preset) {
    submit([this,direction,preset] {
        if (preset < 0) session_.controller->jog(direction);
        else session_.controller->jogAtPreset(direction,preset);
        return std::string("250 ms");
    });
}
void TelescopePanel::setTracking(bool enabled) {
    disableAuto();
    submit([this,enabled] {
        session_.controller->setTracking(enabled);
        return std::string(enabled ? "Tracking ON" : "Tracking OFF");
    });
}

void TelescopePanel::syncCurrent() {
    submit([this] {
        auto& mount = *session_.controller;
        mount.sync(mount.position());
        return std::string("Sync OK");
    });
}

std::string TelescopePanel::remoteControl(std::string_view request) {
    using J = nlohmann::json;
    using namespace std::chrono_literals;
    const auto args = J::parse(request);
    const auto action = args.at("action").get<std::string>();
    remoteTelemetryUntil_ = std::chrono::steady_clock::now()+2s;
    poll();
    pollCatalog();
    if (action == "state" || action == "ports") {
        if (action == "ports") refreshPorts();
        auto ports = J::array();
        for (const auto& port : ports_) ports.push_back({{"id",port.name},{"label",port.label}});
        std::string progress;
        {
            std::lock_guard lock(measurementMutex_);
            progress = centeringStatus_;
        }
        J result{{"connected",connected_},{"busy",commandBusy() || remoteHold_.has_value()},{"ports",ports},{"port",port_},{"baud",baud_},
                 {"message",status_},{"phase",progress},{"target",targetName_}};
        result["level_confirmed"] = levelConfirmed_;
        result["auto_center"] = autoEnabled_;
        result["auto_running"] = autoRunning_;
        result["next_seconds"] = remainingSeconds();
        std::lock_guard lock(telemetryMutex_);
        if (latestTelemetry_) {
            const auto& data = *latestTelemetry_;
            const auto& state = data.status;
            J presets = J::array();
            for (const auto& preset : telescope::temporaryGuidePresets(data.rates.gotoDegreesPerSecond))
                presets.push_back({{"code",preset.code},{"deg_s",preset.degreesPerSecond}});
            result["telemetry"] = {{"ra",data.pointing.ra},{"dec",data.pointing.dec},{"tracking",state.tracking},{"tracking_hz",data.rates.trackingHz},
                {"moving",!state.stationary()},{"parked",state.parked},{"paused",state.paused},
                {"stale",std::chrono::steady_clock::now()-latestSample_ > 1s},{"fault",std::string(1,state.fault)},
                {"preset",state.guidePreset},{"pulse",data.rates.pulseSidereal},{"goto_deg_s",data.rates.gotoDegreesPerSecond},
                {"axis1_steps_s",data.rates.axis1StepsPerSecond},{"axis2_steps_s",data.rates.axis2StepsPerSecond},
                {"presets",presets}};
        }
        return result.dump();
    }
    if (action == "catalog") {
        if (!catalogError_.empty()) throw std::runtime_error(catalogError_);
        loadCatalog();
        if (!catalog_) return J{{"loading",true}}.dump();
        const auto query = args.value("query",std::string{});
        const auto filter = args.value("filter",std::string("all"));
        if (query.size() > 128 || (filter != "all" && filter != "deep" && filter != "stars"))
            throw std::invalid_argument("Invalid catalog query");
        auto matches = catalog_->find(query,filter != "deep",filter != "stars");
        const auto offset = args.value("offset",std::size_t{});
        auto rows = J::array();
        for (auto i = offset; i < matches.size() && i-offset < 60; ++i) {
            const auto& target = catalog_->objects()[matches[i]];
            J row{{"id",target.id},{"name",target.name},{"aliases",target.aliases},{"type",target.type}};
            if (target.position) {
                row["ra"] = target.position->ra;
                row["dec"] = target.position->dec;
            }
            rows.push_back(std::move(row));
        }
        return J{{"items",rows},{"total",matches.size()},{"next",std::min(matches.size(),offset+60)}}.dump();
    }
    if (action == "release") {
        if (!holdToken_.empty() && args.at("token").get<std::string>() == holdToken_) releaseRemoteHold();
        return J{{"accepted",true}}.dump();
    }
    if (action == "hold") {
        const auto token = args.at("token").get<std::string>();
        if (token.empty() || token.size() > 80) throw std::invalid_argument("Invalid hold token");
        if (remoteHold_ && !heldDirection_ && std::chrono::steady_clock::now() >= holdDeadline_) releaseRemoteHold();
        if (remoteHold_ && token == holdToken_) {
            holdDeadline_ = std::chrono::steady_clock::now()+700ms;
            return J{{"accepted",true}}.dump();
        }
        if (!args.value("begin",false) || remoteHold_ || !connected_ || commandBusy() || pendingRelease_)
            return J{{"accepted",false}}.dump();
        const auto direction = directionOf(args.at("direction").get<std::string>());
        const auto preset = args.value("preset",-1);
        if (preset != -1 && (preset < 3 || preset > 9)) throw std::invalid_argument("Invalid speed preset");
        disableAuto();
        remoteHold_ = direction;
        holdToken_ = token;
        holdDeadline_ = std::chrono::steady_clock::now()+700ms;
        submit([this,direction,preset] {
            session_.controller->startManual(direction,preset);
            return std::string("Manual slew");
        });
        return J{{"accepted",true}}.dump();
    }
    if (action == "level") {
        if (inUse() || !connected_) throw std::logic_error("Mount not available");
        levelConfirmed_ = args.at("enabled").get<bool>();
        return J{{"accepted",true}}.dump();
    }
    if (action == "auto_center") {
        if (!args.at("enabled").get<bool>()) disableAuto();
        else enableAuto({args.at("ra").get<double>(),args.at("dec").get<double>()},
                        args.value("name",std::string("J2000")),args.value("fov",0.));
        return J{{"accepted",true}}.dump();
    }
    if (action == "stop") {
        stopMount();
    } else {
        if (remoteHold_) throw std::logic_error("Release the direction control first");
        if (commandBusy()) {
            if (action == "jog") return J{{"accepted",false},{"busy",true}}.dump();
            throw std::logic_error("Mount command in progress");
        }
        if (action == "connect") {
            if (connected_) throw std::logic_error("OnStep is already connected");
            const auto port = args.at("port").get<std::string>();
            const auto baud = args.value("baud",9600u);
            refreshPorts();
            if (std::none_of(ports_.begin(),ports_.end(),[&](const auto& device) { return device.name == port; }))
                throw std::invalid_argument("The selected COM port is unavailable");
            port_ = port;
            baud_ = static_cast<int>(baud);
            connectMount(port,baud);
        } else {
            if (!connected_) throw std::logic_error("Connect OnStep first");
            disableAuto();
            if (action == "disconnect") disconnectMount();
            else if (action == "tracking") setTracking(args.at("enabled").get<bool>());
            else if (action == "jog") {
                const auto direction = args.at("direction").get<std::string>();
                const auto preset = args.value("preset",-1);
                if (preset != -1 && (preset < 3 || preset > 9)) throw std::invalid_argument("Invalid speed preset");
                moveMount(directionOf(direction),preset);
            } else if (action == "sync" && !args.contains("ra") && !args.contains("dec")) syncCurrent();
            else if (action == "goto" || action == "finder" || action == "sync") {
                const telescope::Equatorial target{args.at("ra").get<double>(),args.at("dec").get<double>()};
                if (!(target.ra >= 0 && target.ra < 360 && target.dec >= -90 && target.dec <= 90))
                    throw std::invalid_argument("Invalid J2000 coordinates");
                if (action == "sync") submit([this,target,site = setupSite()] {
                    auto& mount = *session_.controller;
                    mount.sync(telescope::nativePointing(target,mount.reference(site),
                        std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now())));
                    return std::string("Sync OK");
                });
                else {
                    const bool finder = action == "finder" || args.value("center",false);
                    fieldHeight_ = args.value("fov",0.);
                    if (!(fieldHeight_ >= 0 && fieldHeight_ < 90)) throw std::invalid_argument("Invalid camera FOV");
                    const auto name = args.value("name",std::string("J2000"));
                    if (name.size() > 160) throw std::invalid_argument("Target name is too long");
                    if (!gotoSelected(target,name,finder)) throw std::runtime_error(status_);
                }
            } else throw std::invalid_argument("Unknown telescope action");
        }
    }
    return J{{"accepted",true}}.dump();
}
} // namespace astro::ui
