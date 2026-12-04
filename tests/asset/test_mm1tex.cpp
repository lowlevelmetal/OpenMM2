// MM1 textures: DDS decoding and the texture sheet (mtl/global.tsh).
#include "TestData.h"
#include "asset/Image.h"
#include "asset/Mm1TexSheet.h"

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

using namespace mm2::asset;

namespace {

std::vector<std::byte> ddsHeader(std::uint32_t w, std::uint32_t h, std::uint32_t mips, std::uint32_t pfFlags,
                                 std::uint32_t bits, std::uint32_t r, std::uint32_t g, std::uint32_t b,
                                 std::uint32_t a) {
    std::vector<std::byte> d(128, std::byte{0});
    auto put = [&](std::size_t off, std::uint32_t v) {
        for (int i = 0; i < 4; ++i)
            d[off + i] = std::byte(v >> (8 * i));
    };
    std::memcpy(d.data(), "DDS ", 4);
    put(4, 124);
    put(12, h);
    put(16, w);
    put(28, mips);
    put(76, 32);
    put(80, pfFlags);
    put(88, bits);
    put(92, r);
    put(96, g);
    put(100, b);
    put(104, a);
    return d;
}

void put16(std::vector<std::byte>& d, std::uint16_t v) {
    d.push_back(std::byte(v & 0xFF));
    d.push_back(std::byte(v >> 8));
}

} // namespace

TEST(Dds, DecodesRgb565WithMipsInFileOrder) {
    auto d = ddsHeader(2, 2, 2, 0x40, 16, 0xF800, 0x07E0, 0x001F, 0);
    put16(d, 0xF800); // top-left: red
    put16(d, 0x07E0); // green
    put16(d, 0x001F); // blue
    put16(d, 0xFFFF); // white
    put16(d, 0x0000); // 1x1 mip: black
    std::string err;
    auto img = decodeDds(d, &err);
    ASSERT_TRUE(img) << err;
    ASSERT_EQ(img->levels.size(), 2u);
    EXPECT_FALSE(img->alphaFormat);
    const auto& px = img->levels[0].rgba;
    // Row 0 is the file's first row (the picture's top, v = 0 in Direct3D).
    EXPECT_EQ(px[0], 255); // red
    EXPECT_EQ(px[1], 0);
    EXPECT_EQ(px[5], 255); // green
    EXPECT_EQ(px[10], 255); // blue
    EXPECT_EQ(px[12], 255); // white, full alpha
    EXPECT_EQ(px[15], 255);
    EXPECT_EQ(img->levels[1].rgba[0], 0);
}

TEST(Dds, DecodesArgb4444Alpha) {
    auto d = ddsHeader(1, 1, 1, 0x41, 16, 0x0F00, 0x00F0, 0x000F, 0xF000);
    put16(d, 0x8F00); // half alpha, red
    std::string err;
    auto img = decodeDds(d, &err);
    ASSERT_TRUE(img) << err;
    EXPECT_TRUE(img->alphaFormat);
    EXPECT_EQ(img->levels[0].rgba[0], 255);
    EXPECT_EQ(img->levels[0].rgba[3], 136); // 8/15 of 255, rounded
}

TEST(Dds, RejectsUnsupportedAndTruncated) {
    std::string err;
    auto pal = ddsHeader(1, 1, 1, 0x60, 8, 0, 0, 0, 0);
    pal.push_back(std::byte{0});
    EXPECT_FALSE(decodeDds(pal, &err)); // palettised: MM1's palettes live in .lut files
    auto dxt = ddsHeader(4, 4, 1, 0x4, 0, 0, 0, 0, 0);
    EXPECT_FALSE(decodeDds(dxt, &err));
    auto shortTop = ddsHeader(2, 2, 1, 0x40, 16, 0xF800, 0x07E0, 0x001F, 0);
    put16(shortTop, 0);
    EXPECT_FALSE(decodeDds(shortTop, &err));
    // A mask with bits beyond the pixel's 16.
    auto wide = ddsHeader(1, 1, 1, 0x40, 16, 0xFFFF0000u, 0x07E0, 0x001F, 0);
    put16(wide, 0xFFFF);
    EXPECT_FALSE(decodeDds(wide, &err));
}

TEST(Dds, ScalesWideChannelMasksWithoutOverflow) {
    // 32 bits a pixel; R takes all of them, then 25 of them. A full channel is 255 either way.
    for (std::uint32_t mask : {0xFFFFFFFFu, 0x01FFFFFFu}) {
        auto d = ddsHeader(1, 1, 1, 0x40, 32, mask, 0, 0, 0);
        put16(d, static_cast<std::uint16_t>(mask & 0xFFFF));
        put16(d, static_cast<std::uint16_t>(mask >> 16));
        std::string err;
        auto img = decodeDds(d, &err);
        ASSERT_TRUE(img) << err;
        EXPECT_EQ(img->levels[0].rgba[0], 255) << std::hex << mask;
    }
}

