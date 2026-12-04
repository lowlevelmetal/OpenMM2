// OpenMM2 only (the PED GIBS option): MM2 has nothing like it. See PedGibs.h
// and docs/effects.md, "Exploding pedestrians".
#include "game/fx/PedGibs.h"

#include "core/Libm.h"
#include "game/Interpolation.h"
#include "phys/Constants.h"
#include "render/Types.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace mm2::game::fx {
namespace {

static_assert(PedGibs::kStep == phys::kFixedSampleStep, "the pieces update on the physics' samples");

constexpr float kGravity = 9.8f;
// How far a bone may be from the car's box: a limb's thickness.
constexpr float kBodyMargin = 0.12f;
// The box reaches this much lower, so that a pedestrian lying in the car's
// way after a dive is run over and not driven across.
constexpr float kUnderCar = 0.5f;
// A car moves no farther between two looks (a tenth of a second at most, see
// FrameClock); farther, it was put there.
constexpr float kMaxSweep = 15.0f;
// The most of the car's speed the pieces take with them (m/s).
constexpr float kMaxCarry = 26.0f;
// A piece just born is left alone by the car round it for two updates (s), so
// that the burst spreads before the car pushes what is in front of it on.
constexpr float kKickGrace = 2.0f * PedGibs::kStep;
// Pieces shrink away over their last second, stains fade over their last six.
constexpr float kShrinkTime = 1.0f;
constexpr float kFadeTime = 6.0f;
// A piece slower than this lies down where it touches the ground (m/s).
constexpr float kRestSpeed = 0.6f;
constexpr float kLift = 0.012f; // stains off the surface (m)
constexpr std::uint32_t kSeed = 0x61B5u;

const Vec3 kFlesh{0.36f, 0.02f, 0.02f};
const Vec3 kBlood{0.46f, 0.01f, 0.01f};

bool finite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::uint32_t pack(const Vec3& c) {
    return render::packColor(Vec4{c, 1.0f});
}

// Adds one to a full store by dropping its oldest.
template <class T>
void push(std::vector<T>& store, T item, std::size_t limit) {
    if (store.size() >= limit)
        store.erase(store.begin(), store.begin() + static_cast<std::ptrdiff_t>(store.size() - limit + 1));
    store.push_back(std::move(item));
}

// A unit vector across the unit vector n.
Vec3 across(const Vec3& n) {
    const Vec3 other = std::abs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    return other.cross(n).normalized();
}

void turn(Mat34& m, const Vec3& axis, float angle) {
    const Vec3 at = m.m3;
    m.m3 = {};
    m = m * Mat34::rotationAxis(axis, angle);
    m.normalize();
    m.m3 = at;
}

// The size of a finished mesh: how it lies and what it reaches.
void measure(GibMesh& mesh) {
    Aabb box;
    float reach2 = 0.0f;
    for (const auto& v : mesh.vertices) {
        box.expand(v.position);
        reach2 = std::max(reach2, v.position.mag2());
    }
    if (!box.valid())
        return;
    const Vec3 half = box.extent();
    mesh.reach = std::sqrt(reach2);
    mesh.radius = clampf(std::min({half.x, half.y, half.z}), 0.02f, 0.2f);
    mesh.axis = half.x >= half.y && half.x >= half.z ? Vec3{1, 0, 0}
                : half.y >= half.z                   ? Vec3{0, 1, 0}
                                                     : Vec3{0, 0, 1};
}

// A unit icosahedron, each of its triangles split into four `splits` times.
void icosphere(int splits, std::vector<Vec3>& points, std::vector<std::uint32_t>& indices) {
    constexpr float a = 0.525731112f, b = 0.850650808f;
    points = {{-a, b, 0},  {a, b, 0},  {-a, -b, 0}, {a, -b, 0}, {0, -a, b},  {0, a, b},
              {0, -a, -b}, {0, a, -b}, {b, 0, -a},  {b, 0, a},  {-b, 0, -a}, {-b, 0, a}};
    indices = {0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11, 1, 5, 9, 5, 11,
               4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3,  9,  4, 3,  4,  2, 3, 2, 6, 3,
               6, 8,  3,  8, 9,  4, 9, 5, 2, 4, 11, 6,  2, 10, 8,  6, 7, 9, 8, 1};
    for (; splits > 0; --splits) {
        std::vector<std::uint32_t> out;
        std::vector<std::pair<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t>> seen;
        auto middle = [&](std::uint32_t p, std::uint32_t q) {
            const auto key = std::minmax(p, q);
            for (const auto& [k, v] : seen)
                if (k.first == key.first && k.second == key.second)
                    return v;
            points.push_back(((points[p] + points[q]) * 0.5f).normalized());
            const auto v = static_cast<std::uint32_t>(points.size() - 1);
            seen.push_back({{key.first, key.second}, v});
            return v;
        };
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            const std::uint32_t p = indices[i], q = indices[i + 1], r = indices[i + 2];
            const std::uint32_t pq = middle(p, q), qr = middle(q, r), rp = middle(r, p);
            for (std::uint32_t k : {p, pq, rp, q, qr, pq, r, rp, qr, pq, qr, rp})
                out.push_back(k);
        }
        indices = std::move(out);
    }
}

