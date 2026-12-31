#pragma once

#include <astro/features/telescope/lx200/OnStep.hpp>

namespace astro::telescope {
// Convert an ICRS plate or catalog position to the native equinox-based OnStep frame.
Equatorial nativePointing(Equatorial icrs, const MountReference&, std::chrono::sys_time<std::chrono::milliseconds> utc);
} // namespace astro::telescope
