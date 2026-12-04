// MM1's drawbridges (mmBridgeSet / mmAnimDOF) in game::world::Mm1Bridges.
#include "game/world/Mm1Bridges.h"

#include "vfs/DirectoryFs.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <numbers>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

using namespace mm2;
using namespace mm2::game::world;

namespace {

using Part = Mm1Bridges::Part;

Part leaf() {
    Part p;
    p.kind = Part::Kind::Leaf;
    return p;
}

Part gate() {
    Part p;
    p.kind = Part::Kind::Gate;
    return p;
}

// A synthetic set laid out as MM1's are: a leaf, two gates, the other leaf
// (65 m across the water, facing the first), two gates.
city::Mm1City cityWithOneBridge() {
    city::Mm1City c;
    city::Mm1BridgeSet set;
    set.name = "TestBridge";
    auto part = [](const char* model, Vec3 a, Vec3 b) { return city::Mm1GizmoPart{model, a, b}; };
    set.parts = {part("tpdrawbridge06", {100.0f, 0, -500.0f}, {115.0f, 0, -500.0f}),
                 part("tpcrossgate06", {116.0f, 0.25f, -499.0f}, {117.0f, 0.25f, -499.0f}),
                 part("tpcrossgate06", {84.0f, 0.25f, -499.0f}, {83.0f, 0.25f, -499.0f}),
                 part("tpdrawbridge06", {100.0f, 0, -565.0f}, {85.0f, 0, -565.0f}),
                 part("tpcrossgate06", {84.0f, 0.25f, -566.0f}, {83.0f, 0.25f, -566.0f}),
                 part("tpcrossgate06", {116.0f, 0.25f, -566.0f}, {117.0f, 0.25f, -566.0f})};
    c.bridges.push_back(set);
    return c;
}

// A tune folder of its own for each test and process (two build trees may
// run the tests at once), removed when the test ends however it ends.
struct TempTune {
    std::filesystem::path dir;
    TempTune() {
#ifdef _WIN32
        const auto pid = static_cast<unsigned long>(_getpid());
#else
        const auto pid = static_cast<unsigned long>(getpid());
#endif
        dir = std::filesystem::temp_directory_path() /
              std::format("openmm2_mm1bridges_{}_{}",
                          ::testing::UnitTest::GetInstance()->current_test_info()->name(), pid);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir / "mm1" / "tune");
    }
    ~TempTune() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    TempTune(const TempTune&) = delete;
    TempTune& operator=(const TempTune&) = delete;
};

// One room everywhere, counting the lookups.
class CountingLevel final : public phys::Level {
public:
    mutable int lookups = 0;
    int findRoom(const Vec3&, int) const override {
        ++lookups;
        return 7;
    }
    int touchedNeighbors(int*, int, int, const Vec3&, float) const override { return 0; }
    void collect(const int*, int, const Vec3&, float, phys::LevelBound& out) const override { out.clear(); }
    void instances(int, std::vector<phys::Instance*>&) const override {}
};

// The leaves' cell sampling with a leaf of the given Size.
int leafLookups(const Vec3& size) {
    const auto city = cityWithOneBridge();
    vfs::Vfs vfs;
    game::bangers::BangerDataLibrary data(vfs);
    game::bangers::BangerData leafData;
    leafData.size = size;
    data.add("tpdrawbridge06", leafData);
    game::bangers::BangerSet bounds(data);
    const CountingLevel level;
    Mm1Bridges b(city, vfs, data, bounds, &level, Mm1Bridges::Options{});
    std::vector<phys::Instance*> listed;
    b.instancesIn(7, listed);
    EXPECT_EQ(listed.size(), 2u); // both leaves
    return level.lookups;
}

} // namespace

TEST(Mm1Bridges, TuningNames) {
    Mm1Bridges::Options o;
    EXPECT_EQ(Mm1Bridges::tuningName(o), "roam");
    o.mode = game::GameMode::Checkpoint;
    o.raceIndex = 6;
    EXPECT_EQ(Mm1Bridges::tuningName(o), "race6");
    o.mode = game::GameMode::Circuit;
    o.raceIndex = 2;
    EXPECT_EQ(Mm1Bridges::tuningName(o), "circuit2");
    o.mode = game::GameMode::Blitz;
    o.multiplayer = true;
    EXPECT_EQ(Mm1Bridges::tuningName(o), "blitz2m");
}

