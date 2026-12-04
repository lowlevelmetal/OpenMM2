// MM1 city object lists (.bng, .fcd) and their placement matrices.
#include "TestData.h"
#include "asset/AssetTestUtil.h"
#include "city/CityData.h"
#include "city/Mm1City.h"
#include "city/Mm1Instances.h"
#include "city/RoomInfo.h"
#include "vfs/DirectoryFs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace mm2;
using namespace mm2::city;

TEST(Mm1Instances, ParsesBangers) {
    Bytes w;
    w.u32(2);
    w.u16(7).u16(0x18).vec(1, 0, 2).vec(2, 0, 2).str("tpsynmeter").u8(0);
    w.u16(9).u16(0x58).vec(-3, 0.5f, 4).vec(-3, 0.5f, 5).str("tpsynlamp").u8(0);
    std::string err;
    auto b = parseMm1Bng(w.data, &err);
    ASSERT_TRUE(b) << err;
    ASSERT_EQ(b->size(), 2u);
    EXPECT_EQ((*b)[0].cell, 7);
    EXPECT_EQ((*b)[0].flags, 0x18);
    EXPECT_EQ((*b)[0].name, "tpsynmeter");
    EXPECT_EQ((*b)[1].ahead.z, 5.f);
}

TEST(Mm1Instances, ParsesFacadesAndRejectsTrailingBytes) {
    Bytes w;
    w.u32(1).u16(120).u16(0x21); // one record: cell, flags
    w.vec(0, 0.25f, 0).vec(24, 0.25f, 0).vec(60, -0.25f, 0).f32(23.5f).str("testbldg").u8(0);
    std::string err;
    auto f = parseMm1Fcd(w.data, &err);
    ASSERT_TRUE(f) << err;
    ASSERT_EQ(f->size(), 1u);
    EXPECT_EQ((*f)[0].name, "testbldg");
    EXPECT_EQ((*f)[0].sides.x, 60.f);
    EXPECT_FLOAT_EQ((*f)[0].width, 23.5f);

    // A text-mode CR LF conversion (the bug once in mm2tool cat) leaves bytes over.
    w.data.push_back(std::byte{0x0D});
    EXPECT_FALSE(parseMm1Fcd(w.data, &err));
    // A truncated record.
    Bytes t;
    t.u32(1).u16(1).u16(1).vec(0, 0, 0);
    EXPECT_FALSE(parseMm1Fcd(t.data, &err));
}

TEST(Mm1Instances, MatrixFromPointsStretchesAlongTheFront) {
    // A front about 12 m long along +Z, for a mesh 24 m wide.
    const Mat34 m = mm1MatrixFromPoints({10, 2, 5}, {10, 1, 17}, 24.0f);
    EXPECT_NEAR(m.m0.x, 0.0f, 1e-6f);
    EXPECT_NEAR(m.m0.mag(), std::sqrt(145.0f) / 24.0f, 1e-5f); // |end - start| / width
    EXPECT_EQ(m.m1.y, 1.0f);
    // z = unit(x) cross y: for x along +Z (and slightly down) z points -X.
    EXPECT_LT(m.m2.x, -0.99f);
    // The origin is the start, lowered to the end's height.
    EXPECT_EQ(m.m3.x, 10.f);
    EXPECT_EQ(m.m3.y, 1.f);
    // The mesh's far corner (width, 0, 0) lands on the end point in x/z.
    const Vec3 far = m.transform({24.0f, 0.0f, 0.0f});
    EXPECT_NEAR(far.z, 17.0f, 1e-4f);
}

