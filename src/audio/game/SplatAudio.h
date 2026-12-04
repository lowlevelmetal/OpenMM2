#pragma once

// OpenMM2 only (the PED GIBS option): the sound of a pedestrian bursting. The
// game's data has none, so it is made here: a thump, a wet burst of noise and
// the bits coming down.

#include "audio/Mixer.h"
#include "core/Math.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace mm2::audio::game {

// One splat: 16-bit mono at 22050 Hz, the same for the same seed.
SoundBuffer makeSplat(std::uint32_t seed);

class SplatAudio {
public:
    static constexpr int kVariants = 3;

    explicit SplatAudio(Mixer& mixer);

    // A splat at `position` (world), louder and lower the harder the hit
    // (`strength` 0..1).
    void play(const Vec3& position, float strength);

private:
    Mixer& m_mixer;
    std::vector<std::shared_ptr<const SoundBuffer>> m_sounds;
    std::uint32_t m_count = 0;
};

} // namespace mm2::audio::game