// A lump of meat about `size` m across.
std::shared_ptr<const GibMesh> makeMeat(Rand& rand, float size) {
    auto mesh = std::make_shared<GibMesh>();
    std::vector<Vec3> points;
    icosphere(0, points, mesh->indices);
    const float sx = 0.6f + 0.6f * rand.frand();
    const float sy = 0.4f + 0.4f * rand.frand();
    const float sz = 0.7f + 0.7f * rand.frand();
    for (const Vec3& p : points) {
        const float bump = 0.75f + 0.5f * rand.frand();
        const float shade = 0.6f + 0.9f * rand.frand();
        const float pale = 0.12f * rand.frand();
        GibMesh::Vertex v;
        v.position = Vec3{p.x * sx, p.y * sy, p.z * sz} * (0.5f * size * bump);
        v.normal = p;
        v.color = pack({kBlood.x * shade + pale, 0.03f + pale, 0.03f + pale});
        mesh->vertices.push_back(v);
    }
    measure(*mesh);
    return mesh;
}

// A long bone, knobbly at both ends.
std::shared_ptr<const GibMesh> makeBone() {
    auto mesh = std::make_shared<GibMesh>();
    constexpr int kSides = 6;
    constexpr std::array<std::pair<float, float>, 6> rings{{
        {-0.15f, 0.018f},
        {-0.13f, 0.034f},
        {-0.10f, 0.016f},
        {0.10f, 0.016f},
        {0.13f, 0.034f},
        {0.15f, 0.018f},
    }};
    for (const auto& [y, r] : rings)
        for (int s = 0; s < kSides; ++s) {
            const float a = kTwoPi * static_cast<float>(s) / static_cast<float>(kSides);
            GibMesh::Vertex v;
            v.normal = {libm::cos(a), 0.0f, libm::sin(a)};
            v.position = v.normal * r + Vec3{0, y, 0};
            // Torn off at one end.
            v.color = pack(y < -0.12f ? Vec3{0.55f, 0.12f, 0.10f} : Vec3{0.88f, 0.84f, 0.74f});
            mesh->vertices.push_back(v);
        }
    const auto at = [](std::size_t ring, int side) {
        return static_cast<std::uint32_t>(ring * kSides + static_cast<std::size_t>(side % kSides));
    };
    for (std::size_t r = 0; r + 1 < rings.size(); ++r)
        for (int s = 0; s < kSides; ++s)
            for (std::uint32_t i :
                 {at(r, s), at(r + 1, s), at(r, s + 1), at(r, s + 1), at(r + 1, s), at(r + 1, s + 1)})
                mesh->indices.push_back(i);
    for (int s = 1; s + 1 < kSides; ++s) {
        for (std::uint32_t i : {at(0, 0), at(0, s), at(0, s + 1)})
            mesh->indices.push_back(i);
        for (std::uint32_t i :
             {at(rings.size() - 1, 0), at(rings.size() - 1, s + 1), at(rings.size() - 1, s)})
            mesh->indices.push_back(i);
    }
    measure(*mesh);
    return mesh;
}

// An eyeball, looking along -Z.
std::shared_ptr<const GibMesh> makeEye() {
    auto mesh = std::make_shared<GibMesh>();
    std::vector<Vec3> points;
    icosphere(2, points, mesh->indices);
    for (const Vec3& p : points) {
        GibMesh::Vertex v;
        v.position = p * 0.045f;
        v.normal = p;
        v.color = pack(p.z < -0.93f   ? Vec3{0.02f, 0.02f, 0.02f}
                       : p.z < -0.75f ? Vec3{0.15f, 0.35f, 0.75f}
                       : p.z > 0.7f   ? Vec3{0.75f, 0.15f, 0.12f}
                                      : Vec3{0.95f, 0.93f, 0.90f});
        mesh->vertices.push_back(v);
    }
    measure(*mesh);
    return mesh;
}

