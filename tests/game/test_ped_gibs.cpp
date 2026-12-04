// OpenMM2's exploding pedestrians (the PED GIBS option, docs/effects.md).
#include "TestData.h"
#include "game/Interpolation.h"
#include "game/fx/GibRenderer.h"
#include "game/fx/PedGibs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace mm2;
using namespace mm2::game;
using namespace mm2::game::fx;

namespace {

constexpr float kFrame = 1.0f / 60.0f;

// A stick figure: retail bone names, a triangle on each bone.
asset::PedType figure() {
    asset::PedType type;
    type.name = "pedmodel_test";
    const std::array<std::pair<const char*, int>, 19> bones{{
        {"root", -1},      {"spine", 0},    {"neck", 1},    {"head", 2},       {"clavicle_r", 1},
        {"shoulder_r", 4}, {"elbow_r", 5},  {"wrist_r", 6}, {"clavicle_l", 1}, {"shoulder_l", 8},
        {"elbow_l", 9},    {"wrist_l", 10}, {"pelvis", 0},  {"hip_l", 12},     {"knee_l", 13},
        {"ankle_l", 14},   {"hip_r", 12},   {"knee_r", 16}, {"ankle_r", 17},
    }};
    for (const auto& [name, parent] : bones) {
        asset::Skeleton::Bone b;
        b.name = name;
        b.parent = parent;
        type.skeleton.bones.push_back(b);
    }
    asset::PedMesh::Material mat;
    mat.diffuse = {0.2f, 0.4f, 0.8f};
    for (std::uint32_t b = 0; b < bones.size(); ++b)
        for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{0.1f, 0, 0}, Vec3{0, 0.2f, 0}}) {
            asset::PedMesh::Vertex v;
            v.position = p;
            v.normal = {0, 0, 1};
            v.bone = b;
            type.mesh.indices.push_back(static_cast<std::uint32_t>(type.mesh.vertices.size()));
            type.mesh.vertices.push_back(v);
        }
    mat.indexCount = static_cast<std::uint32_t>(type.mesh.indices.size());
    type.mesh.materials.push_back(mat);
    return type;
}

// Its bones up a line, feet at `at`.
std::vector<Mat34> standing(const Vec3& at, std::size_t count = 19) {
    std::vector<Mat34> bones;
    for (std::size_t i = 0; i < count; ++i)
        bones.push_back(Mat34::translation(at + Vec3{0, 0.1f * static_cast<float>(i), 0}));
    return bones;
}

// Flat ground at y = 0.
bool flatGround(const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) {
    if (from.y < 0.0f || to.y >= 0.0f)
        return false;
    point = lerp(from, to, from.y / (from.y - to.y));
    point.y = 0.0f;
    normal = {0, 1, 0};
    return true;
}

// A car 2 m wide, 1.2 m high and 5 m long, its bottom 0.3 m up.
GibCar carAt(const Vec3& from, const Vec3& to, const Vec3& velocity) {
    GibCar car;
    car.from = Mat34::translation(from);
    car.frame = Mat34::translation(to);
    car.box = Aabb{{-1.0f, 0.3f, -2.5f}, {1.0f, 1.5f, 2.5f}};
    car.velocity = velocity;
    return car;
}

void run(PedGibs& gibs, float seconds, std::span<const GibCar> cars = {}) {
    for (int i = 0; i < static_cast<int>(seconds / kFrame + 0.5f); ++i)
        gibs.update(1, cars);
}

} // namespace

// --- What counts as a hit -----------------------------------------------------------

TEST(PedGibsHit, TheBoxOrItsWayThereTouchesABone) {
    const Vec3 v{0, 0, -20};
    const auto ped = standing({0, 0, 0});
    EXPECT_TRUE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, v), ped));
    // Ahead and beside.
    EXPECT_FALSE(hitsPedestrian(carAt({0, 0, 5}, {0, 0, 4}, v), ped));
    EXPECT_FALSE(hitsPedestrian(carAt({1.5f, 0, 0}, {1.5f, 0, 0}, v), ped));
    // Clean over it between two looks.
    EXPECT_TRUE(hitsPedestrian(carAt({0, 0, 6}, {0, 0, -6}, v), ped));
    EXPECT_FALSE(hitsPedestrian(carAt({2, 0, 6}, {2, 0, -6}, v), ped));
    // Swinging sideways into it.
    EXPECT_TRUE(hitsPedestrian(carAt({4, 0, 0}, {-4, 0, 0}, {-20, 0, 0}), ped));
    // Over its head: a car in the air.
    EXPECT_FALSE(hitsPedestrian(carAt({0, 3, 6}, {0, 3, -6}, v), ped));
    EXPECT_FALSE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, v), {}));
}

