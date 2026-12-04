#include "city/Mm1CellLocator.h"

#include "asset/Mm1Bound.h"
#include "vfs/Mm1Source.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>

namespace mm2::city {
namespace {

// Chicago's footprints (2,984) span 3.3 x 3.8 km: a grid of 105 x 120 buckets
// of 32 m, holding 32,784 entries (a footprint in each bucket its box
// touches). A grid of more than 512 buckets a side (16 km) or more than 2^20
// entries is refused before anything is allocated: corrupt or crafted data
// would otherwise size it (a 224-byte file with one triangle 130 km across
// asked for 16.5 M buckets, 0.9 GB, and a thousand such triangles for 66 GB).
constexpr float kMaxGrid = 512.0f;
constexpr std::uint64_t kMaxEntries = std::uint64_t{1} << 20;

// Whether (x, z) lies inside the convex polygon in the ground plane (either winding).
bool insideXZ(const std::array<Vec3, 4>& v, int n, float x, float z) {
    int sign = 0;
    for (int i = 0; i < n; ++i) {
        const Vec3& a = v[static_cast<std::size_t>(i)];
        const Vec3& b = v[static_cast<std::size_t>((i + 1) % n)];
        const float c = (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
        const int s = c > 1e-4f ? 1 : (c < -1e-4f ? -1 : 0);
        if (s == 0)
            continue;
        if (sign == 0)
            sign = s;
        else if (s != sign)
            return false;
    }
    return true;
}

} // namespace

float Mm1CellLocator::Footprint::heightAt(float x, float z) const {
    return std::fabs(normal.y) > 0.01f ? -(normal.x * x + normal.z * z + d) / normal.y : v[0].y;
}

std::optional<Mm1CellLocator> Mm1CellLocator::load(const vfs::Vfs& vfs, std::string_view city, std::string* error) {
    const std::string path = std::format("{}bnd/{}_hitid.bnd", vfs::kMm1Prefix, city);
    auto bytes = vfs.readAll(path);
    if (!bytes) {
        if (error)
            *error = path + " not found";
        return std::nullopt;
    }
    std::string err;
    auto hit = asset::parseMm1Bound(*bytes, &err);
    if (!hit) {
        if (error)
            *error = std::format("{}: {}", path, err);
        return std::nullopt;
    }
    Mm1CellLocator loc;
    Aabb box;
    for (const auto& p : hit->polygons) {
        Footprint f;
        f.cell = p.room;
        f.count = p.quad() ? 4 : 3;
        for (int i = 0; i < f.count; ++i) {
            f.v[static_cast<std::size_t>(i)] =
                hit->vertices[static_cast<std::size_t>(p.vertices[static_cast<std::size_t>(i)])];
            box.expand(f.v[static_cast<std::size_t>(i)]);
        }
        f.normal = p.normal;
        f.d = p.d;
        loc.m_footprints.push_back(f);
    }
    if (!box.valid())
        return loc;
    // (parseMm1Bound keeps the vertices finite and within 100 km, so these
    // stay far inside an int's range before the size check.)
    const float w = (box.max.x - box.min.x) / loc.m_gridCell, h = (box.max.z - box.min.z) / loc.m_gridCell;
    if (!(w >= 0.0f && w < kMaxGrid && h >= 0.0f && h < kMaxGrid)) {
        if (error)
            *error = std::format("{}: footprints span {:.0f} x {:.0f} m", path, box.max.x - box.min.x,
                                 box.max.z - box.min.z);
        return std::nullopt;
    }
    loc.m_gridMin = box.min;
    loc.m_gridW = static_cast<int>(w) + 1;
    loc.m_gridH = static_cast<int>(h) + 1;
    // Each footprint's buckets (its box's, within the grid), counted before
    // any is allocated.
    struct Range {
        int x0, x1, z0, z1;
    };
    std::vector<Range> ranges;
    ranges.reserve(loc.m_footprints.size());
    std::uint64_t entries = 0;
    for (const Footprint& f : loc.m_footprints) {
        Aabb fb;
        for (int k = 0; k < f.count; ++k)
            fb.expand(f.v[static_cast<std::size_t>(k)]);
        const auto at = [&](float v, float min, int n) {
            return std::clamp(static_cast<int>((v - min) / loc.m_gridCell), 0, n - 1);
        };
        const Range r{at(fb.min.x, loc.m_gridMin.x, loc.m_gridW), at(fb.max.x, loc.m_gridMin.x, loc.m_gridW),
                      at(fb.min.z, loc.m_gridMin.z, loc.m_gridH), at(fb.max.z, loc.m_gridMin.z, loc.m_gridH)};
        entries += static_cast<std::uint64_t>(r.x1 - r.x0 + 1) * static_cast<std::uint64_t>(r.z1 - r.z0 + 1);
        ranges.push_back(r);
    }
    if (entries > kMaxEntries) {
        if (error)
            *error = std::format("{}: {} footprints cover {} grid buckets in all, more than {}", path,
                                 loc.m_footprints.size(), entries, kMaxEntries);
        return std::nullopt;
    }
    loc.m_grid.resize(static_cast<std::size_t>(loc.m_gridW) * static_cast<std::size_t>(loc.m_gridH));
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const Range& r = ranges[i];
        for (int z = r.z0; z <= r.z1; ++z)
            for (int x = r.x0; x <= r.x1; ++x)
                loc.m_grid[static_cast<std::size_t>(z) * static_cast<std::size_t>(loc.m_gridW) +
                           static_cast<std::size_t>(x)]
                    .push_back(static_cast<int>(i));
    }
    return loc;
}

const std::vector<int>* Mm1CellLocator::bucket(float x, float z) const {
    if (m_grid.empty())
        return nullptr;
    // Range-checked in float first: a position far outside (or NaN) would
    // overflow the conversion.
    const float fx = std::floor((x - m_gridMin.x) / m_gridCell);
    const float fz = std::floor((z - m_gridMin.z) / m_gridCell);
    if (!(fx >= 0.0f && fz >= 0.0f && fx < static_cast<float>(m_gridW) && fz < static_cast<float>(m_gridH)))
        return nullptr;
    const auto gx = static_cast<std::size_t>(fx), gz = static_cast<std::size_t>(fz);
    return &m_grid[gz * static_cast<std::size_t>(m_gridW) + gx];
}

int Mm1CellLocator::find(const Vec3& position, int hint) const {
    const auto* list = bucket(position.x, position.z);
    if (!list)
        return 0;
    // The highest footprint under the position of another cell and of the
    // hint's, kept apart so the hint's 0.5 m preference does not depend on
    // the order the footprints are listed in.
    int best = 0, above = 0;
    float bestY = -1e30f, hintY = -1e30f, aboveY = 1e30f;
    bool hinted = false;
    for (int i : *list) {
        const Footprint& f = m_footprints[static_cast<std::size_t>(i)];
        if (!insideXZ(f.v, f.count, position.x, position.z))
            continue;
        const float y = f.heightAt(position.x, position.z);
        if (y <= position.y + 1.0f) {
            if (hint > 0 && f.cell == hint) {
                hintY = hinted ? std::max(hintY, y) : y;
                hinted = true;
            } else if (y > bestY) {
                bestY = y;
                best = f.cell;
            }
        } else if (y < aboveY) {
            aboveY = y;
            above = f.cell;
        }
    }
    if (hinted && (!best || hintY >= bestY - 0.5f))
        return hint;
    return best ? best : above;
}

bool Mm1CellLocator::footprintNear(const Vec3& p, float y) const {
    const auto* list = bucket(p.x, p.z);
    if (!list)
        return false;
    for (int i : *list) {
        const Footprint& f = m_footprints[static_cast<std::size_t>(i)];
        if (insideXZ(f.v, f.count, p.x, p.z) && std::fabs(f.heightAt(p.x, p.z) - y) <= 3.0f)
            return true;
    }
    return false;
}

} // namespace mm2::city
