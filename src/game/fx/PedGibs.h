/*
    OpenMM2 - exploding pedestrians (the PED GIBS option).
*/
#pragma once

// OpenMM2 only, off by default. MM2's pedestrians dive out of the way and
// nothing in it can hit them (aiPedestrian has no collision: a car drives
// through one that did not get clear). With the option on, a pedestrian the
// player's car runs into bursts: its own model comes apart limb by limb, and
// with it fly meat, bones and blood, which stains the ground and the walls.
//
// Presentation only: it takes the pedestrian off the streets
// (ai::Pedestrians::remove) and is otherwise read by nothing, the car
// included. It draws from its own random stream.

#include "asset/Ped.h"
#include "core/Math.h"
#include "game/fx/Particles.h"
#include "game/fx/Random.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace mm2::game::fx {

// What hits pedestrians and kicks their pieces about: a car's (or its
// trailer's) collision box, as it stood at the last look and as it stands.
struct GibCar {
    Mat34 from;    // the box's frame at the last look
    Mat34 frame;   // and now
    Aabb box;      // in that frame
    Vec3 velocity; // m/s, world
};

// The slowest car that bursts a pedestrian (m/s; about 6 mph): one creeping
// past pushes through, as in MM2.
inline constexpr float kGibSpeed = 2.5f;

// Whether `car` hit a pedestrian whose skeleton stands at `bones` (world):
// a bone was inside the box (12 cm larger on every side, and 0.62 m below
// it) at some time since the last look.
bool hitsPedestrian(const GibCar& car, std::span<const Mat34> bones);

// A GibCar per frame for one body: keeps where its frame stood. A body that
// was put somewhere (another `generation`, or a move no car makes in a
// frame) has not swept the way there.
class GibCarTracker {
public:
    GibCar track(const Mat34& frame, const Aabb& box, const Vec3& velocity, std::uint32_t generation);
    void reset() { m_frame.reset(); }

private:
    std::optional<Mat34> m_frame;
    std::uint32_t m_generation = 0;
};

// The pieces a pedestrian comes apart into.
enum class GibPart : std::uint8_t {
    Head,
    Chest,
    Pelvis,
    UpperArmL,
    UpperArmR,
    ForearmL,
    ForearmR,
    ThighL,
    ThighR,
    CalfL,
    CalfR,
    Count,
};
inline constexpr std::size_t kGibParts = static_cast<std::size_t>(GibPart::Count);

// The part a bone belongs to, by its name in anim/*.skel (that of its nearest
// named ancestor for any other bone; the chest without one).
GibPart gibPartOf(const asset::Skeleton& skeleton, std::size_t bone);

// A piece's model, about its middle.
struct GibMesh {
    struct Vertex {
        Vec3 position, normal;
        std::uint32_t color = 0xFFFFFFFFu; // render::packColor
    };
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // triangles, counter-clockwise from outside
    float radius = 0.1f;                // half its smallest side: about how high it flies off the ground
    float reach = 0.1f;                 // its farthest vertex
    Vec3 axis{0, 1, 0};                 // along its longest side
};

class PedGibs {
public:
    // The most there is of each at a time; the oldest goes for a new one.
    static constexpr std::size_t kMaxGibs = 400;
    static constexpr std::size_t kMaxDrops = 900;
    static constexpr std::size_t kMaxMist = 96;
    static constexpr std::size_t kMaxSplats = 1200;
    static constexpr std::size_t kMaxPools = 40;

    // A pool's grid, so that it follows curbs and slopes: kPoolCells squares
    // a side.
    static constexpr int kPoolCells = 4;
    static constexpr int kPoolPoints = (kPoolCells + 1) * (kPoolCells + 1);

    struct Gib {
        std::shared_ptr<const GibMesh> mesh;
        Mat34 previous, transform; // before and after the last update
        Vec3 velocity, spin;       // m/s; rad/s about the world's axes
        float bounce = 0.25f;      // speed kept along the ground's normal
        float age = 0.0f, life = 20.0f;
        float drip = 0.0f; // until it sheds its next drop (s); spent once it lies
        bool resting = false;
        // Its size now: it shrinks away over its last second.
        float scale() const;
    };
    struct Drop {
        Vec3 position, velocity;
        float radius = 0.03f;
        float age = 0.0f, life = 3.0f;
        std::uint32_t color = 0xFFFFFFFFu;
    };
    struct Mist {
        Vec3 position, velocity;
        float radius = 0.3f, growth = 1.0f; // m; m/s
        float age = 0.0f, life = 0.6f;
    };
    // A stain, flat on what the blood hit: its middle and half its sides.
    struct Splat {
        Vec3 position, normal, u, v;
        float age = 0.0f, life = 40.0f;
        std::uint32_t color = 0xFFFFFFFFu;
        float alpha() const; // 0..1: it fades over its last seconds
    };
    // A puddle spreading under where a pedestrian was hit.
    struct Pool {
        std::array<Vec3, kPoolPoints> points;
        Vec3 normal;
        float age = 0.0f, life = 45.0f, spread = 2.0f;
        std::uint32_t color = 0xFFFFFFFFu;
        float alpha() const;
        float size() const; // the share of the grid it covers, 0..1
    };

