// OpenMM2 (not in MM2): the Cops and Robbers gold icon (mmCRHUD's
// wpobj_gold, drawn without depth as MM2 draws it) gets a near depth for the
// filters that read the scene's depth, as the HUD arrow and the dash do, and
// still turns once a frame.
#include "TestData.h"
#include "city/CityData.h"
#include "game/ModelLibrary.h"
#include "game/Strings.h"
#include "game/TextureLibrary.h"
#include "game/session/Hud.h"
#include "game/session/Session.h"
#include "vfs/GameSource.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <vector>

using namespace mm2;
using namespace mm2::game;
using namespace mm2::game::session;

namespace {

// A device that keeps the draw calls (and draws nothing).
class RecordingDevice final : public render::Device {
public:
    const render::DeviceInfo& info() const override { return m_info; }
    render::TextureHandle createTexture(const render::TextureDesc&,
                                        std::span<const render::TextureData>) override {
        return {++m_next};
    }
    void updateTexture(render::TextureHandle, std::uint32_t, const render::Rect&, const void*,
                       std::uint32_t) override {}
    void destroyTexture(render::TextureHandle) override {}
    render::BufferHandle createBuffer(render::BufferKind, std::size_t, const void*) override {
        return {++m_next};
    }
    void updateBuffer(render::BufferHandle, std::size_t, std::span<const std::byte>) override {}
    void destroyBuffer(render::BufferHandle) override {}
    render::BufferSlice uploadTransient(render::BufferKind, std::span<const std::byte>) override {
        return {{++m_next}, 0};
    }
    void applySettings(const render::DisplaySettings&) override {}
    void notifyResized() override {}
    bool beginFrame() override { return true; }
    render::Extent2D outputExtent() const override { return {640, 480}; }
    render::Extent2D sceneExtent() const override { return {640, 480}; }
    void beginScene(const render::ClearValues&) override {}
    void endScene() override {}
    void beginOverlay(const Vec4&) override {}
    void endOverlay() override {}
    void endFrame() override {}
    void setViewport(const render::Viewport&) override {}
    void setScissor(const render::Rect*) override {}
    void clear(const render::ClearValues&) override {}
    void setFrameConstants(const render::FrameConstants&) override {}
    void draw(const render::DrawCall& call) override { calls.push_back(call); }
    void requestCapture() override {}
    bool readCapture(render::Image&) override { return false; }
    void waitIdle() override {}
    const render::FrameStats& stats() const override { return m_stats; }

    std::vector<render::DrawCall> calls;

private:
    render::DeviceInfo m_info;
    render::FrameStats m_stats;
    std::uint32_t m_next = 0;
};

} // namespace

TEST(HudGoldDepth, TheCarriedGoldGetsANearDepthAndTurnsOnceAFrame) {
    MM2_REQUIRE_GAME_DATA();
    const auto source = vfs::probeGameSource(std::getenv("OPENMM2_GAME_DATA"));
    ASSERT_TRUE(source);
    const Strings strings = Strings::load(*source);
    auto city = city::loadCity(*test::gameData(), "london");
    ASSERT_TRUE(city);
    RaceConfig cfg;
    std::string error;
    auto session = Session::create(cfg, *city, *test::gameData(), strings, &error);
    ASSERT_TRUE(session) << error;
    PlayerState player;
    player.transform = session->playerSpawn();

    RecordingDevice dev;
    TextureLibrary textures(dev, *test::gameData());
    ModelLibrary models(dev, *test::gameData());
    const GpuModel* gold = models.get("wpobj_gold");
    ASSERT_TRUE(gold);
    const GpuMesh* goldMesh = gold->find("", asset::Lod::High);
    ASSERT_TRUE(goldMesh);

    Hud hud(dev, textures, models, *test::gameData(), strings, "london", "vpbug");
    CrDisplay cr;
    cr.enabled = true;
    cr.carryingGold = true;
    hud.setCopsAndRobbers(cr);
    hud.setDashFrame(render::FrameConstants{}, Mat44::identity());
    Camera camera;
    camera.transform = Mat34::identity(); // the gold's world matrix is then its spin and place

    // The gold's draws in one drawWorld.
    auto frame = [&] {
        dev.calls.clear();
        hud.drawWorld(*session, camera, player);
        std::vector<render::DrawCall> out;
        for (const auto& call : dev.calls)
            if (call.vertices.buffer == goldMesh->vertices)
                out.push_back(call);
        return out;
    };
    auto expectTurned = [](const render::DrawCall& call, int frames) {
        // mmCRHUD::UpdateGold: 0.05 rad about Y a frame, at (0, 5.5, -13.1).
        const Mat44 want = Mat44::fromMat34([&] {
            Mat34 m = Mat34::rotationY(0.05f * static_cast<float>(frames));
            m.m3 = {0.0f, 5.5f, -13.1f};
            return m;
        }());
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                EXPECT_NEAR(call.constants.world.m[i][j], want.m[i][j], 1e-4f) << frames << " " << i << j;
    };

    // No filter reads the depth: the gold is drawn once, without depth.
    auto plain = frame();
    ASSERT_EQ(plain.size(), 1u);
    EXPECT_TRUE(plain[0].state.colorWrite);
    EXPECT_FALSE(plain[0].state.depthWrite);
    expectTurned(plain[0], 1);

    // Motion blur on: drawn again as depth alone, at the same spin.
    render::PostProcess post;
    post.motionBlur = 0.5f;
    ASSERT_TRUE(post.readsDepth());
    dev.setPostProcess(post);
    for (int n = 2; n <= 3; ++n) {
        auto draws = frame();
        ASSERT_EQ(draws.size(), 2u);
        EXPECT_TRUE(draws[0].state.colorWrite);
        EXPECT_FALSE(draws[0].state.depthWrite);
        EXPECT_FALSE(draws[1].state.colorWrite);
        EXPECT_TRUE(draws[1].state.depthWrite);
        expectTurned(draws[0], n);
        expectTurned(draws[1], n);
    }

    // Not carrying it: neither draw.
    cr.carryingGold = false;
    hud.setCopsAndRobbers(cr);
    EXPECT_TRUE(frame().empty());
}