TEST(PedGibsHit, RunsOverOneLyingInTheWay) {
    // A pedestrian on the ground after a dive: every bone under the box.
    std::vector<Mat34> lying;
    for (int i = 0; i < 10; ++i)
        lying.push_back(Mat34::translation({0.0f, 0.05f, 0.1f * static_cast<float>(i)}));
    EXPECT_TRUE(hitsPedestrian(carAt({0, 0, 6}, {0, 0, 2}, {0, 0, -20}), lying));
    // On the deck below a bridge it is out of reach.
    EXPECT_FALSE(hitsPedestrian(carAt({0, 4, 6}, {0, 4, 2}, {0, 0, -20}), lying));
}

TEST(PedGibsHit, OnlyAMovingCar) {
    const auto ped = standing({0, 0, 0});
    EXPECT_FALSE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, {}), ped));
    EXPECT_FALSE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, {0, 0, -kGibSpeed * 0.9f}), ped));
    EXPECT_TRUE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, {0, 0, kGibSpeed * 1.1f}), ped)); // in reverse
}

TEST(PedGibsHit, BadNumbersNeverHit) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto ped = standing({nan, 0, 0});
    EXPECT_FALSE(hitsPedestrian(carAt({0, 0, 0}, {0, 0, 0}, {0, 0, -20}), ped));
    GibCar car = carAt({0, 0, 0}, {0, 0, 0}, {0, 0, -20});
    car.box = Aabb{}; // no bound
    EXPECT_FALSE(hitsPedestrian(car, standing({0, 0, 0})));
}

TEST(PedGibsHit, TheTrackerSweepsOnlyAWayTheCarDrove) {
    const Aabb box{{-1, 0, -2}, {1, 1, 2}};
    const Vec3 v{0, 0, -30};
    GibCarTracker tracker;
    const auto at = [](float z) { return Mat34::translation({0, 0, z}); };
    // The first look has no way behind it.
    EXPECT_EQ(tracker.track(at(0), box, v, 1).from.m3, (Vec3{0, 0, 0}));
    const GibCar next = tracker.track(at(-1), box, v, 1);
    EXPECT_EQ(next.from.m3, (Vec3{0, 0, 0}));
    EXPECT_EQ(next.frame.m3, (Vec3{0, 0, -1}));
    // Reset (another generation), and put far away: no sweep.
    EXPECT_EQ(tracker.track(at(-3), box, v, 2).from.m3, (Vec3{0, 0, -3}));
    EXPECT_EQ(tracker.track(at(-400), box, v, 2).from.m3, (Vec3{0, 0, -400}));
    tracker.reset();
    EXPECT_EQ(tracker.track(at(-401), box, v, 2).from.m3, (Vec3{0, 0, -401}));
}

// --- Cutting a pedestrian up ----------------------------------------------------------

TEST(PedGibsCut, BonesGoToTheirParts) {
    const auto type = figure();
    const std::array<std::pair<const char*, GibPart>, 10> expected{{{"root", GibPart::Pelvis},
                                                                    {"spine", GibPart::Chest},
                                                                    {"head", GibPart::Head},
                                                                    {"clavicle_l", GibPart::Chest},
                                                                    {"shoulder_r", GibPart::UpperArmR},
                                                                    {"wrist_l", GibPart::ForearmL},
                                                                    {"hip_l", GibPart::ThighL},
                                                                    {"ankle_r", GibPart::CalfR},
                                                                    {"knee_l", GibPart::CalfL},
                                                                    {"neck", GibPart::Head}}};
    for (const auto& [name, part] : expected)
        EXPECT_EQ(gibPartOf(type.skeleton, static_cast<std::size_t>(type.skeleton.find(name))), part) << name;
}

TEST(PedGibsCut, UnknownBonesFollowTheirParents) {
    asset::Skeleton s;
    auto bone = [&](const char* name, int parent) {
        asset::Skeleton::Bone b;
        b.name = name;
        b.parent = parent;
        s.bones.push_back(b);
    };
    bone("wrist_l", -1);
    bone("finger", 0);
    bone("nail", 1);
    bone("tail", -1);
    bone("loop", 5); // broken data: a ring of parents
    bone("ring", 4);
    EXPECT_EQ(gibPartOf(s, 2), GibPart::ForearmL);
    EXPECT_EQ(gibPartOf(s, 3), GibPart::Chest);
    EXPECT_EQ(gibPartOf(s, 4), GibPart::Chest);
    EXPECT_EQ(gibPartOf(s, 99), GibPart::Chest);
}

