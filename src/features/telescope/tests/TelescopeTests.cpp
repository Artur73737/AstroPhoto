#include <astro/features/telescope/centering/Centering.hpp>
#include <astro/features/telescope/catalog/SkyCatalog.hpp>
#include <astro/features/telescope/centering/MountAstrometry.hpp>
#include <astro/features/telescope/lx200/OnStep.hpp>
#ifdef _WIN32
#include <astro/features/telescope/serial/WinSerial.hpp>
#include <cstdlib>
#endif

#include <algorithm>
#include <deque>
#include <gtest/gtest.h>
#include <stdexcept>

namespace astro::telescope {
namespace {
TEST(SkyCatalog, LoadsAllMessierEntriesAndSearchesNgcIcAndStars) {
    const SkyCatalog catalog(ASTRO_CATALOG_FILE);
    EXPECT_EQ(catalog.objects().size(),133659u);
    EXPECT_EQ(catalog.find("",true,false).size(),119625u);
    EXPECT_EQ(catalog.find("",false,true).size(),14034u);
    for (int i = 1; i <= 110; ++i) {
        const auto id = "M"+std::to_string(i);
        const auto matches = catalog.find(id,false,true);
        ASSERT_FALSE(matches.empty()) << id;
        const auto& object = catalog.objects()[matches.front()];
        EXPECT_TRUE(object.position) << id;
        EXPECT_TRUE(object.id == id || (","+object.aliases+",").find(","+id+",") != std::string::npos) << id;
    }
    for (const auto& [query,id] : {std::pair{"NGC 7000","NGC7000"}, std::pair{"ic 434","IC434"},
                                   std::pair{"Sirius","HYG32263"}}) {
        const auto matches = catalog.find(query,true,true);
        ASSERT_FALSE(matches.empty());
        const auto& object = catalog.objects()[matches.front()];
        if (std::string_view(query) == "Sirius") EXPECT_EQ(object.name,"Sirius");
        else EXPECT_EQ(object.id,id);
    }
}

class SimulatedLink final : public Link {
public:
    using Exchange = std::pair<std::string, std::string>;
    explicit SimulatedLink(std::initializer_list<Exchange> exchanges) : pending_(exchanges) {}
    void write(std::string_view command) override {
        if (pending_.empty() || !reply_.empty()) throw std::logic_error("Unexpected controller request");
        EXPECT_EQ(command, pending_.front().first);
        reply_ = pending_.front().second;
        pending_.pop_front();
    }
    char read() override {
        if (reply_.empty()) throw std::runtime_error("Simulated timeout");
        const auto byte = reply_.front();
        reply_.erase(0, 1);
        return byte;
    }
    void complete() { EXPECT_TRUE(pending_.empty()); EXPECT_TRUE(reply_.empty()); }
private:
    std::deque<Exchange> pending_;
    std::string reply_;
};

TEST(OnStep, GotoAndMotionFraming) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GXEE#", "1"}, {":GRH#", "23:59:59.9000#"},
                         {":GDH#", "-00*15:00.000#"}, {":GU#", "NpET260#"},
                         {":Sr00:00:00.0#", "1"}, {":Sd-00*15:00.0#", "1"},
                         {":GrH#", "00:00:00.0000#"}, {":GdH#", "-00*15:00.000#"},
                         {":MS#", "0"}, {":D#", "\x7f#"}, {":D#", "#"}};
    OnStep mount(serial);
    EXPECT_EQ(mount.frame(), Frame::topocentric);
    const auto position = mount.position();
    EXPECT_NEAR(position.ra, 359.99958333, 1e-8);
    EXPECT_NEAR(position.dec, -.25, 1e-8);
    mount.gotoTarget({359.999999, -.25});
    EXPECT_TRUE(mount.moving());
    EXPECT_FALSE(mount.moving());
    serial.complete();
}

TEST(OnStep, TrackingReadsBackAndSecondPressDoesNotResync) {
    SimulatedLink serial{{":GVP#", "On-Step#"}, {":GU#", "nNpET260#"},
        {":GRH#", "01:00:00.0000#"}, {":GDH#", "+20*00:00.000#"},
        {":A?#", "900#"}, {":GU#", "nNpET260#"}, {":Sr01:00:00.0#", "1"}, {":Sd+20*00:00.0#", "1"},
        {":GrH#", "01:00:00.0000#"}, {":GdH#", "+20*00:00.000#"}, {":CM#", "N/A#"},
        {":GRH#", "01:00:00.0000#"}, {":GDH#", "+20*00:00.000#"}, {":GU#", "nNpET260#"},
        {":Te#", "1"}, {":GU#", "NpET260#"}, {":GU#", "NpET260#"}, {":Td#", "1"}, {":GU#", "nNpET260#"},
        {":GU#", "nNpET260#"}};
    OnStep mount(serial);
    mount.setTracking(true);
    mount.setTracking(false);
    mount.setTracking(false);
    serial.complete();
}