// Lays the piece's long side down on a surface, by `amount` of the way.
void layDown(PedGibs::Gib& gib, const Vec3& normal, float amount) {
    const Vec3 axis = gib.transform.transformDir(gib.mesh->axis);
    Vec3 flat = axis - normal * axis.dot(normal);
    flat = flat.mag2() < 1.0e-4f ? across(normal) : flat.normalized();
    const Vec3 about = axis.cross(flat);
    const float s = about.mag();
    if (s > 1.0e-4f)
        turn(gib.transform, about * (1.0f / s), libm::atan2(s, axis.dot(flat)) * amount);
}

} // namespace

// --- Hits -------------------------------------------------------------------------

bool hitsPedestrian(const GibCar& car, std::span<const Mat34> bones) {
    if (!car.box.valid() || car.velocity.mag2() < sq(kGibSpeed))
        return false;
    const Vec3 lo = car.box.min - Vec3{kBodyMargin, kBodyMargin + kUnderCar, kBodyMargin};
    const Vec3 hi = car.box.max + Vec3{kBodyMargin, kBodyMargin, kBodyMargin};
    for (const Mat34& bone : bones) {
        // The bone's way through the car's own space, clipped to the box.
        const Vec3 a = car.from.untransform(bone.m3);
        const Vec3 d = car.frame.untransform(bone.m3) - a;
        if (!finite(a) || !finite(d))
            continue;
        float t0 = 0.0f, t1 = 1.0f;
        bool inside = true;
        for (int i = 0; i < 3 && inside; ++i) {
            if (std::abs(d[i]) < 1.0e-6f) {
                inside = a[i] >= lo[i] && a[i] <= hi[i];
                continue;
            }
            float enter = (lo[i] - a[i]) / d[i];
            float leave = (hi[i] - a[i]) / d[i];
            if (enter > leave)
                std::swap(enter, leave);
            t0 = std::max(t0, enter);
            t1 = std::min(t1, leave);
            inside = t0 <= t1;
        }
        if (inside)
            return true;
    }
    return false;
}

GibCar GibCarTracker::track(const Mat34& frame, const Aabb& box, const Vec3& velocity,
                            std::uint32_t generation) {
    GibCar car{frame, frame, box, velocity};
    if (m_frame && m_generation == generation && m_frame->m3.dist2(frame.m3) < sq(kMaxSweep))
        car.from = *m_frame;
    m_frame = frame;
    m_generation = generation;
    return car;
}

// --- Cutting up -------------------------------------------------------------------

GibPart gibPartOf(const asset::Skeleton& skeleton, std::size_t bone) {
    static constexpr std::array<std::pair<std::string_view, GibPart>, 19> kParts{{
        {"root", GibPart::Pelvis},
        {"pelvis", GibPart::Pelvis},
        {"spine", GibPart::Chest},
        {"clavicle_l", GibPart::Chest},
        {"clavicle_r", GibPart::Chest},
        {"neck", GibPart::Head},
        {"head", GibPart::Head},
        {"shoulder_l", GibPart::UpperArmL},
        {"shoulder_r", GibPart::UpperArmR},
        {"elbow_l", GibPart::ForearmL},
        {"elbow_r", GibPart::ForearmR},
        {"wrist_l", GibPart::ForearmL},
        {"wrist_r", GibPart::ForearmR},
        {"hip_l", GibPart::ThighL},
        {"hip_r", GibPart::ThighR},
        {"knee_l", GibPart::CalfL},
        {"knee_r", GibPart::CalfR},
        {"ankle_l", GibPart::CalfL},
        {"ankle_r", GibPart::CalfR},
    }};
    // At most as many steps as there are bones, whatever the parents say.
    for (std::size_t n = 0; n < skeleton.bones.size() && bone < skeleton.bones.size(); ++n) {
        const auto& b = skeleton.bones[bone];
        for (const auto& [name, part] : kParts)
            if (b.name == name)
                return part;
        if (b.parent < 0)
            break;
        bone = static_cast<std::size_t>(b.parent);
    }
    return GibPart::Chest;
}