TEST(Mm1Instances, FacadeMatrixDropsTheSlope) {
    // A facade whose end is 6.5 m below its start (as an elevated road's
    // are). mmYInstance keeps only m0's x and z, so the facade stays level
    // at the lowered origin.
    const Vec3 start{-120.5f, 18.0f, 64.25f}, end{-106.0f, 11.5f, 61.0f};
    const Mat34 full = mm1MatrixFromPoints(start, end, 22.0f);
    const Mat34 m = mm1FacadeMatrix(start, end, 22.0f);
    EXPECT_EQ(m.m0.y, 0.0f);
    EXPECT_FLOAT_EQ(m.m0.x, full.m0.x);
    EXPECT_FLOAT_EQ(m.m0.z, full.m0.z);
    EXPECT_EQ(m.m1.y, 1.0f);
    EXPECT_EQ(m.m2.y, 0.0f);
    EXPECT_NEAR(m.m2.mag(), 1.0f, 1e-5f);
    EXPECT_NEAR(m.m2.dot(m.m0), 0.0f, 1e-5f);
    EXPECT_FLOAT_EQ(m.m3.y, 11.5f);
    // Both ends of the mesh at the same height.
    EXPECT_FLOAT_EQ(m.transform({-24.0f, -1.0f, 0.0f}).y, m.transform({24.0f, -1.0f, 0.0f}).y);
    // A level front is unchanged.
    const Mat34 a = mm1MatrixFromPoints({10, 2, 5}, {10, 2, 17}, 24.0f);
    const Mat34 b = mm1FacadeMatrix({10, 2, 5}, {10, 2, 17}, 24.0f);
    EXPECT_NEAR(b.m2.x, a.m2.x, 1e-6f);
    EXPECT_NEAR(b.m0.z, a.m0.z, 1e-6f);
}

TEST(Mm1Instances, ShearMatrixKeepsTheSlopeAndTheStart) {
    // A 40 m piece going down 4 m, modelled 20 m wide: x stretched twice
    // along the slope, y straight up, origin at the start (not lowered).
    const Mat34 m = mm1ShearMatrix({0, 10, 0}, {0, 6, -40}, 20.0f);
    const float len = std::sqrt(40.0f * 40.0f + 4.0f * 4.0f);
    EXPECT_NEAR(m.m0.y, -4.0f / len * (len / 20.0f), 1e-5f);
    EXPECT_NEAR(m.m0.z, -40.0f / len * (len / 20.0f), 1e-5f);
    EXPECT_FLOAT_EQ(m.m1.y, 1.0f);
    EXPECT_NEAR(m.m2.x, 40.0f / len, 1e-5f); // (-u.z, 0, u.x)
    EXPECT_FLOAT_EQ(m.m2.y, 0.0f);
    EXPECT_FLOAT_EQ(m.m3.y, 10.0f);
    // The model's far end (x = 20) lands on the end point.
    const Vec3 far = m.transform({20.0f, 0.0f, 0.0f});
    EXPECT_NEAR(far.y, 6.0f, 1e-4f);
    EXPECT_NEAR(far.z, -40.0f, 1e-4f);
    // MatrixFromPoints lowers the origin to the end's height instead.
    EXPECT_FLOAT_EQ(mm1MatrixFromPoints({0, 10, 0}, {0, 6, -40}, 20.0f).m3.y, 6.0f);
}

TEST(Mm1Instances, BuildingMatrixUsesThePointsAsAxes) {
    const Mat34 m = mm1BuildingMatrix({1, 0, 1}, {3, 0, 1}, {1, 0, -2});
    EXPECT_EQ(m.m0.x, 2.f);
    EXPECT_EQ(m.m2.z, -3.f);
    EXPECT_EQ(m.m1.y, 1.f);
    EXPECT_EQ(m.m3.x, 1.f);
}

TEST(Mm1City, ParsesCellsWithAndWithoutTags) {
    int maxCells = 0;
    std::string err;
    // Invented cells in the layout of MM1's city/<city>.cells.
    auto cells = parseMm1Cells("3\r\n10\r\n1,111,0,0\r\n2,222,4,1,6\r\n9,333\r\n", &maxCells, &err);
    ASSERT_TRUE(cells) << err;
    EXPECT_EQ(maxCells, 11); // LoadCells: the max id + 1
    ASSERT_EQ(cells->size(), 3u);
    EXPECT_EQ((*cells)[0].cullFlags, 111);
    EXPECT_EQ((*cells)[1].roomFlags, 4);
    ASSERT_EQ((*cells)[1].visitTags.size(), 1u);
    EXPECT_EQ((*cells)[1].visitTags[0], 6);
    EXPECT_EQ((*cells)[2].index, 9);
    EXPECT_FALSE(parseMm1Cells("2\n5\n1,0\n9,0\n", nullptr, &err)); // id above the max
    EXPECT_FALSE(parseMm1Cells("5\n10\n1,0\n", nullptr, &err));     // fewer lines than counted
}

