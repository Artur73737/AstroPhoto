#define NOMINMAX
#include <windows.h>
#include <astro/stacking/model/StackMath.hpp>
#include <astro/stacking/common/ImageMath.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <unordered_map>
namespace astro::stacking {
using detail::median;using detail::validImage;using detail::dist;
namespace {
struct AutoCurve {
    double background[3]{}, gain[3]{1, 1, 1};
    double scale{}, normalization{}, floor{};
    double map(double value, int c) const {
        const double signal = (value - background[c]) * scale;
        return std::asinh(std::max(0., floor + signal * (signal > 0 ? gain[c] : 1.))) * normalization;
    }
};

AutoCurve measureCurve(const Accumulator& a, const PreviewStretch& settings) {
    // Stratified sampling avoids a full-resolution copy or a fixed Bayer/drizzle phase.
    std::array<std::vector<float>, 3> samples;
    const auto size = a.count.size();
    const auto n = std::min<std::size_t>(size, 32768);
    for (std::size_t k = 0; k < n; ++k) {
        const auto begin = k * size / n, end = (k + 1) * size / n;
        const auto i = begin + (k * 2654435761ULL) % (end - begin);
        if (!a.count[i]) continue;
        for (int c = 0; c < 3; ++c) samples[c].push_back(a.value(i, c) * a.previewGains[c]);
    }
    AutoCurve curve;
    double noise = 0, upper = 0;
    for (int c = 0; c < 3; ++c) {
        auto& channel = samples[c];
        if (channel.empty()) continue;
        const double bg = curve.background[c] = median(channel);
        auto bright = channel.begin() + channel.size() * 999 / 1000;
        std::nth_element(channel.begin(), bright, channel.end());
        upper = std::max(upper, *bright - bg);
        for (auto& v : channel) v = float(std::abs(v - bg));
        noise += 1.4826 * median(channel) / 3;
    }
    double boost = 1;
    using Target = PreviewStretch::Target;
    switch (settings.target) {
    case Target::Nebula: boost = 1.55; break;
    case Target::Emission: boost = 1.6; curve.gain[0] = 1.35; break;
    case Target::Reflection: boost = 1.35; curve.gain[2] = 1.35; break;
    case Target::Comet: boost = 1.2; curve.gain[1] = 1.2; break;
    case Target::Galaxy: boost = .8; break;
    default: break;
    }
    // RGB colour emphasis only. The sensor does not separate spectral lines.
    if (settings.hydrogenAlpha) curve.gain[0] *= 1.65;
    if (settings.sulphurII) curve.gain[0] *= 1.4;
    if (settings.oxygenIII) {
        curve.gain[1] *= 1.5;
        curve.gain[2] *= 1.3;
    }
    if (settings.hydrogenBeta) curve.gain[2] *= 1.6;
    const double sigma = std::max({noise, upper / 2048., 1. / 65535});
    curve.scale = boost * settings.strength / (3 * sigma);
    const double white = std::max(upper, 32 * sigma);
    curve.normalization = .92 / std::asinh(white * curve.scale + 1);
    curve.floor = std::sinh(.16 / curve.normalization);
    return curve;
}
} // namespace

StackPreview render(const Accumulator& a, StackDisplay d, std::uint64_t revision) {
    validateStackDisplay(d);
    StackPreview p;
    p.display = d;
    p.revision = revision;
    if (!a.frames) return p;
    const auto curve = d.stretch.automatic ? measureCurve(a, d.stretch) : AutoCurve{};
    double scale = std::min(1., 1280. / std::max(a.width, a.height));
    p.width = std::max(1, int(a.width * scale));
    p.height = std::max(1, int(a.height * scale));
    p.rgba.resize(std::size_t(p.width) * p.height * 4);
    p.rgba16.resize(p.rgba.size());
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) {
            int x0 = x * a.width / p.width, x1 = (x + 1) * a.width / p.width, y0 = y * a.height / p.height,
                y1 = (y + 1) * a.height / p.height;
            double rgb[3]{}, n = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx) {
                    auto i = std::size_t(yy) * a.width + xx;
                    if (!a.count[i]) continue;
                    for (int c = 0; c < 3; ++c)
                        rgb[c] += a.value(i, c);
                    ++n;
                }
            auto out = (std::size_t(y) * p.width + x) * 4;
            double lum = 0;
            for (int c = 0; c < 3; ++c) {
                double linear = n ? rgb[c] / n * a.previewGains[c] : 0;
                lum += linear * (c == 0 ? .2126 : c == 1 ? .7152 : .0722);
                double v = std::clamp((linear - d.low) / (d.high - d.low), 0., 1.);
                double mapped = v == 0 ? 0 : v == 1 ? 1 : ((d.mid - 1) * v) / ((2 * d.mid - 1) * v - d.mid);
                if (d.stretch.automatic) {
                    mapped = n ? curve.map(linear, c) : 0.;
                } else if (d.asinh) {
                    const double strength = 1. / d.mid;
                    mapped = std::asinh(strength * v) / std::asinh(strength);
                }
                p.rgba[out + c] = std::uint8_t(std::clamp(mapped * 255., 0., 255.));
                p.rgba16[out + c] = std::uint16_t(std::clamp(mapped * 65535., 0., 65535.));
            }
            p.rgba[out + 3] = 255;
            p.rgba16[out + 3] = 65535;
            ++p.histogram[std::clamp(int(lum * 255), 0, 255)];
        }
    for (auto& bin : p.histogram)
        bin = std::log1p(bin);
    return p;
}

}