TEST(PedGibsCut, EveryTriangleGoesToOnePartFromBothSides) {
    const auto type = figure();
    const auto bones = standing({3, 0, -7});
    const auto parts = PedGibs::cutUp(type, 0, bones);
    std::size_t triangles = 0;
    for (std::size_t p = 0; p < kGibParts; ++p) {
        ASSERT_TRUE(parts.meshes[p]) << p;
        const GibMesh& m = *parts.meshes[p];
        EXPECT_EQ(m.indices.size() % 6, 0u);
        triangles += m.indices.size() / 6;
        Aabb box;
        for (const auto& v : m.vertices) {
            EXPECT_LE(v.position.mag(), m.reach + 1.0e-5f);
            box.expand(v.position);
        }
        EXPECT_NEAR(box.center().mag(), 0.0f, 1.0e-5f); // about its middle
        for (std::uint32_t i : m.indices)
            ASSERT_LT(i, m.vertices.size());
    }
    EXPECT_EQ(triangles, type.mesh.indices.size() / 3);
}

TEST(PedGibsCut, SkipsWhatTheDataBreaks) {
    auto type = figure();
    type.mesh.vertices[0].bone = 99;          // no such bone
    type.mesh.indices[3] = 12345;             // no such vertex
    type.mesh.materials[0].indexCount += 300; // past the end
    const auto parts = PedGibs::cutUp(type, -1, standing({0, 0, 0}));
    std::size_t triangles = 0;
    for (const auto& m : parts.meshes)
        triangles += m ? m->indices.size() / 6 : 0;
    EXPECT_EQ(triangles, type.mesh.indices.size() / 3 - 2);
    // Fewer bones than the skeleton has, or none.
    EXPECT_NO_FATAL_FAILURE((void)PedGibs::cutUp(type, 0, standing({0, 0, 0}, 4)));
    for (const auto& m : PedGibs::cutUp(type, 0, {}).meshes)
        EXPECT_FALSE(m);
}

// --- The burst ------------------------------------------------------------------------

TEST(PedGibs, BurstsIntoPiecesAndBlood) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    EXPECT_TRUE(gibs.empty());
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -15});
    EXPECT_FALSE(gibs.empty());
    EXPECT_GE(gibs.gibs().size(), kGibParts);
    EXPECT_GT(gibs.drops().size(), 50u);
    EXPECT_FALSE(gibs.mist().empty());
    ASSERT_EQ(gibs.pools().size(), 1u);
    for (const Vec3& p : gibs.pools()[0].points)
        EXPECT_NEAR(p.y, 0.0f, 0.05f); // on the ground
    // On with the car, and up.
    Vec3 mean;
    for (const auto& g : gibs.gibs())
        mean += g.velocity * (1.0f / static_cast<float>(gibs.gibs().size()));
    EXPECT_LT(mean.z, -4.0f);
    EXPECT_GT(mean.y, 0.5f);
}

TEST(PedGibs, TheFasterTheHitTheFartherTheyFly) {
    auto spread = [](float speed) {
        PedGibs gibs;
        gibs.setProbe(flatGround);
        gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -speed});
        run(gibs, 3.0f);
        float far = 0.0f;
        for (const auto& g : gibs.gibs())
            far = std::max(far, g.transform.m3.mag());
        return far;
    };
    EXPECT_GT(spread(25.0f), spread(6.0f));
    EXPECT_LT(spread(300.0f), 200.0f); // a limit to it
}

TEST(PedGibs, PiecesComeToRestOnTheGroundLyingDown) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    run(gibs, 8.0f);
    ASSERT_FALSE(gibs.gibs().empty());
    for (const auto& g : gibs.gibs()) {
        EXPECT_TRUE(g.resting);
        EXPECT_GT(g.transform.m3.y, 0.0f);
        EXPECT_LT(g.transform.m3.y, 0.35f);
        EXPECT_LT(std::abs(g.transform.transformDir(g.mesh->axis).y), 0.1f);
        // Still the piece it was: neither stretched nor skewed.
        EXPECT_NEAR(g.transform.m0.mag(), 1.0f, 1.0e-3f);
        EXPECT_NEAR(g.transform.m1.dot(g.transform.m2), 0.0f, 1.0e-3f);
    }
    EXPECT_GT(gibs.splats().size(), 20u);
    for (const auto& s : gibs.splats()) {
        EXPECT_NEAR(s.position.y, 0.0f, 0.05f);
        EXPECT_NEAR(s.u.dot(s.normal), 0.0f, 1.0e-3f);
        EXPECT_NEAR(s.u.dot(s.v), 0.0f, 1.0e-3f);
    }
    EXPECT_TRUE(gibs.drops().empty());
    EXPECT_TRUE(gibs.mist().empty());
}