namespace {

// Invented entries in the sheet's layout: a texture with a night alternate,
// a three-step variation chain and one with a rain (_FALL) version.
constexpr std::string_view kSheet = "name,hood,h,m,l,flags,alternate,sibling,x,y,day,night\r\n"
                                    "PANE_A,0,0,0,1,,PANE_A_N,,32,32,ff102030,ff203040\r\n"
                                    "PANE_A_N,0,0,0,1,n,,,32,32,ff102030,ff203040\r\n"
                                    "D_1,d,0,0,0,t,,D_2,8,8,00000000,00000000\r\n"
                                    "D_2,d,0,0,0,t,,D_3,8,8,00000000,00000000\r\n"
                                    "D_3,d,0,0,0,tu,,,8,8,00000000,00000000\r\n"
                                    "t_turf,0,0,0,1,w,,,32,32,ff304050,ff405060\r\n"
                                    "T_TURF_FALL,0,0,0,1,,,,32,32,ff506070,ff607080\r\n";

} // namespace

TEST(Mm1TexSheet, ParsesFlagsAndColours) {
    std::string err;
    auto sheet = Mm1TexSheet::parse(kSheet, &err);
    ASSERT_TRUE(sheet) << err;
    EXPECT_EQ(sheet->entries().size(), 7u);
    EXPECT_TRUE(sheet->warnings().empty());
    const auto* d3 = sheet->lookup("d_3");
    ASSERT_TRUE(d3);
    EXPECT_EQ(d3->flags, Mm1TexFlag::Transparent | Mm1TexFlag::ClampUOrBoth);
    const auto* turf = sheet->lookup("T_TURF");
    ASSERT_TRUE(turf); // names are stored in upper case
    EXPECT_EQ(turf->flags, Mm1TexFlag::Snowable);
    EXPECT_EQ(turf->dayColor, 0xFF304050u);
}

TEST(Mm1TexSheet, ResolvesVariationsNightAndWeather) {
    auto sheet = Mm1TexSheet::parse(kSheet);
    ASSERT_TRUE(sheet);
    EXPECT_EQ(sheet->variationCount("D_1"), 3);
    EXPECT_EQ(sheet->resolve("D_1", 1, false, Mm1TexWeather::Clear), "D_2");
    EXPECT_EQ(sheet->resolve("D_1", 9, false, Mm1TexWeather::Clear), "D_3"); // stops at the chain's end
    EXPECT_EQ(sheet->resolve("pane_a", 0, true, Mm1TexWeather::Clear), "PANE_A_N");
    EXPECT_EQ(sheet->resolve("pane_a", 0, false, Mm1TexWeather::Clear), "PANE_A");
    EXPECT_EQ(sheet->resolve("T_TURF", 0, false, Mm1TexWeather::Rain), "T_TURF_FALL");
    EXPECT_EQ(sheet->resolve("T_TURF", 0, false, Mm1TexWeather::Snow), "T_TURF"); // no _WIN entry
    EXPECT_EQ(sheet->resolve("NOPE", 0, false, Mm1TexWeather::Clear), "");
}

TEST(Mm1TexSheet, WarnsOnUnknownFlagsAndRejectsShortLines) {
    auto sheet = Mm1TexSheet::parse("header\nA,0,0,0,0,tz,,,1,1,0,0\n");
    ASSERT_TRUE(sheet);
    EXPECT_EQ(sheet->entries()[0].flags, Mm1TexFlag::Transparent);
    EXPECT_EQ(sheet->warnings().size(), 1u);
    std::string err;
    EXPECT_FALSE(Mm1TexSheet::parse("header\nA,0,0\n", &err));
}

// Every 16-bit texture in MM1's CORE.AR (from OPENMM2_MM1_SOURCE) decodes,
// and the texture sheet parses.
TEST(Dds, RetailTexturesAllDecode) {
    MM2_REQUIRE_MM1_DATA();
    const auto files = mm2::test::mm1Files("mm1/tex16", ".dds");
    EXPECT_GE(files.size(), 1800u);
    int failed = 0;
    for (const auto& path : files) {
        std::string err;
        const auto bytes = mm2::test::mm1Data()->readAll(path);
        if (!bytes || !decodeDds(*bytes, &err)) {
            if (++failed <= 5)
                ADD_FAILURE() << path << ": " << err;
        }
    }
    EXPECT_EQ(failed, 0);
    const auto tsh = mm2::test::mm1Data()->readAll("mm1/mtl/global.tsh");
    ASSERT_TRUE(tsh);
    std::string err;
    const auto sheet =
        Mm1TexSheet::parse(std::string_view(reinterpret_cast<const char*>(tsh->data()), tsh->size()), &err);
    ASSERT_TRUE(sheet) << err;
    EXPECT_EQ(sheet->entries().size(), 726u);
}