PedGibs::Parts PedGibs::cutUp(const asset::PedType& type, int variant, std::span<const Mat34> bones) {
    Parts parts;
    std::vector<std::size_t> partOfBone(bones.size());
    for (std::size_t b = 0; b < bones.size(); ++b)
        partOfBone[b] = static_cast<std::size_t>(gibPartOf(type.skeleton, b));
    const auto& mesh = type.mesh;
    for (std::size_t m = 0; m < mesh.materials.size(); ++m) {
        const auto& mat = mesh.materials[m];
        // The clothes as AiRenderer draws them.
        Vec3 color = mat.diffuse;
        if (variant >= 0)
            if (const auto* s =
                    type.shaders.get(static_cast<std::uint32_t>(variant), static_cast<std::uint32_t>(m)))
                color = s->diffuse.xyz();
        const std::size_t end = std::min<std::size_t>(
            static_cast<std::size_t>(mat.firstIndex) + mat.indexCount, mesh.indices.size());
        for (std::size_t i = mat.firstIndex; i + 2 < end; i += 3) {
            std::array<std::size_t, 3> part{};
            std::array<GibMesh::Vertex, 3> corners;
            bool valid = true;
            for (std::size_t k = 0; k < 3 && valid; ++k) {
                const std::uint32_t index = mesh.indices[i + k];
                valid = index < mesh.vertices.size() && mesh.vertices[index].bone < bones.size();
                if (!valid)
                    break;
                const auto& v = mesh.vertices[index];
                part[k] = partOfBone[v.bone];
                corners[k].position = bones[v.bone].transform(v.position);
                corners[k].normal = bones[v.bone].transformDir(v.normal).normalized();
                // Blood over the clothes, the same on every copy of a corner.
                const float stain = 0.5f * static_cast<float>((index * 2654435761u) >> 24) * (1.0f / 255.0f);
                corners[k].color = pack(lerp(color, kBlood, stain * stain * 2.0f));
                valid = finite(corners[k].position);
            }
            if (!valid)
                continue;
            const std::size_t owner = part[1] == part[2] ? part[1] : part[0];
            auto& out = parts.meshes[owner];
            if (!out)
                out = std::make_shared<GibMesh>();
            // Each triangle from both sides: the clothes, and flesh inside.
            const auto base = static_cast<std::uint32_t>(out->vertices.size());
            for (const auto& c : corners)
                out->vertices.push_back(c);
            for (const auto& c : corners)
                out->vertices.push_back({c.position, -c.normal, pack(kFlesh)});
            for (std::uint32_t k : {0u, 1u, 2u, 3u, 5u, 4u})
                out->indices.push_back(base + k);
        }
    }
    for (std::size_t p = 0; p < kGibParts; ++p) {
        auto& out = parts.meshes[p];
        if (!out)
            continue;
        Aabb box;
        for (const auto& v : out->vertices)
            box.expand(v.position);
        parts.centers[p] = box.center();
        for (auto& v : out->vertices)
            v.position -= parts.centers[p];
        measure(*out);
    }
    return parts;
}

// --- The pieces -------------------------------------------------------------------

float PedGibs::Gib::scale() const {
    return clampf((life - age) / kShrinkTime, 0.0f, 1.0f);
}
float PedGibs::Splat::alpha() const {
    return clampf((life - age) / kFadeTime, 0.0f, 1.0f);
}
float PedGibs::Pool::alpha() const {
    return clampf((life - age) / kFadeTime, 0.0f, 1.0f);
}
float PedGibs::Pool::size() const {
    const float t = clampf(age / spread, 0.0f, 1.0f);
    return 0.25f + 0.75f * (t * (2.0f - t));
}

PedGibs::PedGibs() : m_rand(kSeed) {
    for (float size : {0.08f, 0.11f, 0.14f, 0.18f})
        m_meat.push_back(makeMeat(m_rand, size));
    m_bone = makeBone();
    m_eye = makeEye();
    m_rand.seed(kSeed);
}

void PedGibs::reset() {
    m_gibs.clear();
    m_drops.clear();
    m_mist.clear();
    m_splats.clear();
    m_pools.clear();
    m_alpha = 1.0f;
    m_rand.seed(kSeed);
}

