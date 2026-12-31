#include <astro/features/telescope/centering/MountAstrometry.hpp>
#include <erfa.h>

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace astro::telescope {
Equatorial nativePointing(Equatorial target, const MountReference& mount,
                         std::chrono::sys_time<std::chrono::milliseconds> utc) {
    constexpr double rad = std::numbers::pi / 180;
    if (!std::isfinite(target.ra) || !std::isfinite(target.dec) || target.ra < 0 || target.ra >= 360 ||
        std::abs(target.dec) > 90)
        throw std::invalid_argument("Invalid ICRS coordinates");
    if (mount.frame == Frame::j2000) return target;

    using namespace std::chrono;
    const auto midnight = floor<days>(utc);
    const year_month_day date{midnight};
    const hh_mm_ss time{utc-midnight};
    double utc1{}, utc2{};
    if (eraDtf2d("UTC", int(date.year()), unsigned(date.month()), unsigned(date.day()), int(time.hours().count()),
                 int(time.minutes().count()), time.seconds().count()+time.subseconds().count()/1000., &utc1,&utc2) < 0)
        throw std::runtime_error("Invalid UTC for mount pointing");
    // OnStep observed-place coordinates include refraction. Its topocentric modes remove it.
    const double pressure = mount.frame == Frame::observed
        ? 1013.25 * std::pow(1.-2.25577e-5*mount.elevation, 5.25588) : 0.;
    double az{}, zd{}, ha{}, dec{}, ra{}, eo{};
    if (eraAtco13(target.ra*rad,target.dec*rad,0,0,0,0, utc1,utc2,0,
                  mount.longitude*rad,mount.latitude*rad,mount.elevation,0,0,pressure,10,.5,.55,
                  &az,&zd,&ha,&dec,&ra,&eo) < 0)
        throw std::runtime_error("Cannot convert target to OnStep coordinate frame");
    return {eraAnp(ra-eo)/rad,dec/rad};
}
} // namespace astro::telescope