TEST(PedGibs, BloodHitsWallsFromEitherSide) {
    // A wall across the way at z = -3, its normal facing away from the blood.
    PedGibs gibs;
    gibs.setProbe([](const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) {
        if (from.z <= -3.0f || to.z > -3.0f)
            return flatGround(from, to, point, normal);
        point = lerp(from, to, (from.z + 3.0f) / (from.z - to.z));
        normal = {0, 0, -1};
        return true;
    });
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -20});
    run(gibs, 2.0f);
    const auto walls = std::ranges::count_if(gibs.splats(), [](const auto& s) { return s.normal.z > 0.9f; });
    EXPECT_GT(walls, 5);
    for (const auto& g : gibs.gibs())
        EXPECT_GT(g.transform.m3.z, -3.0f);
}

TEST(PedGibs, EverythingGoesInTheEnd) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    // The pieces shrink away over their last second, and never before it.
    bool shrinking = false;
    for (int i = 0; i < 24 * 60; ++i) {
        gibs.update(1, {});
        for (const auto& g : gibs.gibs()) {
            EXPECT_EQ(g.scale() < 1.0f, g.age > g.life - 1.0f);
            shrinking = shrinking || (g.scale() > 0.0f && g.scale() < 1.0f);
        }
    }
    EXPECT_TRUE(shrinking);
    EXPECT_TRUE(gibs.gibs().empty()); // 24 s at most
    EXPECT_FALSE(gibs.splats().empty());
    // The stains fade over their last six, and go.
    bool fading = false;
    for (int i = 0; i < 40 * 60; ++i) {
        gibs.update(1, {});
        for (const auto& s : gibs.splats())
            fading = fading || (s.alpha() > 0.0f && s.alpha() < 1.0f);
    }
    EXPECT_TRUE(fading);
    EXPECT_TRUE(gibs.empty());
}

TEST(PedGibs, WithoutGroundTheyFallOutOfSightAndGo) {
    PedGibs gibs; // no probe at all
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    EXPECT_TRUE(gibs.pools().empty());
    run(gibs, 1.0f);
    EXPECT_TRUE(gibs.splats().empty());
    run(gibs, 60.0f);
    EXPECT_TRUE(gibs.empty());
}

TEST(PedGibs, KeepsToItsLimits) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    const auto type = figure();
    for (int i = 0; i < 120; ++i) {
        gibs.explode(type, 0, standing({static_cast<float>(i), 0, 0}), {0, 0, -12});
        gibs.update(6, {});
        ASSERT_LE(gibs.gibs().size(), PedGibs::kMaxGibs);
        ASSERT_LE(gibs.drops().size(), PedGibs::kMaxDrops);
        ASSERT_LE(gibs.mist().size(), PedGibs::kMaxMist);
        ASSERT_LE(gibs.splats().size(), PedGibs::kMaxSplats);
        ASSERT_LE(gibs.pools().size(), PedGibs::kMaxPools);
    }
    EXPECT_EQ(gibs.pools().size(), PedGibs::kMaxPools);
    EXPECT_EQ(gibs.splats().size(), PedGibs::kMaxSplats);
}

TEST(PedGibs, TheSameHitsGiveTheSameMess) {
    auto play = [](PedGibs& gibs) {
        gibs.explode(figure(), 0, standing({0, 0, 0}), {3, 0, -14});
        run(gibs, 1.0f);
        Vec3 sum;
        for (const auto& g : gibs.gibs())
            sum += g.transform.m3;
        return sum;
    };
    PedGibs a, b;
    a.setProbe(flatGround);
    b.setProbe(flatGround);
    const Vec3 first = play(a);
    EXPECT_EQ(first, play(b));
    // A restart starts the stream again.
    a.reset();
    EXPECT_TRUE(a.empty());
    EXPECT_EQ(first, play(a));
}

