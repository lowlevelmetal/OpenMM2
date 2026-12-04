// OpenMM2 (not in MM2): what an MM1 city's cell bounds may ask the collision
// (game::Mm1Level) to allocate, from invented bound files. A bound reaching
// far out is skipped, and polygons that would fill the 16 m grid past its cap
// leave the level without collision instead of asking for gigabytes.
#include "TestData.h"
#include "asset/AssetTestUtil.h"
#include "city/Mm1City.h"
#include "game/Mm1Level.h"
#include "vfs/DirectoryFs.h"

#include <gtest/gtest.h>

#include <bit>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace mm2;
using mm2::game::Mm1Level;

namespace {

struct Square {
    float x0, z0, size; // a level quad over x0..x0 + size, z0..z0 + size
};

// A 2DNB bound of one level quad per square, of cell `cell`.
std::vector<std::byte> bound(int cell, const std::vector<Square>& squares) {
    Bytes w;
    w.u32(0x424E4432u).vec(0, 0, 0).u32(1).u32(1).u32(1);   // "2DNB", offset, grid
    w.vec(0, 0, 0).f32(1).f32(1).vec(0, 0, 0).vec(1, 1, 1); // centre, radii, box (unused)
    w.u32(static_cast<std::uint32_t>(4 * squares.size())).u32(static_cast<std::uint32_t>(squares.size()));
    while (w.size() < 0x70)
        w.u8(0);
    for (const Square& s : squares)
        w.vec(s.x0, 0, s.z0)
            .vec(s.x0, 0, s.z0 + s.size)
            .vec(s.x0 + s.size, 0, s.z0 + s.size)
            .vec(s.x0 + s.size, 0, s.z0);
    for (std::size_t i = 0; i < squares.size(); ++i) {
        w.u16(static_cast<std::uint16_t>(cell)).u8(0).u8(0x4); // cell, material, quad
        for (int k = 0; k < 4; ++k)
            w.u16(static_cast<std::uint16_t>(4 * i + static_cast<std::size_t>(k)));
        for (int k = 0; k < 12; ++k)
            w.f32(0);             // edge planes
        w.vec(0, 1, 0).f32(0.0f); // normal . p + d = 0
    }
    return w.data;
}

// A city "test" whose cells 1, 2, ... have the given bounds (bnd/testlm/).
struct TestCity {
    test::TempDir dir{"mm1level_bounds"};
    vfs::Vfs vfs;
    city::Mm1City city;

    explicit TestCity(const std::vector<std::vector<Square>>& bounds) {
        namespace fs = std::filesystem;
        fs::create_directories(dir.path() / "mm1" / "bnd" / "testlm");
        city.name = "test";
        city.maxCells = static_cast<int>(bounds.size()) + 1;
        for (std::size_t i = 0; i < bounds.size(); ++i) {
            const int cell = static_cast<int>(i) + 1;
            city.cells.push_back({cell, 0, 0, {}});
            const auto bytes = bound(cell, bounds[i]);
            std::ofstream(dir.path() / "mm1" / "bnd" / "testlm" / std::format("bound{:02}.bnd", cell),
                          std::ios::binary)
                .write(reinterpret_cast<const char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size()));
        }
        vfs.mount(std::make_shared<vfs::DirectoryFs>(dir.path()));
    }
    Mm1Level level() const {
        return Mm1Level(city, vfs, [](std::string_view) { return -1; });
    }
};

int collected(const Mm1Level& level, const Vec3& centre, float radius) {
    phys::LevelBound out;
    level.collectProbe(centre, radius, out);
    return static_cast<int>(out.polygons.size());
}

} // namespace

// A bound with a corner 99 km out is skipped (the grid would otherwise span
// 12,376 cells a side, 3.7 GB); the other cells' collide as before.
TEST(Mm1LevelBounds, SkipsABoundReachingFarOut) {
    const TestCity t({{{0, 0, 10}}, {{-99000.0f, -99000.0f, 198000.0f}}});
    const Mm1Level level = t.level();
    EXPECT_EQ(level.polygonCount(), 1);
    EXPECT_EQ(collected(level, {5, 0, 5}, 1.0f), 1);
    EXPECT_EQ(collected(level, {500, 0, 500}, 1.0f), 0);
    EXPECT_TRUE(level.groundNear({5, 0, 5}, 0.5f, 0.5f));
}

// Each polygon is listed in every grid cell its box touches. Seventeen 8 km
// squares come to 17 x 501^2 = 4.27 M entries, past the cap of 2^22 (sixteen
// would fit): no grid and no probe geometry, rather than gigabytes for a few
// polygons.
TEST(Mm1LevelBounds, RefusesAGridPastItsEntries) {
    const TestCity fits({std::vector<Square>(2, {-4000.0f, -4000.0f, 8000.0f})});
    const Mm1Level ok = fits.level();
    EXPECT_GT(collected(ok, {5, 0, 5}, 1.0f), 0);
    EXPECT_GT(ok.buildSoup({}).size(), 0u);

    const TestCity tooMany({std::vector<Square>(17, {-4000.0f, -4000.0f, 8000.0f})});
    const Mm1Level refused = tooMany.level();
    EXPECT_EQ(collected(refused, {5, 0, 5}, 1.0f), 0);
    EXPECT_FALSE(refused.groundNear({5, 0, 5}, 0.5f, 0.5f));
    EXPECT_EQ(refused.buildSoup({}).size(), 0u);
}

// Positions far outside the grid, or not numbers, find nothing (the grid's
// lookups take their range in float before converting to int).
TEST(Mm1LevelBounds, LooksUpAnyPositionSafely) {
    const TestCity t({{{0, 0, 10}}});
    const Mm1Level level = t.level();
    const float nan = std::bit_cast<float>(0x7FC00000u);
    for (const Vec3& p : {Vec3{1.0e30f, 0, 5}, Vec3{5, 0, -1.0e30f}, Vec3{nan, 0, 5}, Vec3{5, nan, nan}}) {
        EXPECT_FALSE(level.groundNear(p, 1.0f, 1.0f));
        EXPECT_EQ(collected(level, p, 1.0f), 0);
        EXPECT_EQ(level.findRoom(p, 0), 0);
    }
    EXPECT_EQ(collected(level, {5, 0, 5}, nan), 0);
    EXPECT_EQ(collected(level, {5, 0, 5}, 1.0e30f), 1);
}