TEST(Mm1Bridges, PartRisesAfterItsDelayAlongTheEasing) {
    city::Mm1BridgeTuning t;
    t.bridgeOnDelay = 1.5f;
    Part p = leaf();
    Mm1Bridges::setSwitch(p, true);
    EXPECT_EQ(p.state, Part::State::TurningOn);
    // The delay first: no progress for 1.5 s.
    for (int i = 0; i < 15; ++i)
        Mm1Bridges::updatePart(p, t, 0.1f);
    EXPECT_FLOAT_EQ(p.t, 0.0f);
    // Then Delta (0.2) per second: half way after 2.5 s more, eased to half
    // the angle.
    for (int i = 0; i < 26; ++i)
        Mm1Bridges::updatePart(p, t, 0.1f);
    EXPECT_NEAR(p.t, 0.5f, 0.021f);
    // Done at 1: on, at the goal angle (a leaf turns about its X axis: its
    // far end, -Z, rises).
    for (int i = 0; i < 40; ++i)
        Mm1Bridges::updatePart(p, t, 0.1f);
    EXPECT_EQ(p.state, Part::State::On);
    EXPECT_FLOAT_EQ(p.t, 1.0f);
    const Vec3 tip = p.matrix.transform({0, 0, -32.5f});
    EXPECT_NEAR(std::atan2(tip.y, -tip.z), t.bridgeOnGoal, 1e-4f);
}

TEST(Mm1Bridges, EasingIsHalfCosine) {
    city::Mm1BridgeTuning t;
    Part p = leaf();
    p.t = 0.25f;
    Mm1Bridges::place(p, t);
    const float ease = (1.0f - std::cos(0.25f * std::numbers::pi_v<float>)) * 0.5f;
    const Vec3 tip = p.matrix.transform({0, 0, -1.0f});
    EXPECT_NEAR(std::atan2(tip.y, -tip.z), t.bridgeOnGoal * ease, 1e-5f);
}

TEST(Mm1Bridges, GateLowersAcrossTheRoadAndRisesAfterItsDelay) {
    city::Mm1BridgeTuning t;
    Part g = gate();
    Mm1Bridges::setState(g, false);
    Mm1Bridges::place(g, t);
    // Off: upright (-pi/2 about Z turns the arm, along -X, up).
    const Vec3 arm = g.matrix.transform({-10.0f, 0, 0});
    EXPECT_NEAR(arm.x, 0.0f, 1e-4f);
    EXPECT_NEAR(std::abs(arm.y), 10.0f, 1e-4f);
    // On (the bridge rises): no delay, across the road after 1 / 0.6 s.
    Mm1Bridges::setSwitch(g, true);
    for (int i = 0; i < 17; ++i)
        Mm1Bridges::updatePart(g, t, 0.1f);
    EXPECT_EQ(g.state, Part::State::On);
    EXPECT_NEAR(g.matrix.transform({-10.0f, 0, 0}).x, -10.0f, 1e-4f);
    // Off again: it waits GateOffDelay (4.3 s) before rising.
    Mm1Bridges::setSwitch(g, false);
    for (int i = 0; i < 43; ++i)
        Mm1Bridges::updatePart(g, t, 0.1f);
    EXPECT_FLOAT_EQ(g.t, 1.0f);
    EXPECT_EQ(g.state, Part::State::TurningOff);
}

TEST(Mm1Bridges, RaceTuningTriggersNearTheBridge) {
    const auto city = cityWithOneBridge();
    vfs::Vfs vfs;
    Mm1Bridges::Options o;
    o.mode = game::GameMode::Checkpoint;
    o.raceIndex = 3;
    const auto t = Mm1Bridges::tuningFor(city, vfs, o);
    ASSERT_EQ(t.sets.size(), 1u);
    const auto& s = t.sets[0];
    EXPECT_TRUE(s.triggered);
    EXPECT_EQ(s.initialPos, 0);
    // The leaves' midpoint, four times their distance.
    EXPECT_NEAR(s.triggerPos.x, 100.0f, 1e-3f);
    EXPECT_NEAR(s.triggerPos.z, -532.5f, 1e-3f);
    EXPECT_NEAR(s.triggerDist2, 65.0f * 65.0f * 16.0f, 1.0f);
    EXPECT_TRUE(std::isinf(s.triggerTimeout));
    EXPECT_NEAR(t.bridgeOnGoal, 0.314159f, 1e-5f);
}

TEST(Mm1Bridges, CruiseAndNetworkStartUp) {
    const auto city = cityWithOneBridge();
    vfs::Vfs vfs;
    Mm1Bridges::Options o;
    auto t = Mm1Bridges::tuningFor(city, vfs, o);
    EXPECT_EQ(t.sets[0].initialPos, 1);
    EXPECT_FALSE(t.sets[0].triggered);
    o.mode = game::GameMode::Circuit;
    o.multiplayer = true;
    t = Mm1Bridges::tuningFor(city, vfs, o);
    EXPECT_EQ(t.sets[0].initialPos, 1);
    EXPECT_TRUE(std::isinf(t.sets[0].upInterval));
}