TEST(PedGibs, BadNumbersAreRefused) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({nan, 0, 0}), {0, 0, -10});
    gibs.explode(figure(), 0, standing({0, 0, 0}), {nan, 0, 0});
    gibs.explode(figure(), 0, {}, {0, 0, -10});
    EXPECT_TRUE(gibs.empty());
    // A probe that answers nonsense hits nothing.
    gibs.setProbe([nan](const Vec3&, const Vec3&, Vec3& point, Vec3& normal) {
        point = {nan, nan, nan};
        normal = {};
        return true;
    });
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    run(gibs, 1.0f);
    EXPECT_TRUE(gibs.splats().empty());
    for (const auto& g : gibs.gibs())
        EXPECT_TRUE(std::isfinite(g.transform.m3.y));
}

TEST(PedGibs, TheCarKicksWhatItDrivesInto) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -3});
    run(gibs, 8.0f);
    ASSERT_TRUE(std::ranges::all_of(gibs.gibs(), [](const auto& g) { return g.resting; }));
    // A low car on through them at 20 m/s; parked, it moves nothing far.
    float z = 12.0f;
    float fastest = 0.0f;
    for (int i = 0; i < 90; ++i, z -= 20.0f * kFrame) {
        ASSERT_FALSE(gibs.gibs().empty());
        GibCar car = carAt({0, 0, z + 20.0f * kFrame}, {0, 0, z}, {0, 0, -20});
        car.box.min.y = 0.0f;
        gibs.update(1, {&car, 1});
        for (const auto& g : gibs.gibs())
            fastest = std::max(fastest, -g.velocity.z);
    }
    EXPECT_GT(fastest, 15.0f);
    EXPECT_LT(fastest, 60.0f);
    for (const auto& g : gibs.gibs())
        EXPECT_GT(g.transform.m3.y, -0.05f); // never pushed into the ground
}

TEST(PedGibs, DrawnBetweenItsLastTwoUpdates) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({0, 1, 0}), {0, 0, -15});
    gibs.update(1, {});
    gibs.setAlpha(0.5f); // half of the next sample run
    for (const auto& g : gibs.gibs()) {
        const Vec3 d = gibs.drawn(g).m3;
        const Vec3 half = lerp(g.previous.m3, g.transform.m3, 0.5f);
        EXPECT_NEAR(d.dist(half), 0.0f, 0.02f);
    }
}

// A road under a deck (the city's probe geometry is two-sided): what flies
// up bounces off the deck's underside and comes down on the road again.
TEST(PedGibs, PiecesNeverGoUpThroughACeiling) {
    for (const float deck : {2.5f, 3.0f, 4.0f}) {
        PedGibs gibs;
        gibs.setProbe([deck](const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) {
            // The nearer of the road (y 0) and the deck's underside.
            float best = 2.0f;
            for (const float y : {0.0f, deck}) {
                if ((from.y - y) * (to.y - y) > 0.0f || from.y == to.y)
                    continue;
                const float t = (from.y - y) / (from.y - to.y);
                if (t >= 0.0f && t <= 1.0f && t < best) {
                    best = t;
                    point = lerp(from, to, t);
                    point.y = y;
                    normal = {0, y == 0.0f ? 1.0f : -1.0f, 0};
                }
            }
            return best <= 1.0f;
        });
        for (int i = 0; i < 20; ++i)
            gibs.explode(figure(), 0, standing({static_cast<float>(i) * 3.0f, 0, 0}),
                         {0, 0, -15.0f - static_cast<float>(i) * 2.0f});
        for (int i = 0; i < 6 * 60; ++i) {
            gibs.update(1, {});
            for (const auto& g : gibs.gibs())
                ASSERT_LT(g.transform.m3.y, deck) << "deck " << deck;
        }
    }
}

// Lying down, a piece rests on its lowest corner, whatever its radius says.
TEST(PedGibs, PiecesLieOnTheGround) {
    PedGibs gibs;
    gibs.setProbe(flatGround);
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    run(gibs, 8.0f);
    ASSERT_FALSE(gibs.gibs().empty());
    for (const auto& g : gibs.gibs()) {
        ASSERT_TRUE(g.resting);
        float low = 1.0e30f;
        for (const auto& v : g.mesh->vertices)
            low = std::min(low, g.transform.transform(v.position).y);
        EXPECT_NEAR(low, 0.0f, 1.0e-3f);
    }
}