TEST(Mm1City, ParsesPortalsIntoPolygons) {
    Bytes w;
    w.u32(0).u32(2);
    // Two edges: flags 1, cells 3 and 4, 5 m high, from (0,0,0) to (10,0,0).
    w.data.push_back(std::byte{1});
    w.data.push_back(std::byte{2});
    w.u16(0).u16(3).u16(4).f32(5.0f).vec(0, 0, 0).vec(10, 0, 0);
    // Three edges: an extra corner follows the record.
    w.data.push_back(std::byte{3});
    w.data.push_back(std::byte{3});
    w.u16(0).u16(4).u16(5).f32(2.0f).vec(0, 0, 0).vec(4, 0, 0).vec(2, -1, 0);
    std::string err;
    auto p = parseMm1Portals(w.data, &err);
    ASSERT_TRUE(p) << err;
    ASSERT_EQ(p->size(), 2u);
    ASSERT_EQ((*p)[0].polygon.size(), 4u);
    EXPECT_EQ((*p)[0].polygon[0].y, 5.f); // the top edge first
    EXPECT_EQ((*p)[0].polygon[2].x, 10.f);
    ASSERT_EQ((*p)[1].polygon.size(), 5u);
    EXPECT_EQ((*p)[1].polygon[3].y, -1.f); // the extra corner before the start
    EXPECT_EQ((*p)[1].cell2, 5);

    w.data.push_back(std::byte{0});
    EXPECT_FALSE(parseMm1Portals(w.data, &err)); // trailing bytes
}

TEST(Mm1City, ParsesBridgeSetsAndLeafFrames) {
    // Invented positions in the .gizmo layout: two leaves 66 m apart and a gate.
    const auto sets = parseMm1Gizmo("TestBridgeA\r\n"
                                    "\ttpdrawbridge06,0,40.0,0.0,-200.0,55.0,0.0,-200.0\r\n"
                                    "\ttpcrossgate06,0,55.0,0.15,-199.0,56.0,0.15,-199.0\r\n"
                                    "\ttpdrawbridge06,0,40.0,0.0,-266.0,25.0,0.0,-266.0\r\n"
                                    "TestBridgeA\r\n"
                                    "TestBridgeB\r\n"
                                    "\ttpdrawbridge06,0,1,0,2,3,0,2\r\n"
                                    "TestBridgeB\r\n");
    ASSERT_EQ(sets.size(), 2u);
    EXPECT_EQ(sets[0].name, "TestBridgeA");
    ASSERT_EQ(sets[0].parts.size(), 3u);
    EXPECT_TRUE(sets[0].parts[0].leaf());
    EXPECT_FALSE(sets[0].parts[1].leaf());
    EXPECT_EQ(sets[1].parts.size(), 1u);
    // Both leaves reach 32.5 m along their -Z into the gap between them.
    const Vec3 tip1 = sets[0].parts[0].matrix().transform({0, 0, -32.5f});
    const Vec3 tip2 = sets[0].parts[2].matrix().transform({0, 0, -32.5f});
    EXPECT_NEAR(tip1.z, -232.5f, 0.01f);
    EXPECT_NEAR(tip2.z, -233.5f, 0.01f);
    EXPECT_NEAR(tip1.x, 40.0f, 0.01f);
}

TEST(Mm1City, ParsesLightingRows) {
    // Invented values in the layout of MM1's tune/lighting.csv: a header line
    // (skipped), a row of 28 fields plus one more (ignored), a short row.
    const auto rows = parseMm1Lighting(
        "header\r\n"
        "3,2,1.25,0.4,0.9,0.7,0.55,-1.75,0.3,0.35,0.45,0.65,0.75,0.2,0.5,0.55,0.6,0.15,0.25,0.3,750,120,140,"
        "160,96,40,45,50,ignored\r\n"
        "short,row\r\n");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].timeOfDay, 3);
    EXPECT_EQ(rows[0].weather, 2);
    EXPECT_FLOAT_EQ(rows[0].sunPitch, 0.4f);
    EXPECT_FLOAT_EQ(rows[0].sunColor.y, 0.7f);
    EXPECT_FLOAT_EQ(rows[0].fill1Heading, -1.75f);
    EXPECT_FLOAT_EQ(rows[0].fill2Heading, 0.75f);
    EXPECT_FLOAT_EQ(rows[0].ambient.z, 0.3f);
    EXPECT_FLOAT_EQ(rows[0].fogEnd, 750.0f);
    EXPECT_EQ(rows[0].fogColor[0], 120);
    EXPECT_FLOAT_EQ(rows[0].shadowAlpha, 96.0f);
    EXPECT_EQ(rows[0].shadowColor[2], 50);
}