TEST(OnStep, SyncRespectsNativeAlignmentAndHandlesErrors) {
    SimulatedLink serial{{":GVP#", "On-Step#"}, {":A?#", "913#"}, {":A?#", "900#"}, {":GU#", "NpET260#"},
                         {":Sr01:00:00.0#", "1"}, {":Sd+20*00:00.0#", "1"},
                         {":GrH#", "01:00:00.0000#"}, {":GdH#", "+20*00:00.000#"}, {":CM#", "E6#"},
                         {":A?#", "900#"}, {":GU#", "NpET260#"}, {":Sr01:00:00.0#", "1"},
                         {":Sd+20*00:00.0#", "1"}, {":GrH#", "01:00:00.0000#"}, {":GdH#", "+20*00:00.000#"},
                         {":CM#", "N/A#"}, {":GRH#", "01:00:00.0000#"}, {":GDH#", "+20*00:00.000#"}};
    OnStep mount(serial);
    EXPECT_THROW(mount.sync({15, 20}), std::runtime_error);
    EXPECT_THROW(mount.sync({15, 20}), std::runtime_error);
    EXPECT_NO_THROW(mount.sync({15, 20}));
    serial.complete();
}

TEST(OnStep, FiniteJogAndTimeoutFailsClosed) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GU#", "NpET260#"}, {":MGn250#", "1"},
                         {":GU#", "NpET260#"}, {":MGs250#", "1"},
                         {":GU#", "NpET260#"}, {":MGe250#", "1"},
                         {":GU#", "NpET260#"}, {":MGw250#", "1"}, {":D#", ""}, {":Q#", ""}};
    OnStep mount(serial);
    for (const auto direction : {Direction::north, Direction::south, Direction::east, Direction::west})
        mount.jog(direction);
    EXPECT_THROW(mount.moving(), std::runtime_error);
    EXPECT_THROW(mount.gotoTarget({15, 20}), std::runtime_error);
    EXPECT_NO_THROW(mount.stop());
    serial.complete();
}

TEST(OnStep, RefusesBusyMountAndMismatchedTargetWithoutSendingGoto) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GU#", "pET260#"},
                         {":GU#", "NpET260#"}, {":Sr01:00:00.0#", "1"}, {":Sd+20*00:00.0#", "1"},
                         {":GrH#", "02:00:00.0000#"}, {":GdH#", "+20*00:00.000#"}};
    OnStep mount(serial);
    EXPECT_THROW(mount.jog(Direction::east), std::runtime_error);
    EXPECT_THROW(mount.gotoTarget({15,20}), std::runtime_error);
    serial.complete();
}

TEST(OnStep, ReadsMotorParametersAndVerifiesTemporaryGuidePreset) {
    SimulatedLink serial{{":GVP#", "On-Step#"}, {":GX90#", "1.00#"}, {":GX97#", "4.0#"},
                         {":GXF3#", "-24.0#"}, {":GXF4#", "12.5#"}, {":GT#", "60.16427#"},
                         {":GU#", "nNpSEW260#"}, {":GX97#", "4.0#"}, {":R8#", ""},
                         {":GU#", "nNpSEW280#"}, {":Me#", ""}, {":Qe#", ""}};
    OnStep mount(serial);
    const auto rates = mount.motorRates();
    EXPECT_DOUBLE_EQ(rates.trackingHz,60.16427);
    EXPECT_DOUBLE_EQ(rates.pulseSidereal,1);
    EXPECT_DOUBLE_EQ(rates.axis1StepsPerSecond,-24);
    EXPECT_DOUBLE_EQ(rates.axis2StepsPerSecond,12.5);
    const auto presets = temporaryGuidePresets(rates.gotoDegreesPerSecond);
    ASSERT_EQ(presets.size(),7u);
    EXPECT_EQ(presets.front().code,3);
    EXPECT_DOUBLE_EQ(presets.back().degreesPerSecond,4);
    EXPECT_THROW(mount.jogAtPreset(Direction::east,2),std::invalid_argument);
    mount.jogAtPreset(Direction::east,8);
    serial.complete();
}

