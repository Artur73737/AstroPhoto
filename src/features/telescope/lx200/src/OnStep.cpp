#include <astro/features/telescope/lx200/OnStep.hpp>
#include <astro/features/telescope/centering/Centering.hpp>

#include <cmath>
#include <charconv>
#include <cstdio>
#include <regex>
#include <stdexcept>
#include <algorithm>
#include <thread>

namespace astro::telescope {
namespace {
double angle(const std::ssub_match& major, const std::ssub_match& minutes, const std::ssub_match& seconds,
             int maximum, bool inclusive) {
    const auto decimal = [](const std::string& value) {
        double number = 0, scale = 1;
        bool fractional = false;
        for (char ch : value) {
            if (ch == '.') fractional = true;
            else if (fractional) { scale *= .1; number += (ch - '0') * scale; }
            else number = number * 10 + (ch - '0');
        }
        return number;
    };
    const double m = decimal(minutes.str()), s = decimal(seconds.str());
    const double result = decimal(major.str()) + m / 60 + s / 3600;
    if (m >= 60 || s >= 60 || result > maximum || (!inclusive && result == maximum))
        throw std::invalid_argument("Angle out of range");
    return result;
}

std::string rejection(char code) {
    switch (code) {
        case '1': return "below horizon";
        case '2': return "overhead limit";
        case '3': return "controller standby";
        case '4': return "parked or parking";
        case '5': return "already moving";
        case '6': return "outside limits";
        case '7': return "hardware fault";
        case '8': return "motion in progress";
        default: return "controller rejected request";
    }
}
double numeric(std::string_view value) {
    if (value.starts_with('+')) value.remove_prefix(1);
    double number{};
    const auto [end, error] = std::from_chars(value.data(), value.data()+value.size(), number);
    if (error != std::errc{} || end != value.data()+value.size() || !std::isfinite(number))
        throw std::runtime_error("Invalid numeric OnStep reply");
    return number;
}

} // namespace

std::optional<Equatorial> parsePosition(std::string_view ra, std::string_view dec) {
    static const std::regex hours(R"(([0-9]{2}):([0-9]{2}(?:\.[0-9]+)?)(?::([0-9]{2}(?:\.[0-9]+)?))?)");
    static const std::regex degrees(R"(([+-])([0-9]{2})[*:]([0-9]{2})(?::([0-9]{2}(?:\.[0-9]+)?))?)");
    const std::string r(ra), d(dec);
    std::smatch a, b;
    if (!std::regex_match(r, a, hours) || !std::regex_match(d, b, degrees)) return {};
    if (a[3].matched && a[2].str().find('.') != std::string::npos) return {};
    try {
        return Equatorial{15 * angle(a[1], a[2], a[3], 24, false),
                          (b[1].str() == "-" ? -1 : 1) * angle(b[2], b[3], b[4], 90, true)};
    } catch (const std::invalid_argument&) {
        return {};
    }
}

OnStep::OnStep(Link& link) : link_(link), product_(request(":GVP#", true)) {
    if (product_.find("On-Step") == std::string::npos && product_.find("OnStep") == std::string::npos)
        throw std::runtime_error("Serial device did not identify itself as OnStep");
}

void OnStep::send(std::string_view command) {
    if (!valid_) throw std::runtime_error("Serial session lost. Reconnect before sending commands.");
    try {
        link_.write(command);
    } catch (...) {
        valid_ = false;
        throw;
    }
}

std::string OnStep::request(std::string_view command, bool framed) {
    send(command);
    try {
        std::string reply;
        do {
            const char ch = link_.read();
            if (framed && ch == '#') return reply;
            reply += ch;
        } while (framed && reply.size() < 128);
        if (!framed) return reply;
        throw std::runtime_error("OnStep reply exceeds frame limit");
    } catch (...) {
        valid_ = false;
        throw;
    }
}

Frame OnStep::frame() {
    const auto code = request(":GXEE#", false).front();
    if (code < '0' || code > '3') throw std::runtime_error("Unknown OnStep coordinate frame");
    return static_cast<Frame>(code - '0');
}

MountReference OnStep::reference(std::optional<ObservingSite> site) {
    using namespace std::chrono;
    MountReference result;
    result.frame = frame();
    if (site) {
        result.latitude = site->latitude;
        result.longitude = site->longitude;
        result.elevation = site->elevation;
    } else if (result.frame != Frame::j2000) {
        throw std::logic_error("Seleziona un profilo in Impostazioni > Setup / Select a site in Settings > Setup");
    }
    if (request(":GX89#", false) != "0") throw std::runtime_error("OnStep clock is not ready");
    const auto date = request(":GX81#", true);
    const auto time = request(":GX80#", true);
    if (date != request(":GX81#", true)) throw std::runtime_error("OnStep UT1 date changed; retry");
    static const std::regex datePattern(R"(([0-9]{2})/([0-9]{2})/([0-9]{2}))");
    static const std::regex timePattern(R"(([0-9]{2}):([0-9]{2}):([0-9]{2}))");
    std::smatch d, t;
    if (!std::regex_match(date, d, datePattern) || !std::regex_match(time, t, timePattern))
        throw std::runtime_error("Invalid OnStep UT1 date/time");
    const year_month_day day{year{2000+std::stoi(d[3])}, month{static_cast<unsigned>(std::stoi(d[1]))},
                             std::chrono::day{static_cast<unsigned>(std::stoi(d[2]))}};
    if (!day.ok()) throw std::runtime_error("Invalid OnStep UT1 calendar date");
    result.ut1 = sys_days(day) + seconds(std::lround(3600 * angle(t[1],t[2],t[3],24,false)));
    return result;
}

Equatorial OnStep::position() {
    return readPosition(":GRH#", ":GDH#");
}

Equatorial OnStep::targetPosition() {
    return readPosition(":GrH#", ":GdH#");
}

Equatorial OnStep::readPosition(std::string_view raCommand, std::string_view decCommand) {
    const auto ra = request(raCommand, true);
    const auto dec = request(decCommand, true);
    if (const auto position = parsePosition(ra, dec)) return *position;
    throw std::runtime_error("Invalid OnStep equatorial position");
}

bool OnStep::moving() {
    const auto reply = request(":D#", true);
    if (reply.empty()) return false;
    if (reply == "\x7f") return true;
    throw std::runtime_error("Unexpected OnStep motion status");
}

MountStatus OnStep::status() {
    const auto reply = request(":GU#", true);
    if (reply.size() < 5 || reply.find_first_of("EKAL") == std::string::npos ||
        reply.find_first_of("pPIF") == std::string::npos)
        throw std::runtime_error("Invalid OnStep status reply");
    const auto has = [&](char flag) { return reply.find(flag) != std::string::npos; };
    return {!has('n'), !has('N'), has('G') || has('g'), has('P'), has('I'), has('h'), has('w'),
            has('F') ? 'F' : reply.back(), reply[reply.size() - 2] - '0', has('E') || has('K')};
}

MotorRates OnStep::motorRates() {
    return {numeric(request(":GX90#",true)), numeric(request(":GX97#",true)),
            numeric(request(":GXF3#",true)), numeric(request(":GXF4#",true)), numeric(request(":GT#",true))};
}

std::vector<GuidePreset> temporaryGuidePresets(double gotoDegreesPerSecond) {
    if (!std::isfinite(gotoDegreesPerSecond) || gotoDegreesPerSecond <= 0) return {};
    const auto half = gotoDegreesPerSecond / 2;
    return {{3,2./240}, {4,std::min(4./240,half)}, {5,std::min(8./240,half)},
            {6,std::min(20./240,half)}, {7,std::min(48./240,half)}, {8,half}, {9,gotoDegreesPerSecond}};
}

bool OnStep::readyForExposure() {
    const auto current = status();
    if (current.parked || current.parking || current.homing || current.paused)
        throw std::runtime_error("OnStep is parked, homing, or paused during a flip");
    if (current.fault != '0') throw std::runtime_error("OnStep reports mount fault " + std::string(1,current.fault));
    return current.stationary();
}

void OnStep::requireMotionReady() {
    if (!readyForExposure()) throw std::runtime_error("Wait for the current telescope motion");
}

void OnStep::setTarget(Equatorial p) {
    if (!std::isfinite(p.ra) || !std::isfinite(p.dec) || p.ra < 0 || p.ra >= 360 || std::abs(p.dec) > 90)
        throw std::invalid_argument("Invalid target RA/Dec");
    const long ra = std::lround(p.ra * 2400) % 864000;
    const long dec = std::lround(std::abs(p.dec) * 36000);
    char command[32];
    std::snprintf(command, sizeof(command), ":Sr%02ld:%02ld:%02ld.%ld#", ra / 36000, ra / 600 % 60,
                  ra / 10 % 60, ra % 10);
    if (request(command, false) != "1") throw std::runtime_error("OnStep rejected target RA");
    std::snprintf(command, sizeof(command), ":Sd%c%02ld*%02ld:%02ld.%ld#", std::signbit(p.dec) ? '-' : '+',
                  dec / 36000, dec / 600 % 60, dec / 10 % 60, dec % 10);
    if (request(command, false) != "1") throw std::runtime_error("OnStep rejected target Dec");
    if (separationDegrees(targetPosition(),p) > .001)
        throw std::runtime_error("OnStep target readback does not match the requested coordinates");
}

void OnStep::gotoTarget(Equatorial target) {
    requireMotionReady();
    setTarget(target);
    const char code = request(":MS#", false).front();
    if (code != '0') throw std::runtime_error("OnStep GoTo: " + rejection(code));
}

void OnStep::requireAlignmentIdle() {
    // During the native alignment workflow CM adds a star. Keep that workflow external.
    const auto alignment = request(":A?#", true);
    if (alignment.size() != 3 || alignment.find_first_not_of("0123456789:") != std::string::npos ||
        (alignment[2] > '0' && alignment[1] <= alignment[2]))
        throw std::runtime_error("Finish the native OnStep alignment before syncing");
}

void OnStep::setTracking(bool enabled) {
    const auto before = status();
    if (before.tracking == enabled) return;
    if (enabled) {
        if (!before.stationary() || before.parked || before.paused || before.fault != '0')
            throw std::runtime_error("OnStep is not ready for tracking");
        sync(position());
        if (status().tracking) return;
    }
    if (request(enabled ? ":Te#" : ":Td#",false) != "1")
        throw std::runtime_error("OnStep rejected tracking change");
    if (status().tracking != enabled) throw std::runtime_error("Tracking not confirmed by OnStep");
}

void OnStep::sync(Equatorial solved) {
    requireAlignmentIdle();
    requireMotionReady();
    setTarget(solved);
    const auto reply = request(":CM#", true);
    if (reply == "N/A") {
        if (separationDegrees(position(),solved) > .03)
            throw std::runtime_error("OnStep accepted Sync but the reported pointing does not match");
        return;
    }
    if (reply.size() == 2 && reply[0] == 'E') throw std::runtime_error("OnStep Sync: " + rejection(reply[1]));
    throw std::runtime_error("Unrecognized OnStep Sync response");
}

namespace {
std::string_view axes(Direction direction) {
    switch (direction) {
        case Direction::north: return "n";
        case Direction::south: return "s";
        case Direction::east: return "e";
        case Direction::west: return "w";
        case Direction::northEast: return "ne";
        case Direction::northWest: return "nw";
        case Direction::southEast: return "se";
        case Direction::southWest: return "sw";
    }
    throw std::invalid_argument("Invalid guide direction");
}
}

void OnStep::jog(Direction direction) { pulse(direction,250); }

void OnStep::pulse(Direction direction,int milliseconds) {
    if (milliseconds < 1 || milliseconds > 4000) throw std::invalid_argument("Invalid pulse duration");
    requireMotionReady();
    const auto commands = axes(direction);
    try {
        for (auto axis : commands) {
            if (request(std::string(":MG")+axis+std::to_string(milliseconds)+"#",false) != "1")
                throw std::runtime_error("OnStep rejected guide pulse");
        }
    } catch (...) {
        if (commands.size()>1) { try { stop(); } catch (...) {} }
        throw;
    }
}

void OnStep::selectTemporaryRate(int preset) {
    if (preset < 3 || preset > 9) throw std::invalid_argument("Invalid temporary guide rate");
    send(":R"+std::to_string(preset)+"#");
    if (status().guidePreset != preset) throw std::runtime_error("OnStep did not select the requested guide speed");
}

void OnStep::startManual(Direction direction,int preset) {
    // R0..R2 can save the pulse rate to nonvolatile memory on OnStepX.
    if (preset != -1 && (preset < 3 || preset > 9))
        throw std::invalid_argument("Invalid temporary OnStep guide preset");
    const auto current = status();
    if (current.parked || current.paused || current.fault != '0' || !current.stationary())
        throw std::runtime_error("OnStep is not ready for manual motion");
    if (preset >= 0 && temporaryGuidePresets(numeric(request(":GX97#",true))).empty())
        throw std::runtime_error("OnStep did not report a valid motor slew limit");
    if (preset >= 0 && current.guidePreset != preset) selectTemporaryRate(preset);
    const auto commands = axes(direction);
    try {
        for (char axis : commands) send(std::string{':','M',axis,'#'});
    } catch (...) {
        try { stop(); } catch (...) {}
        throw;
    }
}

void OnStep::stopManual(Direction direction) {
    try {
        for (char axis : axes(direction)) link_.write(std::string{':','Q',axis,'#'});
    } catch (...) {
        try { stop(); } catch (...) {}
        throw;
    }
}

void OnStep::jogAtPreset(Direction direction, int preset) {
    using namespace std::chrono_literals;
    if (preset < 3) throw std::invalid_argument("Invalid temporary OnStep guide preset");
    try {
        startManual(direction,preset);
    } catch (const std::system_error&) {
        try { stopManual(direction); } catch (...) {}
        throw;
    }
    try {
        std::this_thread::sleep_for(250ms);
        stopManual(direction);
    } catch (...) {
        try { stopManual(direction); } catch (...) {}
        throw;
    }
}

void OnStep::stop() {
    // Still try an unframed abort when reply framing has been lost.
    link_.write(":Q#");
}
} // namespace astro::telescope