// A car on its roof (or its side) pushes what it slides over out sideways or
// up, never into the road.
TEST(PedGibs, AnUpsetCarNeverPushesPiecesIntoTheRoad) {
    for (const float roll : {kPi, kHalfPi, 0.14f}) {
        PedGibs gibs;
        gibs.setProbe(flatGround);
        gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -3});
        run(gibs, 8.0f);
        float z = 6.0f;
        for (int i = 0; i < 120; ++i, z -= 5.0f * kFrame) {
            // The box's top (in its own frame) on the road.
            GibCar car;
            car.frame = Mat34::rotationZ(roll);
            car.frame.m3 = Vec3{0, 0, z} - car.frame.transformDir({0, 0.75f, 0});
            car.from = car.frame;
            car.from.m3.z += 5.0f * kFrame;
            car.box = Aabb{{-1.0f, -0.75f, -2.5f}, {1.0f, 0.75f, 2.5f}};
            car.velocity = {0, 0, -5};
            gibs.update(1, {&car, 1});
        }
        run(gibs, 3.0f);
        for (const auto& g : gibs.gibs())
            EXPECT_GT(g.transform.m3.y, -0.05f) << "roll " << roll;
    }
}

// Two updates after the burst the car pushes what is still in it out, unless
// it is out within an update anyway.
TEST(PedGibs, PiecesDoNotLingerInTheCar) {
    for (const float speed : {10.0f, 25.0f, 45.0f}) {
        PedGibs gibs;
        gibs.setProbe(flatGround);
        const Vec3 v{0, 0, -speed};
        // The pedestrian half a metre inside the car's front (z -2.5 in its frame).
        float z = 2.0f;
        gibs.explode(figure(), 0, standing({0, 0, 0}), v);
        int longest = 0;
        std::vector<int> run(gibs.gibs().size());
        for (int i = 0; i < 60; ++i, z -= speed * kFrame) {
            GibCar car = carAt({0, 0, z + speed * kFrame}, {0, 0, z}, v);
            gibs.update(1, {&car, 1});
            ASSERT_EQ(gibs.gibs().size(), run.size());
            for (std::size_t k = 0; k < run.size(); ++k) {
                const Vec3 at = car.frame.untransform(gibs.gibs()[k].transform.m3);
                const bool inside = at.x > car.box.min.x && at.x < car.box.max.x && at.y > car.box.min.y &&
                                    at.y < car.box.max.y && at.z > car.box.min.z && at.z < car.box.max.z;
                run[k] = inside ? run[k] + 1 : 0;
                longest = std::max(longest, run[k]);
            }
        }
        // The two updates of grace and one more.
        EXPECT_LE(longest, 4) << speed << " m/s";
    }
}

// The pieces are drawn at the physics' alpha, as the car is: whatever the
// phase, none is drawn inside the car it was just kicked out of.
TEST(PedGibs, DrawnInStepWithTheCar) {
    for (const float alpha : {0.15f, 0.5f, 0.85f})
        for (const Vec3 v : {Vec3{0, 0, -30}, Vec3{30, 0, 0}}) {
            PedGibs gibs;
            gibs.setProbe(flatGround);
            // The pedestrian a little inside the car's front or side.
            Vec3 at = v.z != 0.0f ? Vec3{0, 0, 2.2f} : Vec3{-0.8f, 0, 0};
            gibs.explode(figure(), 0, standing({0, 0, 0}), v);
            std::vector<int> run(gibs.gibs().size());
            int longest = 0;
            for (int i = 0; i < 40; ++i) {
                const Vec3 next = at + v * kFrame;
                GibCar car = carAt(at, next, v);
                at = next;
                gibs.setAlpha(alpha);
                gibs.update(1, {&car, 1});
                // The car as drawn: between its last two samples.
                const Mat34 shown = blendTransform(car.from, car.frame, alpha);
                ASSERT_EQ(gibs.gibs().size(), run.size());
                for (std::size_t k = 0; k < run.size(); ++k) {
                    const Vec3 p = shown.untransform(gibs.drawn(gibs.gibs()[k]).m3);
                    const bool inside = p.x > car.box.min.x && p.x < car.box.max.x && p.y > car.box.min.y &&
                                        p.y < car.box.max.y && p.z > car.box.min.z && p.z < car.box.max.z;
                    run[k] = inside ? run[k] + 1 : 0;
                    longest = std::max(longest, run[k]);
                }
            }
            // The two updates of grace, the one that kicks it out, and the
            // drawing's blend back towards where it was.
            EXPECT_LE(longest, 4) << "alpha " << alpha << " v " << v.x << "," << v.z;
        }
}