// mmBridgeSet::Reset leaves the down and up timers: 15 s into an 18 s down
// phase, a restart raises the bridge 3 s later, not 18 (invented intervals).
TEST(Mm1Bridges, ResetKeepsTheTimers) {
    const auto city = cityWithOneBridge();
    const TempTune tune;
    {
        std::ofstream f(tune.dir / "mm1" / "tune" / "roam.mmbridgemgr");
        f << "mmBridgeMgr :0 {\n    Bridges [\n        mmBridgeSet :0 {\n"
             "            InitialPos 0\n            DownInterval 18\n            UpInterval 6\n"
             "        }\n    ]\n}\n";
    }
    vfs::Vfs vfs;
    vfs.mount(std::make_shared<vfs::DirectoryFs>(tune.dir));
    game::bangers::BangerDataLibrary data(vfs);
    game::bangers::BangerSet bounds(data);
    Mm1Bridges b(city, vfs, data, bounds, nullptr, Mm1Bridges::Options{});
    ASSERT_EQ(b.sets().size(), 1u);
    for (int i = 0; i < 150; ++i)
        b.update(0.1f, std::nullopt);
    EXPECT_EQ(b.sets()[0].state, 0);
    b.reset();
    EXPECT_EQ(b.sets()[0].state, 0);
    EXPECT_NEAR(b.sets()[0].downTimer, 15.0f, 0.05f);
    for (int i = 0; i < 29; ++i)
        b.update(0.1f, std::nullopt);
    EXPECT_EQ(b.sets()[0].switchOn, 0);
    for (int i = 0; i < 3; ++i)
        b.update(0.1f, std::nullopt);
    EXPECT_EQ(b.sets()[0].switchOn, 1);
    EXPECT_EQ(b.sets()[0].state, 2);
}

// A leaf's deck sampled at most 4 m apart, both edges included (an invented
// 36 x 30 m: 10 x 9 points); a Size that is not finite or is absurd only at
// the hinge.
TEST(Mm1Bridges, LeafCellsAreSampledWithinBounds) {
    EXPECT_EQ(leafLookups({36.0f, 1.0f, 30.0f}), 2 * 10 * 9);
    EXPECT_EQ(leafLookups({1e9f, 1.0f, 1e9f}), 2);
    EXPECT_EQ(leafLookups({std::numeric_limits<float>::infinity(), 1.0f, 10.0f}), 2);
    EXPECT_EQ(leafLookups({std::numeric_limits<float>::quiet_NaN(), 1.0f, 10.0f}), 2);
}

TEST(Mm1Bridges, SetCyclesAndTriggers) {
    // Without banger data the parts still move (no bodies).
    const auto city = cityWithOneBridge();
    const TempTune tune;
    {
        std::ofstream f(tune.dir / "mm1" / "tune" / "race1.mmbridgemgr");
        f << "mmBridgeMgr :0 {\n    Bridges [\n        mmBridgeSet :0 {\n"
             "            DownInterval 2\n            UpInterval 1\n            Triggered 1\n"
             "            TriggerPos 100 0 -532.5\n            TriggerDist2 100\n        }\n    ]\n}\n";
    }
    vfs::Vfs vfs;
    vfs.mount(std::make_shared<vfs::DirectoryFs>(tune.dir));
    game::bangers::BangerDataLibrary data(vfs);
    game::bangers::BangerSet bounds(data);
    Mm1Bridges::Options o;
    o.mode = game::GameMode::Checkpoint;
    o.raceIndex = 1;
    Mm1Bridges b(city, vfs, data, bounds, nullptr, o);
    ASSERT_EQ(b.sets().size(), 1u);
    EXPECT_EQ(b.sets()[0].state, 3);
    // Far away: still waiting.
    for (int i = 0; i < 100; ++i)
        b.update(0.1f, Vec3{0, 0, 0});
    EXPECT_EQ(b.sets()[0].state, 3);
    // Within 10 m: the parts switch up and the set moves.
    b.update(0.1f, Vec3{100, 0, -532.5f});
    EXPECT_EQ(b.sets()[0].state, 2);
    EXPECT_EQ(b.sets()[0].switchOn, 1);
    // Up within a few seconds (leaves: 0.9 s delay, 5 s turning).
    for (int i = 0; i < 65; ++i)
        b.update(0.1f, std::nullopt);
    EXPECT_EQ(b.sets()[0].state, 1);
    // Up for 1 s, then lowering.
    for (int i = 0; i < 12; ++i)
        b.update(0.1f, std::nullopt);
    EXPECT_EQ(b.sets()[0].state, 2);
    EXPECT_EQ(b.sets()[0].switchOn, 0);
    // The gate posts are props, framed as their gates (mmUnhitBangerInstance::
    // Init): X toward the axis point, Z = (-x.z, 0, x.x).
    const auto bases = b.gateBases();
    ASSERT_EQ(bases.size(), 4u);
    EXPECT_FLOAT_EQ(bases[0].transform.m0.x, 1.0f);
    EXPECT_FLOAT_EQ(bases[0].transform.m2.z, 1.0f);
    EXPECT_FLOAT_EQ(bases[1].transform.m0.x, -1.0f);
    EXPECT_FLOAT_EQ(bases[1].transform.m2.z, -1.0f);
    EXPECT_FLOAT_EQ(bases[1].transform.m3.x, 84.0f);
    b.reset();
    EXPECT_EQ(b.sets()[0].state, 3);
}
