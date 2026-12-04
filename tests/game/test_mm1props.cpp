// OpenMM2 Enhanced: MM1's props (mmBangerData) through MM2's banger data.
#include "game/bangers/BangerData.h"
#include "game/bangers/BangerSet.h"

#include <gtest/gtest.h>

using namespace mm2::game::bangers;

namespace {

// A synthetic street light in MM1's mmBangerData layout, with invented values:
// MiniParser's object addresses, the birth rule's class name, MSVC's
// three-digit exponents, trailing spaces after values and the PartNames list
// MM2's reader does not know.
constexpr std::string_view kStreetLight = R"(mmBangerData :0badf00d {
    NodeName "tpsynlamp"
    AudioId 7
    Size 3.5 9.25 0.5
    CG -1.5 4.75 -2.5e-007
    Offset 0 0 0
    GlowOffset -1.25 4.5 0
    Mass 1500
    Elasticity 0.25
    Friction 0.75
    ImpulseLimit2 4.5e+007
    SpinAxis 0
    Flash 0
    CollisionType 4
    NumParts 2
    PartNames [
"BREAK_SYNLAMP01"
"BREAK_SYNLAMP02"
        ]
    BirthRule asBirthRule :0badf04c {
            Position 0 0.5 0
            PositionVar 0.25 0 0.25
            Velocity 0 2 0
            VelocityVar 1 0.5 1
            Life 2.5
            LifeVar 0.5
            Mass 3
            MassVar 0
            Radius 0.75
            RadiusVar 0.25
            Drag 0.5
            DragVar 0
            DRadius 0.125
            DRadiusVar 0
            DAlpha -4
            DAlphaVar 0
            DRotation 6
            DRotationVar 2
            InitialBlast 5
            SpewRate 0
            SpewTimeLimit 0
            Gravity -4.5
            TexFrameStart 0
            TexFrameEnd 3
            BirthFlags 0
        }
    TexNumber 0
    BillFlags 32
    YRadius 0.125
}
)";

} // namespace

TEST(Mm1Props, Mm2ReadsMm1BangerData) {
    std::string err;
    auto d = parseMm1BangerData("tpsynlamp", kStreetLight, &err);
    ASSERT_TRUE(d) << err;
    EXPECT_FLOAT_EQ(d->size.y, 9.25f);
    EXPECT_FLOAT_EQ(d->cg.x, -1.5f);
    EXPECT_FLOAT_EQ(d->cg.z, -2.5e-7f);
    EXPECT_FLOAT_EQ(d->mass, 1500.0f);
    EXPECT_FLOAT_EQ(d->impulseLimit2, 4.5e7f);
    // MM1's CollisionType 4 (a prop colliding with terrain and movers) as
    // MM2's 0x10, and MM1's bound (bnd/<name>_bnd.bnd) for it.
    EXPECT_EQ(d->collisionType, 0x10);
    EXPECT_TRUE(d->mm1);
    EXPECT_EQ(d->numParts, 2);
    EXPECT_EQ(d->billFlags, 32);
    EXPECT_FLOAT_EQ(d->yRadius, 0.125f);
    // MM1's AudioId is the prop's impact sound.
    EXPECT_EQ(d->colliderId, 7);
    ASSERT_EQ(d->glowOffsets.size(), 1u);
    EXPECT_FLOAT_EQ(d->glowOffsets[0].x, -1.25f);
    // The birth rule behind its class name and address, read by field name.
    ASSERT_TRUE(d->birthRule);
    EXPECT_FLOAT_EQ(d->birthRule->life, 2.5f);
    EXPECT_FLOAT_EQ(d->birthRule->gravity, -4.5f);
    EXPECT_EQ(d->birthRule->texFrameEnd, 3);
}

// MM1's trees (BillFlags 31) are billboards at every level of detail
// (mmBangerInstance::Draw); the street light (32) never is.
TEST(Mm1Props, BillboardFlagsPerLevelOfDetail) {
    using mm2::asset::Lod;
    for (Lod lod : {Lod::High, Lod::Medium, Lod::Low, Lod::VeryLow})
        EXPECT_TRUE(mm1Billboard(31, lod));
    EXPECT_FALSE(mm1Billboard(32, Lod::High));
    EXPECT_TRUE(mm1Billboard(0x8, Lod::High));
    EXPECT_FALSE(mm1Billboard(0x8, Lod::Medium));
    EXPECT_TRUE(mm1Billboard(0x1, Lod::VeryLow));
    EXPECT_FALSE(mm1Billboard(31, Lod::None));
}

// agiViewParameters::SetBillY: the card's +Z turns to the eye about its up
// axis, whatever the eye's height.
TEST(Mm1Props, BillboardTurnsAboutTheUpAxis) {
    mm2::Mat34 m;
    m.m0 = {1, 0, 0};
    m.m1 = {0, 1, 0};
    m.m2 = {0, 0, 1};
    m.m3 = {10, 2, 10};
    const mm2::Mat34 b = billboardY(m, {20, 30, 10});
    EXPECT_NEAR(b.m2.x, 1.0f, 1e-6f);
    EXPECT_NEAR(b.m2.y, 0.0f, 1e-6f);
    EXPECT_NEAR(b.m2.z, 0.0f, 1e-6f);
    EXPECT_NEAR(b.m0.x, 0.0f, 1e-6f);
    EXPECT_NEAR(b.m0.z, -1.0f, 1e-6f);
    EXPECT_FLOAT_EQ(b.m1.y, 1.0f);
    EXPECT_FLOAT_EQ(b.m3.x, 10.0f);
    // Straight above: unchanged.
    const mm2::Mat34 up = billboardY(m, {10, 50, 10});
    EXPECT_FLOAT_EQ(up.m2.z, 1.0f);
}
