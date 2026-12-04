// MM1 collision bounds (2DNB) and physics materials.
#include "AssetTestUtil.h"
#include "TestData.h"
#include "asset/Mm1Bound.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstring>
#include <vector>

using namespace mm2;
using namespace mm2::asset;

namespace {

// A unit floor quad (cell 7, material 74) and an upright triangle.
std::vector<std::byte> sampleBound() {
    Bytes w;
    w.u32(0x424E4432u).vec(0, 0, 0);       // "2DNB", offset
    w.u32(1).u32(1).u32(1);                // grid
    w.vec(0.5f, 0, 0.5f).f32(1).f32(1);    // centre, radius, radius^2
    w.vec(0, 0, 0).vec(1, 1, 1);           // box
    w.u32(5).u32(2).u32(0).u32(0).u32(0);  // vertices, polygons, hot verts, edges
    w.f32(1).f32(1).u32(0).f32(1).u32(0);  // scales and table sizes
    w.vec(0, 0, 0).vec(1, 0, 0).vec(1, 0, 1).vec(0, 0, 1).vec(0, 1, 0);
    auto poly = [&](std::uint16_t room, std::uint8_t mtl, std::uint8_t flags, std::array<std::int16_t, 4> v,
                    float nx, float ny, float nz, float d) {
        w.u16(room).u8(mtl).u8(flags);
        for (auto i : v)
            w.u16(static_cast<std::uint16_t>(i));
        for (int i = 0; i < 12; ++i)
            w.f32(0); // plane edges
        w.vec(nx, ny, nz).f32(d);
    };
    poly(7, 74, 0x4, {0, 3, 2, 1}, 0, 1, 0, 0);
    poly(7, 0, 0x0, {0, 1, 4, 0}, 0, 0, 1, 0);
    return w.data;
}

} // namespace

TEST(Mm1Bound, ParsesVerticesAndPolygons) {
    std::string err;
    auto b = parseMm1Bound(sampleBound(), &err);
    ASSERT_TRUE(b) << err;
    EXPECT_EQ(b->vertices.size(), 5u);
    ASSERT_EQ(b->polygons.size(), 2u);
    EXPECT_TRUE(b->polygons[0].quad());
    EXPECT_FALSE(b->polygons[1].quad());
    EXPECT_EQ(b->polygons[0].room, 7);
    EXPECT_EQ(b->polygons[0].material, 74);
    EXPECT_EQ(b->polygons[0].normal.y, 1.0f);
    EXPECT_EQ(b->box.max.x, 1.0f);
}

TEST(Mm1Bound, RejectsBadIndicesAndMagic) {
    std::string err;
    auto bad = sampleBound();
    bad[0] = std::byte{0};
    EXPECT_FALSE(parseMm1Bound(bad, &err));
    auto range = sampleBound();
    range[0x70 + 5 * 12 + 4] = std::byte{9}; // first polygon's first vertex
    EXPECT_FALSE(parseMm1Bound(range, &err));
}

TEST(Mm1Bound, RejectsVerticesThatAreNotFiniteOrFarOut) {
    for (float x : {std::bit_cast<float>(0x7FC00000u), 1.0e9f}) {
        auto b = sampleBound();
        const auto bits = std::bit_cast<std::uint32_t>(x);
        for (int i = 0; i < 4; ++i)
            b[0x70 + 12 + static_cast<std::size_t>(i)] = std::byte(bits >> (8 * i)); // vertex 1's x
        std::string err;
        EXPECT_FALSE(parseMm1Bound(b, &err)) << x;
        EXPECT_TRUE(err.starts_with("vertex out of range")) << err;
    }
}

TEST(Mm1PhysicsDb, ReadsBigEndianRecords) {
    // Two invented materials in agiPhysParameters' layout.
    Bytes w;
    w.be32(2);
    for (const char* name : {"PAVING", "MEADOW"}) {
        char buf[32] = {};
        std::strncpy(buf, name, sizeof(buf) - 1);
        for (char c : buf)
            w.u8(static_cast<std::uint8_t>(c));
        const bool meadow = name[0] == 'M';
        for (float f : {meadow ? 0.25f : 0.75f, 0.125f, 0.5f, 0.0625f, 2.0f, 3.0f, 0.375f})
            w.be32(std::bit_cast<std::uint32_t>(f)); // friction .. sink depth
        w.be32(meadow ? 3 : 1).be32(meadow ? 9 : 4); // type, sound
        for (float f : {1.5f, -1.5f, 0.2f, 0.4f, 0.6f})
            w.be32(std::bit_cast<std::uint32_t>(f)); // velocity, particle colour
    }
    std::string err;
    auto m = parseMm1PhysicsDb(w.data, &err);
    ASSERT_TRUE(m) << err;
    ASSERT_EQ(m->size(), 2u);
    const auto& meadow = (*m)[1];
    EXPECT_EQ(meadow.name, "MEADOW");
    EXPECT_FLOAT_EQ(meadow.friction, 0.25f);
    EXPECT_FLOAT_EQ((*m)[0].friction, 0.75f);
    EXPECT_FLOAT_EQ(meadow.elasticity, 0.125f);
    EXPECT_FLOAT_EQ(meadow.drag, 0.5f);
    EXPECT_FLOAT_EQ(meadow.sinkDepth, 0.375f);
    EXPECT_EQ(meadow.type, 3u);
    EXPECT_EQ(meadow.sound, 9u);
    EXPECT_FLOAT_EQ(meadow.velocity[1], -1.5f);
    EXPECT_FLOAT_EQ(meadow.ptxColor[2], 0.6f);
    w.data.resize(w.data.size() - 1);
    EXPECT_FALSE(parseMm1PhysicsDb(w.data, &err));
}

// Every bound in MM1's CORE.AR (from OPENMM2_MM1_SOURCE) parses, and the
// material table has its 98 records.
TEST(Mm1Bound, RetailBoundsAllParse) {
    MM2_REQUIRE_MM1_DATA();
    const auto files = test::mm1Files("mm1/bnd/", ".bnd");
    EXPECT_GE(files.size(), 976u);
    int failed = 0;
    for (const auto& path : files) {
        std::string err;
        const auto bytes = test::mm1Data()->readAll(path);
        if (!bytes || !parseMm1Bound(*bytes, &err)) {
            if (++failed <= 5)
                ADD_FAILURE() << path << ": " << err;
        }
    }
    EXPECT_EQ(failed, 0);
    const auto db = test::mm1Data()->readAll("mm1/mtl/physics.db");
    ASSERT_TRUE(db);
    std::string err;
    const auto mats = parseMm1PhysicsDb(*db, &err);
    ASSERT_TRUE(mats) << err;
    EXPECT_EQ(mats->size(), 98u);
}