bool PedGibs::empty() const {
    return m_gibs.empty() && m_drops.empty() && m_mist.empty() && m_splats.empty() && m_pools.empty();
}

Vec3 PedGibs::direction() {
    const float y = range(-1.0f, 1.0f);
    const float a = range(0.0f, kTwoPi);
    const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
    return {r * libm::cos(a), y, r * libm::sin(a)};
}

std::uint32_t PedGibs::blood() {
    return pack(kBlood * range(0.65f, 1.15f));
}

bool PedGibs::probe(const Vec3& from, const Vec3& to, Vec3& point, Vec3& normal) const {
    if (!m_probe || !finite(from) || !finite(to) || !m_probe(from, to, point, normal))
        return false;
    // The side the segment came from.
    if (normal.dot(to - from) > 0.0f)
        normal = -normal;
    return finite(point) && normal.mag2() > 0.25f;
}

PedGibs::Gib* PedGibs::addGib(std::shared_ptr<const GibMesh> mesh, const Vec3& position, const Vec3& velocity,
                              float bounce, float life) {
    if (!mesh || !finite(position) || !finite(velocity))
        return nullptr;
    Gib g;
    g.mesh = std::move(mesh);
    g.transform = g.previous = Mat34::translation(position);
    g.velocity = velocity;
    const Vec3 about = direction();
    g.spin = about * range(2.0f, 16.0f);
    g.bounce = bounce;
    g.life = life;
    push(m_gibs, std::move(g), kMaxGibs);
    return &m_gibs.back();
}

void PedGibs::addDrop(const Vec3& position, const Vec3& velocity, float radius) {
    if (!finite(position) || !finite(velocity))
        return;
    Drop d;
    d.position = position;
    d.velocity = velocity;
    d.radius = radius;
    d.color = blood();
    push(m_drops, d, kMaxDrops);
}

void PedGibs::addSplat(const Vec3& position, const Vec3& normal, const Vec3& along, float radius) {
    // Drawn out the way the blood was flying.
    Vec3 u = along - normal * along.dot(normal);
    const float slide = u.mag();
    u = slide > 0.1f ? u * (1.0f / slide) : across(normal);
    const float angle = slide > 2.0f ? range(-0.15f, 0.15f) : range(0.0f, kTwoPi);
    u = Mat34::rotationAxis(normal, angle).transformDir(u);
    const float stretch = 1.0f + std::min(slide * 0.06f, 1.2f);
    Splat s;
    s.position = position + normal * kLift;
    s.normal = normal;
    s.u = u * (radius * stretch);
    s.v = normal.cross(u) * radius;
    s.life = range(30.0f, 45.0f);
    s.color = blood();
    push(m_splats, s, kMaxSplats);
}

void PedGibs::addPool(const Vec3& position, float radius) {
    Vec3 at, normal;
    if (!probe(position + Vec3{0, 0.5f, 0}, position - Vec3{0, 3.0f, 0}, at, normal))
        return;
    Pool pool;
    pool.normal = normal;
    pool.color = blood();
    pool.spread = range(1.2f, 2.6f);
    pool.life = range(40.0f, 55.0f);
    const float angle = range(0.0f, kTwoPi);
    const Vec3 u = Mat34::rotationAxis(normal, angle).transformDir(across(normal));
    const Vec3 v = normal.cross(u);
    for (int i = 0; i < kPoolPoints; ++i) {
        const float x = static_cast<float>(i % (kPoolCells + 1)) * (2.0f / kPoolCells) - 1.0f;
        const float y = static_cast<float>(i / (kPoolCells + 1)) * (2.0f / kPoolCells) - 1.0f;
        Vec3 p = at + u * (x * radius) + v * (y * radius);
        Vec3 ground, ignored;
        if (probe(p + normal * 0.35f, p - normal * 0.45f, ground, ignored))
            p = ground;
        pool.points[static_cast<std::size_t>(i)] = p + normal * kLift;
    }
    push(m_pools, pool, kMaxPools);
}