    // A segment against the city: the nearest hit and the surface's normal.
    using Probe = std::function<bool(const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal)>;

    PedGibs();

    void setProbe(Probe probe) { m_probe = std::move(probe); }
    // Everything gone, and the random stream at its start (a race restart).
    void reset();
    bool empty() const;

    // A pedestrian (its type and clothing variant, its posed skeleton in the
    // world) hit by a car at `velocity` bursts. `hitter`: a point inside what
    // hit it (the car's box), so that what is on the car's side of a wall
    // the pedestrian is diving through stays there.
    void explode(const asset::PedType& type, int variant, std::span<const Mat34> bones, const Vec3& velocity,
                 std::optional<Vec3> hitter = std::nullopt);
    // Runs `samples` updates of kStep: the physics samples of the frame
    // (phys::World::advanceFixed's count), so that the pieces move in step
    // with the cars. `cars` kick the pieces they drive into, update i of n
    // with each car i / n of the way from GibCar::from (before the frame's
    // samples) to frame (after them).
    void update(int samples, std::span<const GibCar> cars);
    // The share of a sample the physics has not run yet (World::
    // interpolationAlpha): the pieces and the spray are drawn that far
    // between their last two updates, as the cars are (game::StepHistory).
    void setAlpha(float alpha) { m_alpha = clampf(alpha, 0.0f, 1.0f); }

    const std::vector<Gib>& gibs() const { return m_gibs; }
    const std::vector<Drop>& drops() const { return m_drops; }
    const std::vector<Mist>& mist() const { return m_mist; }
    const std::vector<Splat>& splats() const { return m_splats; }
    const std::vector<Pool>& pools() const { return m_pools; }
    // The physics' sample, which the updates follow.
    static constexpr float kStep = 1.0f / 60.0f;
    // How far back (s) from the last update to draw.
    float behind() const { return (1.0f - m_alpha) * kStep; }
    // Where to draw a piece: between its last two updates.
    Mat34 drawn(const Gib& gib) const;

    // The parts of a posed pedestrian: every triangle of its model in the
    // part most of its corners belong to, with its inside painted as flesh.
    // Null for a part without triangles. `centers`: where each stands.
    struct Parts {
        std::array<std::shared_ptr<GibMesh>, kGibParts> meshes;
        std::array<Vec3, kGibParts> centers;
    };
    static Parts cutUp(const asset::PedType& type, int variant, std::span<const Mat34> bones);

private:
    void step(float dt, std::span<const GibCar> cars);
    void stepGib(Gib& gib, float dt, std::span<const GibCar> cars);
    void fly(Gib& gib, float dt);
    bool kick(Gib& gib, const GibCar& car);
    // The piece added, until the next one is (null: refused).
    Gib* addGib(std::shared_ptr<const GibMesh> mesh, const Vec3& position, const Vec3& velocity, float bounce,
                float life);
    void addDrop(const Vec3& position, const Vec3& velocity, float radius);
    void addSplat(const Vec3& position, const Vec3& normal, const Vec3& along, float radius);
    void addPool(const Vec3& position, float radius);
    bool probe(const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) const;
    float range(float lo, float hi) { return lo + (hi - lo) * m_rand.frand(); }
    Vec3 direction(); // a random unit vector
    std::uint32_t blood();

    Probe m_probe;
    std::vector<Gib> m_gibs;
    std::vector<Drop> m_drops;
    std::vector<Mist> m_mist;
    std::vector<Splat> m_splats;
    std::vector<Pool> m_pools;
    std::vector<std::shared_ptr<const GibMesh>> m_meat;
    std::shared_ptr<const GibMesh> m_bone, m_eye;
    float m_alpha = 1.0f;
    std::vector<GibCar> m_stepCars; // update(): the cars at one update's end
    Rand m_rand;
};

} // namespace mm2::game::fx
