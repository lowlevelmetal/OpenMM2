#pragma once

#include "game/fx/EffectLibrary.h"
#include "game/fx/ParticleRenderer.h"
#include "game/fx/Particles.h"

namespace mm2::game::fx {

// Rain around the camera, as MM2 sets it up for weather 3: 200 particles of
// tune/rain.asbirthrule spewed by the rule (200 per second) from texture
// ptx_rain (4 x 4 frames, a random one each), born 10 m above and 10 m in
// front of the camera (camera space (0, 10, -10), set every frame in
// cityLevel::DrawRooms). Drops stop and vanish below the rule's Height
// (0: the rain file has none). The caller skips drawing where the camera is
// under cover (see RaceScreen).
//
// MM2 has no snow weather (its menus offer weather 0-3); OpenMM2's snow
// option uses MM1's leftover tune/snow.asbirthrule (frames 5-7 of
// ptx_rain, the small flakes) from an emitter 6 m above and 6 m ahead of
// the camera on the horizontal (OpenMM2 addition).
//
// OpenMM2's heavier weather (`heavy`: the HeavyWeather tweak, off by
// default; not in MM2 or MM1): at MM2's size the drops and flakes are a few
// pixels where they fall round the car, so the rain is drawn 2.5 and the
// snow 4 times as large, the snow falling 6 times as thick, from a pool of
// 1000. Values chosen by eye.
class Weather {
public:
    enum class Kind { None, Rain, Snow };

    // Particles in the pool (the weather Init's 200).
    static constexpr int kParticles = 200;
    // OpenMM2 heavier weather: the pool (heavy snow keeps more than 200
    // alive at once), the sizes and the snow's rate.
    static constexpr int kHeavyParticles = 1000;
    static constexpr float kHeavyRainScale = 2.5f;
    static constexpr float kHeavySnowScale = 4.0f;
    static constexpr float kHeavySnowDensity = 6.0f;

    Weather(const EffectLibrary& library, Kind kind, bool heavy = false);
    // The same from the weather's rule (null: none).
    Weather(const BirthRule* rule, Kind kind, bool heavy = false);
    Kind kind() const { return m_kind; }
    bool heavy() const { return m_heavy; }
    // What the particles are born by: the weather's rule (scaled when heavy).
    const BirthRule& rule() const { return m_rule; }

    // Moves the emitter with the camera and runs the 60 Hz updates.
    void update(float dt, const Mat34& camera);
    void draw(render::Device& device, TextureLibrary& textures, ParticleRenderer& cards, const Mat34& camera);
    const ParticleSystem& particles() const { return m_system; }

private:
    Kind m_kind;
    bool m_heavy = false;
    BirthRule m_rule;
    ParticleSystem m_system;
    FixedTicker m_ticker;
    bool m_ok = false;
};

} // namespace mm2::game::fx