void PedGibs::explode(const asset::PedType& type, int variant, std::span<const Mat34> bones,
                      const Vec3& velocity, std::optional<Vec3> hitter) {
    if (bones.empty() || !finite(velocity))
        return;
    Vec3 middle;
    for (const Mat34& b : bones)
        middle += b.m3;
    middle = middle * (1.0f / static_cast<float>(bones.size()));
    if (!finite(middle))
        return;
    const float speed = velocity.mag();
    const Vec3 carry = speed > kMaxCarry ? velocity * (kMaxCarry / speed) : velocity;
    const float force = clampf(speed / 18.0f, 0.45f, 1.5f);
    // Out from a point low in the body, up, and on with the car.
    auto launch = [&](const Vec3& from, float out, float up) {
        const Vec3 away = (from - (middle - Vec3{0, 0.4f, 0})).normalized();
        const Vec3 stray = direction();
        const float along = range(0.4f, 1.1f);
        Vec3 v = carry * along;
        v += away * (range(0.5f, 1.0f) * out * force);
        v += Vec3{0, range(0.3f, 1.0f) * up * force, 0};
        v += stray * range(0.0f, 2.0f);
        return v;
    };
    auto bonePoint = [&]() {
        const auto i = static_cast<std::size_t>(m_rand.frand() * static_cast<float>(bones.size()));
        const Vec3 off = direction();
        return bones[std::min(i, bones.size() - 1)].m3 + off * 0.08f;
    };
    // A bone of one lying on the ground, or on a slope, may be under it:
    // each piece starts on this side of whatever lies between it and the
    // body's middle, at least 0.4 m over its lowest bone and so above the
    // road (the ground snap only looks down from a piece, so that a ceiling
    // is never taken for a floor).
    float lowest = middle.y;
    for (const Mat34& b : bones)
        lowest = std::min(lowest, b.m3.y);
    Vec3 inside{middle.x, std::max(middle.y, lowest + 0.4f), middle.z};
    // One diving through a wall (a facade's bound) is burst from the car's
    // side of it.
    if (hitter && finite(*hitter)) {
        Vec3 point, normal;
        if (probe(*hitter, inside, point, normal) && std::abs(normal.y) < 0.5f)
            inside = point + normal * 0.05f;
    }
    auto above = [&](const Vec3& at, float lift) {
        Vec3 point, normal;
        return probe(inside, at, point, normal) ? point + normal * lift : at;
    };
    auto spawn = [&](std::shared_ptr<const GibMesh> mesh, const Vec3& at, const Vec3& v, float bounce,
                     float life) {
        const float lift = mesh ? mesh->radius : 0.0f;
        return addGib(std::move(mesh), above(at, lift), v, bounce, life);
    };
    const Parts parts = cutUp(type, variant, bones);
    for (std::size_t p = 0; p < kGibParts; ++p) {
        if (!parts.meshes[p])
            continue;
        const Vec3 v = launch(parts.centers[p], 4.0f, 5.0f);
        const float life = range(16.0f, 24.0f);
        if (Gib* gib = spawn(parts.meshes[p], parts.centers[p], v, 0.3f, life))
            gib->drip = range(0.02f, 0.08f);
    }
    for (int i = 0; i < 14; ++i) {
        const Vec3 at = bonePoint();
        const Vec3 v = launch(at, 5.0f, 6.0f);
        const auto& mesh = m_meat[static_cast<std::size_t>(i) % m_meat.size()];
        spawn(mesh, at, v, 0.2f, range(10.0f, 18.0f));
    }
    for (int i = 0; i < 3; ++i) {
        const Vec3 at = bonePoint();
        const Vec3 v = launch(at, 4.0f, 6.0f);
        spawn(m_bone, at, v, 0.4f, range(12.0f, 18.0f));
    }
    const Vec3 face = parts.meshes[0] ? parts.centers[0] : middle + Vec3{0, 0.6f, 0};
    for (int i = 0; i < 2; ++i) {
        const Vec3 v = launch(face, 3.0f, 7.0f);
        spawn(m_eye, face, v, 0.7f, range(14.0f, 20.0f));
    }
    for (int i = 0; i < 110; ++i) {
        const Vec3 at = bonePoint();
        const Vec3 out = direction();
        const float along = range(0.1f, 0.95f);
        Vec3 v = carry * along;
        v += out * (range(1.0f, 6.0f) * force);
        v += Vec3{0, range(0.0f, 3.5f) * force, 0};
        addDrop(above(at, 0.01f), v, range(0.015f, 0.05f));
    }
    for (int i = 0; i < 8; ++i) {
        const Vec3 off = direction();
        const Vec3 drift = direction();
        Mist m;
        m.position = middle + off * 0.35f;
        m.velocity = carry * range(0.1f, 0.4f) + drift * 1.2f;
        m.radius = range(0.2f, 0.4f);
        m.growth = range(1.0f, 2.0f);
        m.life = range(0.35f, 0.75f);
        push(m_mist, m, kMaxMist);
    }
    addPool(middle + carry * 0.04f, range(0.7f, 1.2f));
    // A trail of it on along the car's way.
    for (int i = 0; i < 6; ++i) {
        const Vec3 off = direction();
        const Vec3 at = middle + carry * (0.05f * static_cast<float>(i + 1)) + off * 0.4f;
        Vec3 ground, normal;
        if (probe(at + Vec3{0, 0.3f, 0}, at - Vec3{0, 3.0f, 0}, ground, normal))
            addSplat(ground, normal, carry, range(0.2f, 0.5f));
    }
}