// A car sliding sideways at a low frame rate: pieces trailing it are tested
// where the car stands after each update, not where it ends the frame.
TEST(PedGibs, PiecesDoNotLingerInASlidingCarAtLowFrameRates) {
    for (const float fps : {20.0f, 30.0f}) {
        PedGibs gibs;
        gibs.setProbe(flatGround);
        const float speed = 35.0f, dt = 1.0f / fps;
        const Vec3 v{speed, 0, 0};
        // The car's left side (x -1 in its frame) just past the pedestrian.
        float x = 0.8f;
        gibs.explode(figure(), 0, standing({0, 0, 0}), v);
        std::vector<int> run(gibs.gibs().size());
        int longest = 0;
        for (int i = 0; i < static_cast<int>(fps); ++i, x += speed * dt) {
            GibCar car = carAt({x - speed * dt, 0, 0}, {x, 0, 0}, v);
            gibs.update(static_cast<int>(60.0f / fps + 0.5f), {&car, 1});
            ASSERT_EQ(gibs.gibs().size(), run.size());
            for (std::size_t k = 0; k < run.size(); ++k) {
                const Vec3 at = car.frame.untransform(gibs.gibs()[k].transform.m3);
                const bool inside = at.x > car.box.min.x && at.x < car.box.max.x && at.y > car.box.min.y &&
                                    at.y < car.box.max.y && at.z > car.box.min.z && at.z < car.box.max.z;
                run[k] = inside ? run[k] + 1 : 0;
                longest = std::max(longest, run[k]);
            }
        }
        EXPECT_LE(longest, 1) << fps << " fps";
    }
}

// A pedestrian diving through a wall (a facade's bound) bursts on the car's
// side of it.
TEST(PedGibs, OneDivingThroughAWallBurstsOnTheCarsSide) {
    // Two-sided, as the city's probe geometry: a wall at x = 0 over a road.
    const auto city = [](const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) {
        float best = 2.0f;
        if ((from.x < 0.0f) != (to.x < 0.0f) && from.x != to.x) {
            best = from.x / (from.x - to.x);
            point = lerp(from, to, best);
            point.x = 0.0f;
            normal = {-1, 0, 0};
        }
        if ((from.y < 0.0f) != (to.y < 0.0f) && from.y != to.y) {
            const float t = from.y / (from.y - to.y);
            if (t < best) {
                best = t;
                point = lerp(from, to, t);
                point.y = 0.0f;
                normal = {0, 1, 0};
            }
        }
        return best <= 1.0f;
    };
    PedGibs gibs;
    gibs.setProbe(city);
    // Most of the body already through it, the car on the near side.
    std::vector<Mat34> bones;
    for (int i = 0; i < 19; ++i)
        bones.push_back(Mat34::translation(
            {0.06f * static_cast<float>(i % 7) - 0.12f, 0.1f * static_cast<float>(i) * 0.9f, 0.0f}));
    gibs.explode(figure(), 0, bones, {6, 0, 0}, Vec3{-1.6f, 0.8f, 0.0f});
    ASSERT_FALSE(gibs.gibs().empty());
    for (const auto& g : gibs.gibs())
        EXPECT_LT(g.transform.m3.x, 0.0f);
    for (const auto& d : gibs.drops())
        EXPECT_LT(d.position.x, 0.0f);
    // Without the car's side the body's middle decides, as before.
    PedGibs alone;
    alone.setProbe(city);
    alone.explode(figure(), 0, bones, {6, 0, 0});
    EXPECT_TRUE(std::ranges::any_of(alone.gibs(), [](const auto& g) { return g.transform.m3.x > 0.0f; }));
}

// One lying on the road, its bones a little under it (or on a slope): every
// piece starts above the road, and none falls through it.
TEST(PedGibs, PiecesBornUnderTheRoadComeUpOnIt) {
    // The city's probe geometry is two-sided.
    const auto road = [](const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) {
        if ((from.y < 0.0f) == (to.y < 0.0f) || from.y == to.y)
            return false;
        point = lerp(from, to, from.y / (from.y - to.y));
        point.y = 0.0f;
        normal = {0, 1, 0};
        return true;
    };
    PedGibs gibs;
    gibs.setProbe(road);
    std::vector<Mat34> lying;
    for (int i = 0; i < 19; ++i)
        lying.push_back(
            Mat34::translation({0.1f * static_cast<float>(i % 5), 0.04f * static_cast<float>(i / 5) - 0.12f,
                                0.12f * static_cast<float>(i)}));
    for (int i = 0; i < 10; ++i)
        gibs.explode(figure(), 0, lying, {0, 0, -6.0f - static_cast<float>(i) * 3.0f});
    for (const auto& g : gibs.gibs())
        EXPECT_GE(g.transform.m3.y, 0.0f);
    for (const auto& d : gibs.drops())
        EXPECT_GE(d.position.y, 0.0f);
    run(gibs, 6.0f);
    ASSERT_FALSE(gibs.gibs().empty());
    for (const auto& g : gibs.gibs())
        EXPECT_GT(g.transform.m3.y, 0.0f);
}

