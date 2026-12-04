// OpenMM2 (not in MM2): what MM1 city data may ask the loaders to allocate,
// from invented files. Corrupt or crafted numbers are refused with an error
// or a warning rather than sizing a grid or a conversion out of range.
#include "TestData.h"
#include "asset/AssetTestUtil.h"
#include "city/Mm1CellLocator.h"
#include "vfs/DirectoryFs.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace mm2;

namespace {

struct Square {
    float x0, z0, size; // a level footprint over x0..x0 + size, z0..z0 + size
};

// bnd/<city>_hitid.bnd of one level quad per square (cells 1, 2, ...).
std::vector<std::byte> hitId(const std::vector<Square>& squares) {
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
        w.u16(static_cast<std::uint16_t>(i + 1)).u8(0).u8(0x4); // cell, material, quad
        for (int k = 0; k < 4; ++k)
            w.u16(static_cast<std::uint16_t>(4 * i + static_cast<std::size_t>(k)));
        for (int k = 0; k < 12; ++k)
            w.f32(0);             // edge planes
        w.vec(0, 1, 0).f32(0.0f); // normal . p + d = 0
    }
    return w.data;
}

void write(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
}

void write(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    write(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::optional<city::Mm1CellLocator> locatorOf(const std::vector<Square>& squares, std::string* error) {
    const test::TempDir dir("mm1_bounds");
    write(dir.path() / "mm1" / "bnd" / "test_hitid.bnd", hitId(squares));
    vfs::Vfs v;
    v.mount(std::make_shared<vfs::DirectoryFs>(dir.path()));
    return city::Mm1CellLocator::load(v, "test", error);
}

} // namespace

// The footprints' grid (32 m buckets) is held to 512 buckets a side: 16 km,
// where Chicago's spans 3.3 x 3.8 km.
TEST(Mm1Bounds, CellLocatorRefusesAGridOver16Km) {
    std::string err;
    EXPECT_TRUE(locatorOf({{0, 0, 10}, {15000, 15000, 10}}, &err)) << err;
    EXPECT_FALSE(locatorOf({{0, 0, 10}, {17000, 0, 10}}, &err));
    EXPECT_NE(err.find("footprints span"), std::string::npos) << err;
}

// Each footprint is listed in every bucket its box touches; past 2^20 entries
// in all (Chicago's: 32,784) the file is refused before the grid is made: a
// small file of big footprints would otherwise ask for gigabytes.
TEST(Mm1Bounds, CellLocatorRefusesFootprintsCoveringTooManyBuckets) {
    std::string err;
    // 10 km squares: 313 x 313 buckets each, eleven of them over a million.
    EXPECT_TRUE(locatorOf(std::vector<Square>(10, {0, 0, 10000}), &err)) << err;
    EXPECT_FALSE(locatorOf(std::vector<Square>(11, {0, 0, 10000}), &err));
    EXPECT_NE(err.find("grid buckets"), std::string::npos) << err;
}