TEST(Mm1City, ListsMm1CitiesBesideMm2Ones) {
    namespace fs = std::filesystem;
    const test::TempDir dir("mm1_list");
    const fs::path& root = dir.path();
    fs::create_directories(root / "tune");
    fs::create_directories(root / "mm1" / "city");
    std::ofstream(root / "tune" / "london.cinfo") << "LocalizedName=London\nMapName=london\nRaceDir=london\n";
    std::ofstream(root / "mm1" / "city" / "chicago.cells") << "0\n0\n";
    std::ofstream(root / "mm1" / "city" / "detroit.cells") << "0\n0\n";
    fs::create_directories(root / "mm1" / "tune");
    std::ofstream(root / "mm1" / "tune" / "chicago.cinfo")
        << "LocalizedName=Chicago\nMapName=chicago\nRaceDir=chicago\nBlitzCount=2\n"
           "BlitzNames=First Test Run|Second Test Run\n"; // invented race names
    vfs::Vfs v;
    v.mount(std::make_shared<vfs::DirectoryFs>(root));
    const auto cities = listCities(v);
    ASSERT_EQ(cities.size(), 3u);
    EXPECT_EQ(cities[0].mapName, "chicago"); // sorted by map name
    EXPECT_EQ(cities[0].localizedName, "Chicago");
    EXPECT_TRUE(cities[0].mm1);
    EXPECT_EQ(cities[0].blitzCount, 2); // from MM1's own .cinfo
    ASSERT_EQ(cities[0].blitzNames.size(), 2u);
    EXPECT_EQ(cities[0].blitzNames[1], "Second Test Run");
    EXPECT_EQ(raceFolder(cities[0]), "mm1/race/chicago/");
    EXPECT_EQ(cities[1].localizedName, "Detroit"); // no .cinfo: the map's name
    EXPECT_EQ(cities[1].blitzCount, 0);
    EXPECT_EQ(cities[2].mapName, "london");
    EXPECT_FALSE(cities[2].mm1);
    EXPECT_EQ(raceFolder(cities[2]), "race/london/");
}

TEST(Mm1City, RoomFlagsFollowMmCellRendererInit) {
    // Chicago (a map name starting with 'c') adds flags by cell; others keep the file's.
    EXPECT_EQ(mm1CellRoomFlags("chicago", 300, 0), 0);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 150, 0), 0x20);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 36, 0), 0x20 | Mm1RoomFlag::NoSkid);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 300, Mm1RoomFlag::Static),
              Mm1RoomFlag::Static | Mm1RoomFlag::NoSkid);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 300, Mm1RoomFlag::Water), Mm1RoomFlag::Water | 0x20);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 5, 1), 1 | 0x20 | 0x80);
    EXPECT_EQ(mm1CellRoomFlags("chicago", 1352, 0), 0x100);
    EXPECT_EQ(mm1CellRoomFlags("detroit", 36, Mm1RoomFlag::Static), Mm1RoomFlag::Static);

    // As MM2's lvlRoomInfo flags, by cell.
    Mm1City city;
    city.name = "chicago";
    city.maxCells = 12;
    const std::vector<std::pair<int, int>> cells{{1, 1}, {2, 3}, {3, 4}, {4, 16}, {5, 0}, {11, 2}};
    for (const auto& [index, flags] : cells)
        city.cells.push_back(Mm1Cell{index, 0, flags, {}});
    const auto level = mm1LevelRoomFlags(city);
    ASSERT_EQ(level.size(), 12u);
    constexpr std::uint16_t kCovered = LevelRoomFlag::Subterranean | LevelRoomFlag::Covered;
    EXPECT_EQ(level[0], 0);
    EXPECT_EQ(level[1], kCovered);
    EXPECT_EQ(level[2], kCovered);
    EXPECT_EQ(level[3], LevelRoomFlag::WaterOfDeath);
    EXPECT_EQ(level[4], LevelRoomFlag::Bridge); // no skid tracks
    EXPECT_EQ(level[5], 0);
    EXPECT_EQ(level[11], kCovered);
    // A cell id past maxCells is left out rather than indexed.
    city.cells.push_back(Mm1Cell{40, 0, 4, {}});
    EXPECT_EQ(mm1LevelRoomFlags(city).size(), 12u);
}