// The car drives into the piece: out at the box's nearest side that does not
// face down in the world (a car on its roof or side would push it into the
// road), never through the city, and off with the car.
bool PedGibs::kick(Gib& gib, const GibCar& car) {
    if (!car.box.valid())
        return false;
    const float r = gib.mesh->radius;
    const Vec3 at = car.frame.untransform(gib.transform.m3);
    const Vec3 lo = car.box.min - Vec3{r, r, r}, hi = car.box.max + Vec3{r, r, r};
    // (A frame that is not a number is nowhere.)
    if (!(at.x > lo.x && at.x < hi.x && at.y > lo.y && at.y < hi.y && at.z > lo.z && at.z < hi.z))
        return false;
    struct Side {
        float depth;
        Vec3 out;
    };
    const std::array<Side, 6> sides{{{at.x - lo.x, {-1, 0, 0}},
                                     {hi.x - at.x, {1, 0, 0}},
                                     {at.z - lo.z, {0, 0, -1}},
                                     {hi.z - at.z, {0, 0, 1}},
                                     {hi.y - at.y, {0, 1, 0}},
                                     {at.y - lo.y, {0, -1, 0}}}};
    const Side* side = nullptr;
    Vec3 out;
    for (const Side& s : sides) {
        const Vec3 o = car.frame.transformDir(s.out);
        if (o.y > -0.5f && (!side || s.depth < side->depth)) {
            side = &s;
            out = o;
        }
    }
    if (!side)
        return false;
    Vec3 v = gib.velocity - car.velocity;
    const float into = v.dot(out);
    // Left alone only if it is out within an update anyway: out at the back
    // as the car goes on over it, or out of that side.
    const Vec3 back = car.frame.transformDir({0, 0, 1});
    const float behind = v.dot(back) * FixedTicker::kStep, beside = into * FixedTicker::kStep;
    if (!gib.resting && (behind > hi.z - at.z || (into >= 0.0f && beside > side->depth)))
        return false;
    const Vec3 to = gib.transform.m3 + out * side->depth;
    Vec3 point, normal;
    gib.transform.m3 = probe(gib.transform.m3, to + out * r, point, normal) ? point + normal * r : to;
    if (into < 0.0f)
        v -= out * (into * 1.35f);
    gib.velocity = car.velocity + v * 0.9f;
    if (car.velocity.mag2() > sq(1.0f)) {
        gib.velocity.y += range(0.5f, 2.0f);
        const Vec3 about = direction();
        gib.spin = about * range(3.0f, 12.0f);
    }
    gib.resting = false;
    return true;
}

void PedGibs::stepGib(Gib& gib, float dt, std::span<const GibCar> cars) {
    gib.previous = gib.transform;
    gib.age += dt;
    if (!gib.resting)
        fly(gib, dt);
    // Then the cars, where they stand at the end of this update, so that one
    // the car has just passed is not drawn inside it.
    if (gib.age > kKickGrace)
        for (const GibCar& car : cars)
            kick(gib, car);
}

