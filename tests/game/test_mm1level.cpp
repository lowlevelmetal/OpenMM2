// OpenMM2 (not in MM2): MM1 cities' collision (game::Mm1Level).
#include "TestData.h"
#include "city/Mm1City.h"
#include "city/RoomInfo.h"
#include "game/Mm1Level.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace mm2;
using mm2::game::Mm1Level;

TEST(Mm1Level, MapsMm1MaterialsToMm2ByName) {
    EXPECT_EQ(Mm1Level::mm2MaterialFor("TBPARK03GRASS"), "grass");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("T_GRASS"), "grass");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("BUSH"), "grass");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("DIRT"), "dirt");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("T_WATER"), "deepwater");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("FLAGSTONE"), "cobblestone");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("RD2LANE_COB"), "cobblestone");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("SDWLK"), "_default");
    EXPECT_EQ(Mm1Level::mm2MaterialFor("RINTER"), "_default");
}

// Chicago from OPENMM2_MM1_SOURCE: the level builds, its water cells are the
// ones MM1's room flags mark, at their water planes' heights, and a car on a
// drawbridge over the river is in the bridge's cell, not the river's.
TEST(Mm1Level, ChicagosWaterFollowsItsRoomFlags) {
    MM2_REQUIRE_MM1_DATA();
    const vfs::Vfs& v = *test::mm1Data();
    std::string err;
    auto chicago = city::loadMm1City(v, "chicago", &err);
    ASSERT_TRUE(chicago) << err;
    const Mm1Level level(*chicago, v, [](std::string_view) { return -1; });
    EXPECT_GT(level.polygonCount(), 20000);

    const auto flags = city::mm1LevelRoomFlags(*chicago);
    int water = 0;
    for (std::size_t cell = 0; cell < flags.size(); ++cell) {
        if (!(flags[cell] & city::LevelRoomFlag::WaterOfDeath))
            continue;
        ++water;
        const auto height = level.waterLevel(static_cast<int>(cell));
        ASSERT_TRUE(height) << "water cell " << cell << " has no water plane";
        // The river lies 5 m down, the lake at the streets' level.
        EXPECT_FLOAT_EQ(*height, cell <= 90 ? -5.0f : 0.0f) << cell;
    }
    EXPECT_EQ(water, 15); // cells 81-95
    EXPECT_FALSE(level.waterLevel(300));

    // A point on one of the drawbridges' decks, and one in the river under it.
    const int onBridge = level.findRoom({-17.5f, 0.5f, -547.0f}, 0);
    const int inRiver = level.findRoom({-17.5f, -6.0f, -547.0f}, 0);
    ASSERT_GT(onBridge, 0);
    ASSERT_GT(inRiver, 0);
    ASSERT_LT(static_cast<std::size_t>(std::max(onBridge, inRiver)), flags.size());
    EXPECT_FALSE(flags[static_cast<std::size_t>(onBridge)] & city::LevelRoomFlag::WaterOfDeath);
    EXPECT_TRUE(flags[static_cast<std::size_t>(onBridge)] & city::LevelRoomFlag::Bridge); // no skid tracks
    EXPECT_TRUE(flags[static_cast<std::size_t>(inRiver)] & city::LevelRoomFlag::WaterOfDeath);
}