TEST(Mm1City, LoadsTheExtentWhateverTheSpacing) {
    namespace fs = std::filesystem;
    const test::TempDir dir("mm1_extent");
    const fs::path& root = dir.path();
    fs::create_directories(root / "mm1" / "city");
    std::ofstream(root / "mm1" / "city" / "testcity.cells") << "1\n4\n2,0\n";
    {
        std::ofstream ptl(root / "mm1" / "city" / "testcity.ptl", std::ios::binary);
        ptl.write("\0\0\0\0\0\0\0\0", 8); // no portals
    }
    std::ofstream(root / "mm1" / "city" / "testcity.ext") << "-100.5\t-200\r\n300 400.25\n";
    vfs::Vfs v;
    v.mount(std::make_shared<vfs::DirectoryFs>(root));
    std::string err;
    auto city = loadMm1City(v, "testcity", &err);
    ASSERT_TRUE(city) << err;
    ASSERT_TRUE(city->extent);
    EXPECT_FLOAT_EQ((*city->extent)[0], -100.5f);
    EXPECT_FLOAT_EQ((*city->extent)[1], -200.0f);
    EXPECT_FLOAT_EQ((*city->extent)[2], 300.0f);
    EXPECT_FLOAT_EQ((*city->extent)[3], 400.25f);

    // Not four finite numbers: no extent, and a warning.
    std::ofstream(root / "mm1" / "city" / "testcity.ext") << "1 2 nan 4\n";
    vfs::Vfs v2;
    v2.mount(std::make_shared<vfs::DirectoryFs>(root));
    auto bad = loadMm1City(v2, "testcity", &err);
    ASSERT_TRUE(bad) << err;
    EXPECT_FALSE(bad->extent);
    EXPECT_NE(std::ranges::find(bad->warnings, "mm1/city/testcity.ext: expected four numbers"),
              bad->warnings.end());
}

TEST(Mm1BridgeTuning, DefaultsAreMm1Constructors) {
    const Mm1BridgeTuning t;
    EXPECT_FLOAT_EQ(t.bridgeDelta, 0.2f);
    EXPECT_FLOAT_EQ(t.bridgeOnGoal, 0.471238941f);
    EXPECT_FLOAT_EQ(t.bridgeOnDelay, 0.9f);
    EXPECT_FLOAT_EQ(t.gateOffGoal, -1.57079637f);
    EXPECT_FLOAT_EQ(t.gateOffDelay, 4.3f);
    const Mm1BridgeSetTuning s;
    EXPECT_EQ(s.initialPos, 0);
    EXPECT_FLOAT_EQ(s.downInterval, 10.0f);
    EXPECT_FLOAT_EQ(s.upInterval, 1.0f);
    EXPECT_FALSE(s.triggered);
    EXPECT_FLOAT_EQ(s.triggerDist2, 100.0f);
}

