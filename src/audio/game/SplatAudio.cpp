// OpenMM2 only (the PED GIBS option): MM2 has nothing like it. See
// SplatAudio.h.
#include "audio/game/SplatAudio.h"

#include "core/Libm.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace mm2::audio::game {
namespace {

constexpr int kRate = 22050;
constexpr float kSeconds = 0.9f;
constexpr float kPeak = 0.85f;

// White noise, -1..1 (xorshift32).
struct Noise {
    std::uint32_t state;
    float next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }
    float range(float lo, float hi) { return lo + (hi - lo) * (next() * 0.5f + 0.5f); }
};

// A state variable filter (Chamberlin's).
struct Filter {
    float low = 0.0f, band = 0.0f;
    void run(float in, float cutoff, float damping) {
        const float f = 2.0f * libm::sin(kPi * std::min(cutoff, 0.16f * kRate) / kRate);
        low += f * band;
        band += f * (in - low - damping * band);
    }
};

float decay(float t, float time) {
    return t < 0.0f ? 0.0f : libm::exp(-t / time);
}

} // namespace

SoundBuffer makeSplat(std::uint32_t seed) {
    // (xorshift's state must not be 0.)
    Noise noise{seed * 2654435761u + 0x9E3779B9u};
    if (noise.state == 0)
        noise.state = 1;
    for (int i = 0; i < 8; ++i)
        noise.next();
    // Squelches after the burst and drops coming down: when and how high.
    struct Blip {
        float at, length, pitch, level;
    };
    constexpr std::size_t kBlips = 14;
    std::array<Blip, kBlips> blips{};
    for (std::size_t i = 0; i < kBlips; ++i) {
        const bool squelch = i < 5;
        Blip& b = blips[i];
        b.at = squelch ? noise.range(0.03f, 0.22f) : noise.range(0.18f, 0.7f);
        b.length = squelch ? noise.range(0.02f, 0.05f) : noise.range(0.006f, 0.016f);
        b.pitch = squelch ? noise.range(500.0f, 1100.0f) : noise.range(900.0f, 2200.0f);
        b.level = squelch ? noise.range(0.5f, 0.9f) : noise.range(0.1f, 0.35f);
    }
    const float low = noise.range(60.0f, 80.0f);
    const auto frames = static_cast<std::size_t>(kSeconds * kRate);
    std::vector<float> out(frames);
    Filter body;
    std::array<Filter, kBlips> tone{};
    float phase = 0.0f;
    for (std::size_t i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / kRate;
        // The thump: a tone falling fast.
        phase += kTwoPi * (low + 120.0f * decay(t, 0.03f)) / kRate;
        if (phase > kTwoPi)
            phase -= kTwoPi;
        float v = 0.9f * libm::sin(phase) * decay(t, 0.08f);
        // The burst: noise closing up.
        body.run(noise.next(), 350.0f + 2600.0f * decay(t, 0.06f), 0.9f);
        v += 1.1f * body.low * decay(t, 0.09f);
        for (std::size_t k = 0; k < kBlips; ++k) {
            const Blip& b = blips[k];
            if (t < b.at || t > b.at + b.length * 6.0f)
                continue;
            const float since = t - b.at;
            tone[k].run(noise.next(), b.pitch * (0.6f + 0.4f * decay(since, b.length)), 0.35f);
            v += b.level * tone[k].band * decay(since, b.length);
        }
        // In without a click, and out before the end.
        v *= std::min(t * 1000.0f, 1.0f) * std::min((kSeconds - t) * 10.0f, 1.0f);
        out[i] = v;
    }
    float peak = 0.0f;
    for (float v : out)
        peak = std::max(peak, std::abs(v));
    const float gain = peak > 0.0f ? kPeak * 32767.0f / peak : 0.0f;
    SoundBuffer sound;
    sound.sampleRate = kRate;
    sound.channels = 1;
    sound.samples.reserve(frames);
    for (float v : out)
        sound.samples.push_back(static_cast<std::int16_t>(std::clamp(v * gain, -32767.0f, 32767.0f)));
    return sound;
}

SplatAudio::SplatAudio(Mixer& mixer) : m_mixer(mixer) {
    for (int i = 0; i < kVariants; ++i)
        m_sounds.push_back(std::make_shared<const SoundBuffer>(makeSplat(static_cast<std::uint32_t>(i + 1))));
}

void SplatAudio::play(const Vec3& position, float strength) {
    const std::uint32_t n = m_count++;
    const float s = clampf(strength, 0.0f, 1.0f);
    VoiceParams p;
    p.bus = Bus::Effects;
    p.volume = 0.6f + 0.4f * s;
    // A little different each time, without drawing on anything's stream.
    p.pitch = (1.12f - 0.2f * s) * (0.94f + 0.04f * static_cast<float>(n % 4));
    Emitter3D at;
    at.position = position;
    at.minDistance = 8.0f;
    at.maxDistance = 200.0f;
    p.spatial = at;
    m_mixer.play(m_sounds[n % m_sounds.size()], p);
}

} // namespace mm2::audio::game