TEST(OnStep, RejectedPresetDoesNotMoveTheMount) {
    SimulatedLink serial{{":GVP#", "On-Step#"}, {":GU#", "nNpSEW260#"}, {":GX97#", "4.0#"},
                         {":R8#", ""}, {":GU#", "nNpSEW260#"}};
    OnStep mount(serial);
    EXPECT_THROW(mount.jogAtPreset(Direction::east,8),std::runtime_error);
    serial.complete();
}

#ifdef _WIN32
TEST(OnStepHardware, ReadOnlySerialTelemetry) {
    const auto* port = std::getenv("ASTRO_ONSTEP_TEST_PORT");
    if (!port) GTEST_SKIP() << "Set ASTRO_ONSTEP_TEST_PORT to query OnStep over USB without movement";
    const auto ports = serialPorts();
    ASSERT_TRUE(std::any_of(ports.begin(),ports.end(),[&](const auto& entry) {
        return entry.name == port && !entry.label.empty();
    }));
    auto serial = openSerial(port,9600);
    OnStep mount(*serial);
    const auto state = mount.status();
    const auto pointing = mount.position();
    const auto target = mount.targetPosition();
    const auto frame = mount.frame();
    const auto rates = mount.motorRates();
    std::cout << port << ' ' << mount.product() << " tracking=" << state.tracking << " moving=" << !state.stationary()
              << " fault=" << state.fault << " RA=" << pointing.ra << " Dec=" << pointing.dec
              << " targetRA=" << target.ra << " targetDec=" << target.dec
              << " frame=" << static_cast<int>(frame)
              << " pulse=" << rates.pulseSidereal << " goto_deg_s=" << rates.gotoDegreesPerSecond
              << " axis1_steps_s=" << rates.axis1StepsPerSecond << " axis2_steps_s=" << rates.axis2StepsPerSecond << '\n';
}
#endif

TEST(OnStep, MissingAppSiteNeverFallsBackToFirmwareCoordinates) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GXEE#", "1"}};
    OnStep mount(serial);
    EXPECT_THROW(mount.reference(std::nullopt), std::logic_error);
    serial.complete();
}

TEST(OnStep, UsesAppSiteAndOnlyRequestsMountFrameAndClock) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GXEE#", "1"}, {":GX89#", "0"},
                         {":GX81#", "12/26/26#"}, {":GX80#", "10:00:00#"}, {":GX81#", "12/26/26#"},
                         {":GU#", "pET660#"}, {":GU#", "NpET660#"}};
    OnStep mount(serial);
    const auto reference = mount.reference(ObservingSite{43.9625,12.737,14});
    EXPECT_EQ(reference.frame, Frame::topocentric);
    EXPECT_NEAR(reference.latitude, 43.9625, 1e-8);
    EXPECT_NEAR(reference.longitude, 12.737, 1e-8);
    EXPECT_EQ(reference.elevation, 14);
    using namespace std::chrono;
    EXPECT_EQ(reference.ut1, sys_days(year{2026}/12/26)+hours(10));
    EXPECT_FALSE(mount.readyForExposure());
    EXPECT_TRUE(mount.readyForExposure());
    serial.complete();
}

TEST(Centering, ConvertsCatalogCoordinatesToMountEquinox) {
    using namespace std::chrono;
    const auto utc = sys_days(year{2026}/12/26)+hours(10);
    MountReference mount{Frame::topocentric,43.96,12.737,14.,floor<seconds>(utc)};
    const auto current = nativePointing({80,20},mount,utc);
    EXPECT_GT(current.ra,80.3);
    EXPECT_LT(current.ra,80.5);
    EXPECT_NEAR(current.dec,20,.05);
    mount.frame = Frame::j2000;
    const auto j2000 = nativePointing({80,20},mount,utc);
    EXPECT_DOUBLE_EQ(j2000.ra,80);
    EXPECT_DOUBLE_EQ(j2000.dec,20);
}

TEST(Centering, CorrectionAcrossRightAscensionWrapAndBound) {
    const auto corrected = compensatedTarget({.1, 0}, {359.9, 0}, {.1, 0}, 1);
    EXPECT_NEAR(corrected.ra, .3, 1e-10);
    EXPECT_NEAR(corrected.dec, 0, 1e-10);
    EXPECT_THROW(compensatedTarget({60, 0}, {55, 0}, {60, 0}, 1), std::runtime_error);
    EXPECT_NEAR(separationDegrees({0, 89.9}, {180, 89.9}), .2, 1e-10);
}

