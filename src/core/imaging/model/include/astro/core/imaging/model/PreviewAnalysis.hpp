#pragma once
#include <array>
#include <cstdint>
namespace astro {
struct Histogram {
    // Red, green, blue and display luminance, measured before any overlays.
    std::array<std::array<std::uint64_t, 256>, 4> bins{};
    std::uint64_t pixels{};
};
struct FocusTarget {
    bool enabled{};
    float u{0.5f}, v{0.5f};
    std::uint64_t revision{};
    int size{64};
    static constexpr int minSize = 8, maxSize = 512;
    float areaPercent{}; // Zero uses the legacy long-edge size in pixels.
    float previewPercent(int width, int height) const {
        const int longest = width > height ? width : height;
        if (areaPercent > 0) return areaPercent;
        return longest > size ? 100.f * size / longest : 100.f;
    }
};
struct FocusReading {
    bool valid{}, bracketed{}, nearBest{};
    double score{}, best{}, peakingFraction{};
    int samples{}, x{}, y{}, width{}, height{};
    bool peakingMeasured{};
    int peakingPixels{};
};
}  // namespace astro
