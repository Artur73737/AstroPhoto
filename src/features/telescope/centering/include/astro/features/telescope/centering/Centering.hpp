#pragma once
#include <functional>
#include <astro/features/telescope/lx200/OnStep.hpp>

namespace astro::telescope {
double separationDegrees(Equatorial first, Equatorial second);

// All coordinates use the same frame and exposure epoch. Maximum correction
// bounds how far a mistaken solve can move the requested GoTo.
Equatorial compensatedTarget(Equatorial reported, Equatorial solved, Equatorial desired,
                             double maxCorrectionDegrees);

struct CenteringMeasurement {
    Equatorial reported;
    Equatorial solved;
    Equatorial desired;
};

struct CenteringOptions {
    double toleranceDegrees{.02};
    double maxCorrectionDegrees{5};
    int maxCaptures{5};
    double triggerDegrees{}; // Optional threshold for the first image only
    bool syncOnSuccess{true};
};

class CenteringRig {
public:
    virtual ~CenteringRig() = default;
    virtual void correct(double raDegrees, double decDegrees) = 0;
    virtual void waitUntilSettled() = 0; // cancellable, with a deadline
    virtual CenteringMeasurement measure() = 0; // fresh capture and solve in the mount frame
    virtual void sync(Equatorial pointing) = 0;
    virtual void stop() = 0;
    virtual bool cancelled() const = 0;
    virtual void progress(int capture, double errorDegrees) = 0;
};

void guideOffset(OnStep& mount,double ra,double dec,const std::function<bool()>& cancelled,
                 const std::function<void(std::string)>& progress,const std::function<void()>& sample);

double centerTarget(CenteringRig&, CenteringOptions = {});
} // namespace astro::telescope
