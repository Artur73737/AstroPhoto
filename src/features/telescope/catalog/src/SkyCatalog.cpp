#include <astro/features/telescope/catalog/SkyCatalog.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace astro::telescope {
namespace {
std::string key(std::string_view text) {
    std::string result;
    for (unsigned char ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a'-'A';
        if (ch != ' ' && ch != '\t' && ch != '-') result += static_cast<char>(ch);
    }
    return result;
}

double coordinate(std::string_view value) {
    double number{};
    const auto [end,error] = std::from_chars(value.data(),value.data()+value.size(),number);
    if (error != std::errc{} || end != value.data()+value.size() || !std::isfinite(number))
        throw std::runtime_error("Invalid GoTo catalog coordinate");
    return number;
}
} // namespace

SkyCatalog::SkyCatalog(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Catalogo GoTo assente / GoTo catalog missing");
    for (std::string line; std::getline(input,line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::array<std::string_view,6> cols{};
        std::string_view fields(line);
        for (auto& col : cols) {
            const auto delim = fields.find('\t');
            col = fields.substr(0,delim);
            fields.remove_prefix(delim == std::string_view::npos ? fields.size() : delim+1);
        }
        if (cols[0].empty() || cols[3].empty()) throw std::runtime_error("Invalid GoTo catalog record");
        SkyObject record{std::string(cols[0]),std::string(cols[1]),std::string(cols[2]),std::string(cols[3]),{}};
        if (!cols[4].empty() && !cols[5].empty()) {
            record.position = Equatorial{coordinate(cols[4]),coordinate(cols[5])};
            if (record.position->ra < 0 || record.position->ra >= 360 || std::abs(record.position->dec) > 90)
                throw std::runtime_error("Out-of-range GoTo catalog coordinate");
        }
        keys_.push_back(key(record.id+"|"+record.name+"|"+record.aliases));
        objects_.push_back(std::move(record));
    }
    if (objects_.empty()) throw std::runtime_error("Empty GoTo catalog");
}

std::vector<std::size_t> SkyCatalog::find(std::string_view text, bool stars, bool deepSky) const {
    const auto query = key(text);
    std::vector<std::size_t> exact, partial;
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        const auto& object = objects_[i];
        if ((object.type == "Star" ? !stars : !deepSky) || keys_[i].find(query) == std::string::npos) continue;
        bool full = false;
        if (!query.empty()) {
            auto pos = keys_[i].find(query);
            while (pos != std::string::npos) {
                const auto end = pos+query.size();
                if ((!pos || keys_[i][pos-1] == '|' || keys_[i][pos-1] == ',') &&
                    (end == keys_[i].size() || keys_[i][end] == '|' || keys_[i][end] == ',')) {
                    full = true;
                    break;
                }
                pos = keys_[i].find(query,pos+1);
            }
        }
        (full ? exact : partial).push_back(i);
    }
    exact.insert(exact.end(),partial.begin(),partial.end());
    return exact;
}

std::filesystem::path installedSkyCatalog() {
#ifdef _WIN32
    wchar_t buffer[32768];
    const auto size = GetModuleFileNameW(nullptr,buffer,32768);
    if (size && size < 32768) {
        const auto installed = std::filesystem::path(buffer).parent_path() / "telescope-catalog.tsv";
        if (std::filesystem::is_regular_file(installed)) return installed;
    }
#endif
    return std::filesystem::path("assets") / "telescope" / "telescope-catalog.tsv";
}
} // namespace astro::telescope
