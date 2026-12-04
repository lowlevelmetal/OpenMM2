// Which cell of an MM1 city a point is in (city::Mm1CellLocator), from
// invented footprint sets written as bnd/<city>_hitid.bnd.
#include "asset/AssetTestUtil.h"
#include "city/Mm1CellLocator.h"
#include "vfs/DirectoryFs.h"

#include <gtest/gtest.h>

#include <bit>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace mm2;
using namespace mm2::city;

namespace {

struct Square {
    int cell;
    float y;            // a level footprint at this height
    float x0, z0, size; // over x0..x0 + size, z0..z0 + size
};

// A 2DNB bound of one level quad per square, in the given order.
std::vector<std::byte> hitId(const std::vector<Square>& squares) {
    Bytes w;
    w.u32(0x424E4432u).vec(0, 0, 0).u32(1).u32(1).u32(1);   // "2DNB", offset, grid
    w.vec(0, 0, 0).f32(1).f32(1).vec(0, 0, 0).vec(1, 1, 1); // centre, radii, box (unused)
    w.u32(static_cast<std::uint32_t>(4 * squares.size())).u32(static_cast<std::uint32_t>(squares.size()));
    while (w.size() < 0x70)
        w.u8(0);
    for (const Square& s : squares)
        w.vec(s.x0, s.y, s.z0)
            .vec(s.x0, s.y, s.z0 + s.size)
            .vec(s.x0 + s.size, s.y, s.z0 + s.size)
            .vec(s.x0 + s.size, s.y, s.z0);
    for (std::size_t i = 0; i < squares.size(); ++i) {
        w.u16(static_cast<std::uint16_t>(squares[i].cell)).u8(0).u8(0x4); // cell, material, quad
        for (int k = 0; k < 4; ++k)
            w.u16(static_cast<std::uint16_t>(4 * i + static_cast<std::size_t>(k)));
        for (int k = 0; k < 12; ++k)
            w.f32(0);                      // edge planes
        w.vec(0, 1, 0).f32(-squares[i].y); // normal . p + d = 0
    }
    return w.data;
}

// Loads the squares through Mm1CellLocator::load, as a city "test".
std::optional<Mm1CellLocator> locatorOf(const std::vector<Square>& squares, std::string* error = nullptr) {
    namespace fs = std::filesystem;
    // A folder of the test's own: ctest runs the tests of this file side by side.
    const fs::path root = fs::temp_directory_path() /
                          ("openmm2_test_mm1_locator_" +
                           std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
    fs::remove_all(root);
    fs::create_directories(root / "mm1" / "bnd");
    const auto bytes = hitId(squares);
    std::ofstream(root / "mm1" / "bnd" / "test_hitid.bnd", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    vfs::Vfs v;
    v.mount(std::make_shared<vfs::DirectoryFs>(root));
    auto loc = Mm1CellLocator::load(v, "test", error);
    fs::remove_all(root);
    return loc;
}

} // namespace

TEST(Mm1CellLocator, FindsTheHighestFootprintUnderThePoint) {
    // A deck (cell 2, 6 m up) over a street (cell 1).
    auto loc = locatorOf({{1, 0.0f, 0, 0, 10}, {2, 6.0f, 0, 0, 10}});
    ASSERT_TRUE(loc);
    EXPECT_EQ(loc->find({5, 0.5f, 5}), 1);
    EXPECT_EQ(loc->find({5, 6.5f, 5}), 2);
    EXPECT_EQ(loc->find({5, 5.5f, 5}), 2);  // up to 1 m below the deck
    EXPECT_EQ(loc->find({5, -3.0f, 5}), 1); // under everything: the lowest above
    EXPECT_EQ(loc->find({50, 0, 50}), 0);
    EXPECT_EQ(loc->find({std::bit_cast<float>(0x7FC00000u), 0, 5}), 0);
    EXPECT_EQ(loc->find({1.0e30f, 0, -1.0e30f}), 0);
}

TEST(Mm1CellLocator, PrefersTheHintWithinHalfAMetreWhateverTheOrder) {
    // The hint (cell 7) 0.3 m below cell 8: kept, whichever comes first.
    const Square hint{7, 0.0f, 0, 0, 10}, higher{8, 0.3f, 0, 0, 10}, between{9, 0.1f, 0, 0, 10};
    for (const auto& order : {std::vector{hint, higher}, std::vector{higher, hint},
                              std::vector{higher, hint, between}, std::vector{hint, higher, between}}) {
        auto loc = locatorOf(order);
        ASSERT_TRUE(loc);
        EXPECT_EQ(loc->find({5, 0.5f, 5}, 7), 7);
        EXPECT_EQ(loc->find({5, 0.5f, 5}), 8); // no hint: the highest
    }
    // More than 0.5 m higher wins over the hint.
    auto loc = locatorOf({hint, {8, 0.6f, 0, 0, 10}});
    ASSERT_TRUE(loc);
    EXPECT_EQ(loc->find({5, 1.0f, 5}, 7), 8);
}

TEST(Mm1CellLocator, RefusesFootprintsSpreadTooFar) {
    std::string err;
    EXPECT_FALSE(locatorOf({{1, 0.0f, -90000.0f, 0, 10}, {2, 0.0f, 90000.0f, 0, 10}}, &err));
    EXPECT_NE(err.find("footprints span"), std::string::npos) << err;
}
