/*
    OpenMM2 - Midtown Madness 1's CD music. Which track plays when
    (mmGame::GetCDTrack and the code that calls it, mmPopup's CD handling)
    and how the CD plays a track (CDMan::PlayTrack and its repeat mode) are
    derived from Open1560 (code/midtown/game.asm, mmaudio/cd.cpp,
    mmgame/popup.cpp), Copyright (C) 2020 Brick, GPL-3.0-or-later.
*/
#pragma once

// OpenMM2 Enhanced: MM1 played its music from the disc's CD audio tracks (AudManager::PlayCDTrack on CDMan,
// the Windows MCI CD player). This reads them straight from the player's MM1 disc image (nothing is copied
// out of it) and streams them to the mixer. A cue sheet gives the tracks and their numbers; a bare raw image
// (2352-byte sectors) keeps its audio after the data track with no table of contents, so a background scan
// finds the tracks by their silence (a second of it separates them) and numbers them from 2, the data track
// being 1 (inferred: a song with a second of near-silence inside it would count as two tracks).

#include "audio/Mixer.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace mm2 {
class RandomAccessFile;
}

namespace mm2::audio {

// A cue sheet's FILE, TRACK and INDEX lines (the rest is ignored). Positions are in sectors (75 a second).
struct CueSheet {
    struct File {
        std::string name; // as written: relative to the sheet's folder unless absolute
        std::string type; // BINARY, MOTOROLA (big-endian samples), WAVE, ...
    };
    struct Track {
        int number = 0;
        std::size_t file = 0;     // index into files
        std::string mode;         // AUDIO, MODE1/2352, MODE2/2352, MODE1/2048, ...
        std::int64_t index1 = -1; // INDEX 01 in its file, -1 when missing
    };
    std::vector<File> files;
    std::vector<Track> tracks;
};
// Null (with `error`) for a sheet without a FILE or a TRACK; never throws.
std::optional<CueSheet> parseCueSheet(std::span<const std::byte> bytes, std::string* error = nullptr);

// MMSTATE.GameMode's numbering (MM1's mmGameMode).
enum class Mm1GameMode { Cruise = 0, Checkpoint = 1, CopsAndRobbers = 2, Circuit = 3, Blitz = 4, Other = 5 };
struct Mm1CdTrackRequest {
    Mm1GameMode mode = Mm1GameMode::Cruise;
    bool night = false; // MMSTATE.TimeOfDay is night
    bool snow = false;  // MMSTATE.Weather is snow
    // The game's state is the one GetCDTrack is asked about: the single-player modes ask GetCDTrack(4) when
    // the race starts (state 0) and again once its results show (state 4: the race is over).
    bool raceOver = false;
};
// mmGame::GetCDTrack: the CD track for the race. Once the race is over, track 11 (the results), then -1
// (nothing new) until a day race that is not in snow is chosen again (`resultsPlayed` is GetCDTrack's static
// flag). At night or in snow 6, 12, 13 or 16; otherwise by the mode: cruise 8, 9 or 15; checkpoint race 4, 5,
// 7, 14 or 15; cops and robbers 10; circuit 4, 5, 7 or 14; blitz 4, 5, 7 or 14 (its fourth fifth draws the
// circuit's choice again); another mode 3. Each draw is a fresh Random seeded with `seed` (MM1 seeds it with
// time(0)).
int mm1CdTrack(const Mm1CdTrackRequest& request, bool& resultsPlayed, std::int32_t seed);
// mmPopup::ProcessEscape / ProcessChat / ProcessKeymap: the popup plays this track.
inline constexpr int kMm1PopupCdTrack = 3;

class Mm1CdMusic final : public StreamSource {
public:
    // Null when `source` is neither a cue sheet with audio tracks nor a raw disc image with audio after its
    // data track.
    static std::shared_ptr<Mm1CdMusic> open(const std::filesystem::path& source, int sampleRate);
    ~Mm1CdMusic() override;
    Mm1CdMusic(const Mm1CdMusic&) = delete;
    Mm1CdMusic& operator=(const Mm1CdMusic&) = delete;

    // The tracks are known (at once from a cue sheet, after the scan of a raw image). The scan stops when
    // this object goes.
    bool scanned() const { return m_scanned.load(); }
    int trackCount() const;
    bool hasTrack(int number) const;

    // CDMan::PlayTrack(track, restart): plays CD track `number` (as numbered on the disc, the data track
    // being 1) from `frame` (44.1 kHz frames into it), over and over (CDMan's play mode 0, which MM1 never
    // changes). The track loads in the background. False, leaving the music as it was, when there is no such
    // audio track (or the scan is not done).
    bool play(int number, std::uint64_t frame = 0);
    // CDMan::Stop: the music stops; position() keeps where it was.
    void stop();
    bool playing() const;
    struct Position {
        int track = 0; // 0: none yet
        std::uint64_t frame = 0;
    };
    // CDMan::GetPosition: the track playing and how far into it, or where the last one stopped.
    Position position() const;

    void render(float* stereo, int frames) override;

private:
    struct Track {
        int number = 0;
        std::size_t file = 0;
        std::uint64_t first = 0, count = 0; // sectors of the file
        bool bigEndian = false;
    };
    Mm1CdMusic() = default;
    bool openCue();
    bool openRaw();
    void scan(std::stop_token stop, std::uint64_t audioStart, std::uint64_t audioSectors);
    void load(std::stop_token stop, int generation, Track track, std::uint64_t frame);

    std::filesystem::path m_source;
    std::vector<std::shared_ptr<const RandomAccessFile>> m_files;
    int m_rate = 48000;
    std::vector<Track> m_tracks;
    mutable std::mutex m_tracksMutex;
    std::atomic<bool> m_scanned{false};

    // The PCM, the position and the track, for render() (the mixer's thread) and the game.
    mutable std::mutex m_mutex;
    std::shared_ptr<std::vector<std::int16_t>> m_pcm;
    double m_pos = 0.0;
    float m_fade = 0.0f;
    int m_current = 0;              // the track playing or loading, 0 when stopped
    std::uint64_t m_startFrame = 0; // where it starts once loaded
    Position m_stopped;             // where the last track stopped
    std::atomic<int> m_generation{0};

    // Last, so they stop and join before the members they use go.
    std::jthread m_scanner;
    std::jthread m_loader;
};

} // namespace mm2::audio
