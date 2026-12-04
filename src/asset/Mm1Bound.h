#pragma once

// Midtown Madness 1 collision: binary bound templates ("2DNB",
// bnd/<city>city/bound<N>.bnd per cell and bnd/<city>_hitid.bnd for the
// whole city) and the physics materials they name (mtl/physics.db). MM2 has
// neither (its binary bounds are another format, see bnd.md); OpenMM2 reads
// them for its MM1 cities (not in MM2). See docs/formats/mm1city.md.
//
// After Open1560 (Copyright (C) 2020 Brick, GPL-3.0-or-later):
// mmBoundTemplate and mmPolygon (mmdyna/bndtmpl.h, poly.h) and
// mmBoundTemplate::Load's binary branch (game.asm).

#include "core/Math.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mm2::asset {

// mmPolygon, 0x4C bytes.
struct Mm1BoundPolygon {
    std::uint16_t room = 0;    // the cell the polygon belongs to
    std::uint8_t material = 0; // 1-based into mtl/physics.db; 0 = none
    std::uint8_t flags = 0;    // 0x3 edge projection axis, 0x4 quad, 0x8 flipped winding (inferred)
    std::array<std::int16_t, 4> vertices{};
    Vec3 normal; // the plane: normal . p + d == 0
    float d = 0;
    bool quad() const { return (flags & 0x4) != 0; }
};

struct Mm1Bound {
    Vec3 offset;                 // the 12 bytes after the magic (zero in Chicago's)
    std::array<int, 3> grid{};   // XDim, YDim, ZDim of the polygon lookup grid
    Vec3 centre;
    float radius = 0;
    Aabb box;
    std::vector<Vec3> vertices; // world space
    std::vector<Mm1BoundPolygon> polygons;
};

// The header, vertices and polygons; the lookup grid and edge tables that
// follow are not read (OpenMM2 builds its own lookups).
std::optional<Mm1Bound> parseMm1Bound(std::span<const std::byte> data, std::string* error = nullptr);

// One mtl/physics.db record, big endian: agiPhysParameters (Open1560
// agi/physdef.h, 0x58 bytes), a 32-byte name and the fields below. Only the
// names are used so far (Mm1Level maps them to MM2's materials).
struct Mm1PhysicsMaterial {
    std::string name;
    float friction = 0;
    float elasticity = 0;
    float drag = 0;
    float bumpHeight = 0, bumpWidth = 0, bumpDepth = 0;
    float sinkDepth = 0;
    std::uint32_t type = 0;
    std::uint32_t sound = 0;
    std::array<float, 2> velocity{};
    std::array<float, 3> ptxColor{};
};

std::optional<std::vector<Mm1PhysicsMaterial>> parseMm1PhysicsDb(std::span<const std::byte> data,
                                                                 std::string* error = nullptr);

} // namespace mm2::asset