// The lumps, bones and eyes: closed, facing outwards.
TEST(PedGibs, ThePiecesFaceOutwards) {
    PedGibs gibs;
    gibs.explode(figure(), 0, standing({0, 0, 0}), {0, 0, -10});
    std::set<const GibMesh*> seen;
    for (std::size_t i = kGibParts; i < gibs.gibs().size(); ++i)
        seen.insert(gibs.gibs()[i].mesh.get());
    EXPECT_EQ(seen.size(), 6u); // four lumps, the bone, the eye
    for (const GibMesh* m : seen) {
        float volume = 0.0f;
        for (std::size_t i = 0; i + 2 < m->indices.size(); i += 3) {
            const Vec3& a = m->vertices[m->indices[i]].position;
            const Vec3& b = m->vertices[m->indices[i + 1]].position;
            const Vec3& c = m->vertices[m->indices[i + 2]].position;
            volume += a.dot(b.cross(c)) / 6.0f;
        }
        EXPECT_GT(volume, 0.0f);
    }
}

TEST(PedGibs, PicturesAreClearAtTheRimOnEveryLevel) {
    for (int p = 0; p < static_cast<int>(GibPicture::Count); ++p) {
        const auto levels = makeGibPictureLevels(static_cast<GibPicture>(p));
        ASSERT_FALSE(levels.empty());
        EXPECT_EQ(levels.front().pixels, makeGibPicture(static_cast<GibPicture>(p)).pixels);
        for (std::size_t l = 0; l < levels.size(); ++l) {
            const render::Image& image = levels[l];
            ASSERT_EQ(image.width, levels.front().width >> l);
            ASSERT_GE(image.width, 8u);
            ASSERT_EQ(image.pixels.size(), static_cast<std::size_t>(image.width) * image.height * 4);
            auto alpha = [&](std::uint32_t x, std::uint32_t y) {
                return image.pixels[(static_cast<std::size_t>(y) * image.width + x) * 4 + 3];
            };
            for (std::uint32_t i = 0; i < image.width; ++i) {
                EXPECT_EQ(alpha(i, 0), 0);
                EXPECT_EQ(alpha(0, i), 0);
                EXPECT_EQ(alpha(i, image.height - 1), 0);
                EXPECT_EQ(alpha(image.width - 1, i), 0);
            }
            EXPECT_GT(alpha(image.width / 2, image.height / 2), 100) << p << " level " << l;
        }
    }
}

// --- With the game's own pedestrians -------------------------------------------------------

TEST(PedGibs, RetailPedestriansComeApart) {
    MM2_REQUIRE_GAME_DATA();
    const auto& vfs = *test::gameData();
    for (const char* name : {"pedmodel_man", "pedmodel_woman", "pedmodel_manw", "pedmodel_womanw"}) {
        std::string error;
        auto type = asset::loadPedType(name, [&](std::string_view p) { return vfs.readAll(p); }, &error);
        ASSERT_TRUE(type) << name << ": " << error;
        asset::normalizePedRoots(*type);
        std::vector<Mat34> bones;
        asset::posePed(type->skeleton, type->animation("WALK"), 3.0f, bones);
        const auto parts = PedGibs::cutUp(*type, 1, bones);
        std::size_t triangles = 0;
        for (std::size_t p = 0; p < kGibParts; ++p) {
            ASSERT_TRUE(parts.meshes[p]) << name << " part " << p;
            triangles += parts.meshes[p]->indices.size() / 6;
            EXPECT_LT(parts.meshes[p]->reach, 0.9f) << name << " part " << p;
            EXPECT_GT(parts.meshes[p]->reach, 0.05f) << name << " part " << p;
        }
        EXPECT_EQ(triangles, type->mesh.indices.size() / 3) << name;
        // Head over chest over pelvis over calves.
        const auto y = [&](GibPart part) { return parts.centers[static_cast<std::size_t>(part)].y; };
        EXPECT_GT(y(GibPart::Head), y(GibPart::Chest)) << name;
        EXPECT_GT(y(GibPart::Chest), y(GibPart::Pelvis)) << name;
        EXPECT_GT(y(GibPart::Pelvis), y(GibPart::CalfL)) << name;
    }
}