TEST(Mm1BridgeTuning, FileOverridesInOrderAndKeepsTheRest) {
    // Invented values in the layout of MM1's tune/*.mmbridgemgr (MSVC's
    // spellings of infinity and of exponents included).
    const char* text = "mmBridgeMgr :00000000 {\r\n"
                       "    BridgeDelta 0.25 \r\n"
                       "    BridgeOnDelay 1.25\r\n"
                       "    GateOffDelay 6.5\r\n"
                       "    Bridges [\r\n"
                       "         mmBridgeSet :00000000 {\r\n"
                       "             InitialPos 1 \r\n"
                       "             DownInterval 12 \r\n"
                       "             UpInterval 7\r\n"
                       "             Triggered 1 \r\n"
                       "             TriggerTimeout 1.#INF \r\n"
                       "             TriggerPos 40.5 2e-005 -120.25\r\n"
                       "             TriggerDist2 900.5 \r\n"
                       "         }\r\n"
                       "        ]\r\n"
                       "}\r\n";
    Mm1BridgeTuning defaults;
    defaults.sets.resize(2);
    defaults.sets[1].downInterval = 33.0f;
    const auto t = parseMm1BridgeTuning(text, defaults);
    EXPECT_FLOAT_EQ(t.bridgeDelta, 0.25f);
    EXPECT_FLOAT_EQ(t.bridgeOnDelay, 1.25f);
    EXPECT_FLOAT_EQ(t.gateOffDelay, 6.5f);
    EXPECT_FLOAT_EQ(t.gateDelta, 0.6f); // not in the file
    ASSERT_EQ(t.sets.size(), 2u);
    EXPECT_EQ(t.sets[0].initialPos, 1);
    EXPECT_FLOAT_EQ(t.sets[0].downInterval, 12.0f);
    EXPECT_FLOAT_EQ(t.sets[0].upInterval, 7.0f);
    EXPECT_TRUE(t.sets[0].triggered);
    EXPECT_TRUE(std::isinf(t.sets[0].triggerTimeout));
    EXPECT_FLOAT_EQ(t.sets[0].triggerPos.y, 2e-5f);
    EXPECT_FLOAT_EQ(t.sets[0].triggerPos.z, -120.25f);
    EXPECT_FLOAT_EQ(t.sets[0].triggerDist2, 900.5f);
    EXPECT_FLOAT_EQ(t.sets[1].downInterval, 33.0f); // the file lists one set
}

TEST(Mm1BridgeTuning, NumbersThatAreNotFiniteReadAsZero) {
    // from_chars reads "nan" and "inf"; only MSVC's "1.#INF" is MM1's infinity.
    const auto t = parseMm1BridgeTuning("mmBridgeMgr :0 {\nBridgeDelta nan\nBridges [\nmmBridgeSet :0 {\n"
                                        "InitialPos nan\nDownInterval 1e300\n}\n]\n}\n",
                                        Mm1BridgeTuning{});
    EXPECT_EQ(t.bridgeDelta, 0.0f);
    ASSERT_EQ(t.sets.size(), 1u);
    EXPECT_EQ(t.sets[0].initialPos, 0);
    EXPECT_EQ(t.sets[0].downInterval, 0.0f);
    const auto rows = parseMm1Lighting("header\r\n"
                                       "nan,inf,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,600,1,2,3,4,5,6,7,\r\n");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].timeOfDay, 0);
    EXPECT_EQ(rows[0].weather, 0);
}

// Chicago from OPENMM2_MM1_SOURCE: every file loadMm1City reads parses (the
// .fcd and .bng to their last byte), and MM1's room flags mark the river and
// lake cells as water and Lower Wacker as covered.
TEST(Mm1City, LoadsRetailChicago) {
    MM2_REQUIRE_MM1_DATA();
    std::string err;
    const auto c = loadMm1City(*test::mm1Data(), "chicago", &err);
    ASSERT_TRUE(c) << err;
    // The only warnings are the 63 portals to cells the .cells file lacks.
    int danglingPortals = 0;
    for (const auto& w : c->warnings) {
        if (w.starts_with("portal ") && w.ends_with(": no such cell"))
            ++danglingPortals;
        else
            ADD_FAILURE() << w;
    }
    EXPECT_EQ(danglingPortals, 63);
    EXPECT_EQ(c->facades.size(), 3389u);
    EXPECT_EQ(c->bangers.size(), 5941u);
    EXPECT_GT(c->cells.size(), 900u);
    EXPECT_FALSE(c->portals.empty());
    EXPECT_FALSE(c->lighting.empty());
    EXPECT_TRUE(c->extent);
    EXPECT_TRUE(c->cellLocator);
    EXPECT_FALSE(c->bridges.empty());
    const auto flags = mm1LevelRoomFlags(*c);
    int water = 0, covered = 0;
    for (std::size_t cell = 0; cell < flags.size(); ++cell) {
        if (flags[cell] & LevelRoomFlag::WaterOfDeath) {
            ++water;
            EXPECT_TRUE(cell >= 81 && cell <= 95) << cell;
        }
        covered += (flags[cell] & LevelRoomFlag::Covered) ? 1 : 0;
    }
    EXPECT_EQ(water, 15);
    EXPECT_GT(covered, 0);
}