void PedGibs::fly(Gib& gib, float dt) {
    gib.velocity.y -= kGravity * dt;
    const float w = gib.spin.mag();
    if (w > 1.0e-3f)
        turn(gib.transform, gib.spin * (1.0f / w), w * dt);
    const float r = gib.mesh->radius;
    // Off a surface: the bounce, the drag along it, and a splash of blood.
    auto touch = [&](const Vec3& point, const Vec3& normal) {
        const float into = gib.velocity.dot(normal);
        if (into < 0.0f) {
            const Vec3 hit = gib.velocity;
            gib.velocity = (gib.velocity - normal * into) * 0.7f - normal * (into * gib.bounce);
            gib.spin = gib.spin * 0.6f;
            layDown(gib, normal, 0.4f);
            if (into < -2.0f && gib.age < 4.0f)
                addSplat(point, normal, hit, range(0.8f, 1.6f) * (r + 0.05f));
        }
        if (normal.y > 0.5f && gib.velocity.mag2() < sq(kRestSpeed)) {
            layDown(gib, normal, 1.0f);
            // On its lowest corner as it now lies (the radius is a guess
            // made in the way it was cut).
            float low = std::numeric_limits<float>::max();
            for (const auto& v : gib.mesh->vertices)
                low = std::min(low, (gib.transform.transform(v.position) - point).dot(normal));
            if (std::abs(low) <= gib.mesh->reach)
                gib.transform.m3 -= normal * low;
            gib.velocity = gib.spin = {};
            gib.resting = true;
        }
    };
    const Vec3 from = gib.transform.m3;
    const Vec3 move = gib.velocity * dt;
    const float length = move.mag();
    Vec3 point, normal;
    if (length > 1.0e-5f && probe(from, from + move + move * (r / length), point, normal)) {
        gib.transform.m3 = point + normal * r;
        touch(point, normal);
    } else {
        gib.transform.m3 = from + move;
    }
    // Rolling or sliding along the ground, its side touches it. Only below
    // its middle: a ceiling over it is no floor.
    const Vec3 at = gib.transform.m3;
    if (!gib.resting && probe(at, at - Vec3{0, r + 0.01f, 0}, point, normal) && normal.y > 0.3f) {
        gib.transform.m3.y = point.y + r;
        touch(point, normal);
    }
    if (gib.drip > 0.0f && !gib.resting) {
        gib.drip -= dt;
        if (gib.drip <= 0.0f) {
            const Vec3 off = direction();
            addDrop(gib.transform.m3, gib.velocity * 0.4f + off * 0.7f, range(0.012f, 0.03f));
            gib.drip = gib.age < 2.5f ? range(0.04f, 0.1f) : 0.0f;
        }
    }
}

void PedGibs::step(float dt, std::span<const GibCar> cars) {
    for (Gib& g : m_gibs)
        stepGib(g, dt, cars);
    std::erase_if(m_gibs, [](const Gib& g) {
        return g.age >= g.life || !finite(g.transform.m3) || !finite(g.velocity);
    });
    for (Drop& d : m_drops) {
        d.age += dt;
        d.velocity.y -= kGravity * dt;
        d.velocity = d.velocity * (1.0f - 0.4f * dt);
        const Vec3 to = d.position + d.velocity * dt;
        Vec3 point, normal;
        if (probe(d.position, to, point, normal)) {
            if (m_rand.frand() < 0.6f)
                addSplat(point, normal, d.velocity, d.radius * range(2.5f, 5.0f));
            d.age = d.life;
        }
        d.position = to;
    }
    std::erase_if(m_drops, [](const Drop& d) { return d.age >= d.life; });
    for (Mist& m : m_mist) {
        m.age += dt;
        m.velocity = m.velocity * (1.0f - 2.0f * dt);
        m.position += m.velocity * dt;
        m.radius += m.growth * dt;
    }
    std::erase_if(m_mist, [](const Mist& m) { return m.age >= m.life; });
    for (Splat& s : m_splats)
        s.age += dt;
    std::erase_if(m_splats, [](const Splat& s) { return s.age >= s.life; });
    for (Pool& p : m_pools)
        p.age += dt;
    std::erase_if(m_pools, [](const Pool& p) { return p.age >= p.life; });
}

void PedGibs::update(int samples, std::span<const GibCar> cars) {
    if (empty() || samples <= 0)
        return;
    for (int i = 1; i <= samples; ++i) {
        m_stepCars.assign(cars.begin(), cars.end());
        for (GibCar& car : m_stepCars)
            car.frame =
                blendTransform(car.from, car.frame, static_cast<float>(i) / static_cast<float>(samples));
        step(kStep, m_stepCars);
    }
}

Mat34 PedGibs::drawn(const Gib& gib) const {
    if (gib.resting && gib.previous.m3 == gib.transform.m3)
        return gib.transform;
    return blendTransform(gib.previous, gib.transform, m_alpha);
}

} // namespace mm2::game::fx
