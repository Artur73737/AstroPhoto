#pragma once

#include <astro/features/telescope/lx200/OnStep.hpp>

#include <filesystem>
#include <span>
#include <vector>

namespace astro::telescope {
struct SkyObject {
    std::string id, name, aliases, type;
    std::optional<Equatorial> position;
};

class SkyCatalog {
public:
    explicit SkyCatalog(const std::filesystem::path&);
    std::span<const SkyObject> objects() const { return objects_; }
    std::vector<std::size_t> find(std::string_view text, bool stars, bool deepSky) const;
private:
    std::vector<SkyObject> objects_;
    std::vector<std::string> keys_;
};

std::filesystem::path installedSkyCatalog();
} // namespace astro::telescope