class OffsetRig final : public CenteringRig {
public:
    Equatorial pointing{15,0};
    bool cancel{}, stopped{};
    int slews{}, captures{}, syncs{};
    void correct(double ra,double dec) override { pointing.ra+=ra; pointing.dec+=dec; ++slews; }
    void waitUntilSettled() override {}
    CenteringMeasurement measure() override {
        ++captures;
        return {pointing, {pointing.ra - .4, pointing.dec}, {15, 0}};
    }
    void sync(Equatorial fix) override { ++syncs; EXPECT_NEAR(fix.ra, 15, 1e-8); }
    void stop() override { stopped = true; }
    bool cancelled() const override { return cancel; }
    void progress(int, double) override {}
};

TEST(OnStep, FeedbackCorrectionUsesAxisReadbackAndRestoresRate) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GU#", "NpET260#"},
        {":GX90#", "1.00#"}, {":GX97#", "4.0#"}, {":GXF3#", "14.85#"}, {":GXF4#", "0#"}, {":GT#", "60.16427#"},
        {":R3#",""}, {":GU#", "NpET230#"}, {":GRH#", "01:00:00.0000#"}, {":GDH#", "+20*00:00.000#"},
        {":GU#", "NpET230#"}, {":GU#", "NpET230#"}, {":MGe100#", "1"}, {":GU#", "NpET230#"},
        {":GRH#", "01:00:00.1000#"}, {":GDH#", "+20*00:00.000#"},
        {":GU#", "NpET230#"}, {":GU#", "NpET230#"}, {":MGs100#", "1"}, {":GU#", "NpET230#"},
        {":GRH#", "01:00:00.1000#"}, {":GDH#", "+19*59:58.500#"},
        {":R6#",""}, {":GU#", "NpET260#"}};
    OnStep mount(serial);
    guideOffset(mount,.000418,-.000418,[] { return false; },[](std::string){},[]{});
    serial.complete();
}

TEST(OnStep, FinderUsesTimedRelativePulsesAndDiagonalStopsBothAxes) {
    SimulatedLink serial{{":GVP#", "OnStepX#"}, {":GU#", "NpET260#"}, {":MGe823#", "1"},
                         {":GU#", "NpET260#"}, {":MGs50#", "1"},
                         {":GU#", "NpET260#"}, {":Mn#", ""}, {":Me#", ""}, {":Qn#", ""}, {":Qe#", ""}};
    OnStep mount(serial);
    EXPECT_THROW(mount.pulse(Direction::north,4001),std::invalid_argument);
    mount.pulse(Direction::east,823);
    mount.pulse(Direction::south,50);
    mount.startManual(Direction::northEast,-1);
    mount.stopManual(Direction::northEast);
    serial.complete();
}

TEST(Centering, FinderMeasuresBeforeAnyCorrection) {
    OffsetRig rig;
    rig.pointing = {15,0};
    EXPECT_NEAR(centerTarget(rig,{.02,5,5}),0,1e-8);
    EXPECT_EQ(rig.slews,1);
    EXPECT_EQ(rig.captures,2);
    EXPECT_EQ(rig.syncs,1);
    rig.slews = 0;
    EXPECT_NEAR(centerTarget(rig,{.02,5,5}),0,1e-8);
    EXPECT_EQ(rig.slews,0);
}

TEST(Centering, PeriodicCheckOnlyMovesOutsideToleranceAndVerifiesAgain) {
    OffsetRig rig;
    rig.pointing = {15,0};
    EXPECT_NEAR(centerTarget(rig,{.001,5,5,.5,false}),.4,1e-8);
    EXPECT_EQ(rig.slews,0);
    EXPECT_EQ(rig.captures,1);
    EXPECT_NEAR(centerTarget(rig,{.001,5,5,.1,false}),0,1e-8);
    EXPECT_EQ(rig.slews,1);
    EXPECT_EQ(rig.captures,3);
    EXPECT_EQ(rig.syncs,0);
    rig.pointing = {25,0};
    EXPECT_THROW(centerTarget(rig,{.001,5,5,.1,false}),std::runtime_error);
    EXPECT_EQ(rig.slews,1);
}

TEST(Centering, ExhaustionAbortsWithoutSyncing) {
    OffsetRig rig;
    EXPECT_THROW(centerTarget(rig,{.02, 5, 1}), std::runtime_error);
    EXPECT_EQ(rig.syncs, 0);
    EXPECT_FALSE(rig.stopped);
    EXPECT_EQ(rig.slews,0);
}
} // namespace
} // namespace astro::telescope
