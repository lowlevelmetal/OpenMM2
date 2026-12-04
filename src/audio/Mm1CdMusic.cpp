/*
    OpenMM2 - Midtown Madness 1's CD music. Which track plays when
    (mmGame::GetCDTrack and the code that calls it, mmPopup's CD handling)
    and how the CD plays a track (CDMan::PlayTrack and its repeat mode) are
    derived from Open1560 (code/midtown/game.asm, mmaudio/cd.cpp,
    mmgame/popup.cpp), Copyright (C) 2020 Brick, GPL-3.0-or-later.
*/
#include "audio/Mm1CdMusic.h"

#include "audio/AngelRandom.h"
#include "core/File.h"
#include "core/Log.h"
#include "core/StringUtil.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace mm2::audio {
namespace {

constexpr std::uint64_t kSector = 2352;      // a raw CD sector: 588 stereo 16-bit frames
constexpr std::uint64_t kSilentGap = 75;     // sectors (1 s) of silence between tracks
constexpr std::uint64_t kMinTrack = 75 * 20; // shorter pieces are not music
constexpr int kSilentLevel = 24;             // a sector whose samples stay under this is silent
constexpr int kFirstScannedTrack = 2;        // after the data track, 1 (inferred)
constexpr std::uint64_t kMaxCueBytes = 1u << 20;
constexpr double kCdRate = 44100.0;
// OpenMM2: a start or a resume ramps up over 20 ms, so a track picked up mid-way does not click.
constexpr float kRampSeconds = 0.02f;

void setError(std::string* error, std::string msg) {
    if (error)
        *error = std::move(msg);
}

// "mm:ss:ff" (75 frames a second) in sectors, -1 when malformed.
std::int64_t parseMsf(std::string_view s) {
    const auto parts = str::split(s, ':');
    if (parts.size() != 3)
        return -1;
    const auto m = str::parseInt(parts[0]), sec = str::parseInt(parts[1]), f = str::parseInt(parts[2]);
    if (!m || !sec || !f || *m < 0 || *m > 9999 || *sec < 0 || *sec >= 60 || *f < 0 || *f >= 75)
        return -1;
    return (*m * 60 + *sec) * 75 + *f;
}

std::string_view firstWord(std::string_view s) {
    return s.substr(0, s.find_first_of(" \t"));
}
std::string_view afterFirstWord(std::string_view s) {
    const auto at = s.find_first_of(" \t");
    return at == std::string_view::npos ? std::string_view{} : str::trim(s.substr(at + 1));
}

} // namespace

std::optional<CueSheet> parseCueSheet(std::span<const std::byte> bytes, std::string* error) {
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.starts_with("\xEF\xBB\xBF"))
        text.remove_prefix(3); // a UTF-8 byte order mark
    CueSheet sheet;
    for (std::string_view rest = text; !rest.empty();) {
        const auto nl = rest.find('\n');
        const std::string_view line = str::trim(rest.substr(0, nl));
        rest = nl == std::string_view::npos ? std::string_view{} : rest.substr(nl + 1);
        const std::string_view command = firstWord(line);
        const std::string_view args = afterFirstWord(line);
        if (str::iequals(command, "FILE")) {
            // FILE "name" TYPE: the type is the last word, the name (quoted when it holds spaces) the rest.
            std::string_view name = args, type;
            if (const auto last = args.find_last_of(" \t"); last != std::string_view::npos) {
                name = str::trim(args.substr(0, last));
                type = str::trim(args.substr(last + 1));
            }
            if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
                name = name.substr(1, name.size() - 2);
            if (name.empty()) {
                setError(error, "FILE without a name");
                return std::nullopt;
            }
            sheet.files.push_back({std::string(name), str::upper(type)});
        } else if (str::iequals(command, "TRACK")) {
            if (sheet.files.empty()) {
                setError(error, "TRACK before any FILE");
                return std::nullopt;
            }
            const auto number = str::parseInt(firstWord(args));
            if (!number || *number < 1 || *number > 99)
                continue; // not a track number: ignored
            CueSheet::Track t;
            t.number = static_cast<int>(*number);
            t.file = sheet.files.size() - 1;
            t.mode = str::upper(afterFirstWord(args));
            sheet.tracks.push_back(std::move(t));
        } else if (str::iequals(command, "INDEX") && !sheet.tracks.empty()) {
            const auto index = str::parseInt(firstWord(args));
            const std::int64_t at = parseMsf(afterFirstWord(args));
            if (index && *index == 1 && at >= 0)
                sheet.tracks.back().index1 = at;
        }
    }
    if (sheet.files.empty() || sheet.tracks.empty()) {
        setError(error, "no FILE and TRACK lines");
        return std::nullopt;
    }
    return sheet;
}

int mm1CdTrack(const Mm1CdTrackRequest& request, bool& resultsPlayed, std::int32_t seed) {
    // mmGame::GetCDTrack(event): the game's state is the event asked for.
    if (request.raceOver) {
        if (resultsPlayed)
            return -1;
        resultsPlayed = true;
        return 11;
    }
    // Each choice seeds mmGame's Random with time(0) and draws Number() x scale into a float (sym_6A6FC8),
    // which the thresholds (flt_61A3F4 0.005, flt_61A3F8 0.01, flt_61A3FC 0.015, flt_61A3F0 0.02) are
    // compared with. Number() is never negative, so the original's "below 0" branches never run.
    const auto draw = [seed](float scale) {
        AngelRandom random(seed);
        return static_cast<float>(random.number() * static_cast<double>(scale));
    };
    // The circuit's choice, which a blitz also jumps to.
    const auto circuit = [&] {
        const float r = draw(0.02f);
        return r <= 0.005f ? 4 : r <= 0.01f ? 5 : r <= 0.015f ? 7 : 14;
    };
    // MMSTATE.TimeOfDay (+0x68) or Weather (+0x64) equal to 3: night, snow.
    if (request.night || request.snow) {
        const float r = draw(0.02f);
        return r <= 0.005f ? 6 : r <= 0.01f ? 12 : r <= 0.015f ? 13 : 16;
    }
    resultsPlayed = false;
    switch (request.mode) { // MMSTATE.GameMode (+0x2c)
    case Mm1GameMode::Cruise: {
        const float r = draw(0.015f);
        return r <= 0.005f ? 8 : r <= 0.01f ? 9 : 15;
    }
    case Mm1GameMode::Checkpoint: {
        const float r = draw(0.025f);
        return r <= 0.005f ? 4 : r <= 0.01f ? 5 : r <= 0.015f ? 7 : r <= 0.02f ? 14 : 15;
    }
    case Mm1GameMode::CopsAndRobbers:
        return 10;
    case Mm1GameMode::Circuit:
        return circuit();
    case Mm1GameMode::Blitz: {
        const float r = draw(0.025f);
        if (r <= 0.005f)
            return 4;
        if (r <= 0.01f)
            return 5;
        if (r <= 0.015f)
            return 7;
        return r <= 0.02f ? circuit() : 14;
    }
    case Mm1GameMode::Other:
        break;
    }
    return 3;
}

std::shared_ptr<Mm1CdMusic> Mm1CdMusic::open(const std::filesystem::path& source, int sampleRate) {
    try {
        std::shared_ptr<Mm1CdMusic> m(new Mm1CdMusic());
        m->m_source = source;
        m->m_rate = sampleRate;
        const bool cue = str::iequals(str::fromPath(source.extension()), ".cue");
        if (cue ? m->openCue() : m->openRaw())
            return m;
    } catch (const std::exception& e) {
        log::warn("mm1 music: {}: {}", str::fromPath(source.filename()), e.what());
    }
    return nullptr;
}

bool Mm1CdMusic::openCue() {
    const std::shared_ptr<const RandomAccessFile> sheetFile = OsFile::open(m_source);
    if (!sheetFile || sheetFile->size() > kMaxCueBytes)
        return false;
    std::string error;
    const auto sheet = parseCueSheet(sheetFile->readAll(), &error);
    if (!sheet) {
        log::info("mm1 music: {}: {}", str::fromPath(m_source.filename()), error);
        return false;
    }
    // A file holding a track that is not in raw 2352-byte sectors has no sector positions to go by.
    std::vector<bool> raw(sheet->files.size(), true), tried(sheet->files.size(), false);
    for (const auto& t : sheet->tracks)
        if (t.mode != "AUDIO" && !t.mode.ends_with("/2352"))
            raw[t.file] = false;
    m_files.assign(sheet->files.size(), nullptr);
    for (std::size_t i = 0; i < sheet->tracks.size(); ++i) {
        const CueSheet::Track& t = sheet->tracks[i];
        const CueSheet::File& f = sheet->files[t.file];
        if (t.mode != "AUDIO" || t.index1 < 0 || !raw[t.file] || (f.type != "BINARY" && f.type != "MOTOROLA"))
            continue;
        if (!tried[t.file]) {
            tried[t.file] = true;
            std::filesystem::path path = str::toPath(f.name);
            if (path.is_relative())
                path = m_source.parent_path() / path;
            m_files[t.file] = OsFile::open(path);
            if (!m_files[t.file])
                log::info("mm1 music: cannot open {}", str::fromPath(path));
        }
        if (!m_files[t.file])
            continue;
        // CDMan::PlayTrack plays to the next track's start: its INDEX 01 when it is in the same file, else
        // the file's end.
        std::uint64_t end = m_files[t.file]->size() / kSector;
        for (std::size_t j = i + 1; j < sheet->tracks.size(); ++j)
            if (sheet->tracks[j].file == t.file && sheet->tracks[j].index1 >= 0) {
                end = std::min(end, static_cast<std::uint64_t>(sheet->tracks[j].index1));
                break;
            }
        const auto first = static_cast<std::uint64_t>(t.index1);
        if (first < end)
            m_tracks.push_back({t.number, t.file, first, end - first, f.type == "MOTOROLA"});
    }
    if (m_tracks.empty())
        return false;
    log::info("mm1 music: {} CD audio tracks in {}", m_tracks.size(), str::fromPath(m_source.filename()));
    m_scanned.store(true);
    return true;
}

bool Mm1CdMusic::openRaw() {
    std::shared_ptr<const RandomAccessFile> file = OsFile::open(m_source);
    if (!file)
        return false;
    const std::uint64_t size = file->size();
    if (size < kSector * 100 || size % kSector != 0)
        return false;
    // The data track's end: the ISO volume's size (the primary descriptor, sector 16).
    std::array<std::byte, kSector> sector{};
    if (!file->readExact(16 * kSector, sector))
        return false;
    const std::size_t off = sector[15] == std::byte{2} ? 24 : 16; // mode 1 or mode 2 form 1
    if (std::memcmp(sector.data() + off + 1, "CD001", 5) != 0)
        return false;
    std::uint32_t volume = 0; // little-endian half of the both-endian field
    for (int i = 3; i >= 0; --i)
        volume =
            (volume << 8) | std::to_integer<std::uint32_t>(sector[off + 80 + static_cast<std::size_t>(i)]);
    const std::uint64_t total = size / kSector;
    if (volume == 0 || volume >= total || total - volume < 75 * 60)
        return false; // no minute of audio after the data
    m_files.push_back(std::move(file));
    m_scanner = std::jthread([this, start = std::uint64_t{volume},
                              count = total - volume](std::stop_token stop) { scan(stop, start, count); });
    return true;
}

Mm1CdMusic::~Mm1CdMusic() {
    m_generation.fetch_add(1);
    // The jthreads are asked to stop and join here, before the members they use go.
}

int Mm1CdMusic::trackCount() const {
    std::lock_guard lock(m_tracksMutex);
    return static_cast<int>(m_tracks.size());
}

bool Mm1CdMusic::hasTrack(int number) const {
    std::lock_guard lock(m_tracksMutex);
    return std::ranges::any_of(m_tracks, [number](const Track& t) { return t.number == number; });
}

void Mm1CdMusic::scan(std::stop_token stop, std::uint64_t audioStart, std::uint64_t audioSectors) {
    std::vector<Track> tracks;
    try {
        const RandomAccessFile& f = *m_files[0];
        constexpr std::uint64_t kBlock = 256; // sectors per read
        std::vector<std::int16_t> buf(kBlock * kSector / 2);
        const auto bytes = std::as_writable_bytes(std::span(buf));
        std::uint64_t trackStart = 0, lastSound = 0, silentRun = 0;
        bool inTrack = false;
        const auto add = [&] {
            if (lastSound + 1 - trackStart >= kMinTrack)
                tracks.push_back({kFirstScannedTrack + static_cast<int>(tracks.size()), 0,
                                  audioStart + trackStart, lastSound + 1 - trackStart, false});
        };
        for (std::uint64_t base = 0; base < audioSectors; base += kBlock) {
            if (stop.stop_requested())
                return;
            const std::uint64_t want = std::min(kBlock, audioSectors - base);
            const std::uint64_t got =
                f.readAt((audioStart + base) * kSector, bytes.first(want * kSector)) / kSector;
            for (std::uint64_t s = 0; s < got; ++s) {
                const std::int16_t* p = buf.data() + s * (kSector / 2);
                // Every other frame, both channels (left, then right): a passage on one channel only is
                // not silence.
                int peak = 0;
                for (std::size_t i = 0; i + 1 < kSector / 2; i += 4)
                    peak = std::max(
                        {peak, std::abs(static_cast<int>(p[i])), std::abs(static_cast<int>(p[i + 1]))});
                const std::uint64_t at = base + s;
                if (peak >= kSilentLevel) {
                    if (!inTrack) {
                        inTrack = true;
                        trackStart = at;
                    }
                    lastSound = at;
                    silentRun = 0;
                } else if (inTrack && ++silentRun >= kSilentGap) {
                    add();
                    inTrack = false;
                }
            }
            if (got < want)
                break; // the end of the file, or a read error
        }
        if (inTrack)
            add();
    } catch (const std::exception& e) {
        log::warn("mm1 music: scanning {}: {}", str::fromPath(m_source.filename()), e.what());
        tracks.clear();
    }
    {
        std::lock_guard lock(m_tracksMutex);
        m_tracks = std::move(tracks);
    }
    log::info("mm1 music: {} CD audio tracks found in {}", trackCount(), str::fromPath(m_source.filename()));
    m_scanned.store(true);
}

bool Mm1CdMusic::play(int number, std::uint64_t frame) {
    if (!m_scanned.load())
        return false;
    Track t;
    {
        std::lock_guard lock(m_tracksMutex);
        const auto it =
            std::ranges::find_if(m_tracks, [number](const Track& x) { return x.number == number; });
        if (it == m_tracks.end())
            return false;
        t = *it;
    }
    const int generation = m_generation.fetch_add(1) + 1;
    {
        // CDMan::PlayTrack stops what plays before it starts the track.
        std::lock_guard lock(m_mutex);
        m_pcm.reset();
        m_current = number;
        m_startFrame = frame;
    }
    if (m_loader.joinable()) {
        m_loader.request_stop();
        m_loader.join();
    }
    log::info("mm1 music: track {} ({:.0f} s)", number, static_cast<double>(t.count) / 75.0);
    m_loader = std::jthread(
        [this, generation, t, frame](std::stop_token stop) { load(stop, generation, t, frame); });
    return true;
}

void Mm1CdMusic::stop() {
    m_generation.fetch_add(1); // a track still loading is dropped (load checks it under the lock)
    std::lock_guard lock(m_mutex);
    if (m_current != 0)
        m_stopped = {m_current, m_pcm ? static_cast<std::uint64_t>(m_pos) : m_startFrame};
    m_current = 0;
    m_pcm.reset();
}

bool Mm1CdMusic::playing() const {
    std::lock_guard lock(m_mutex);
    return m_current != 0;
}

Mm1CdMusic::Position Mm1CdMusic::position() const {
    std::lock_guard lock(m_mutex);
    if (m_current == 0)
        return m_stopped;
    return {m_current, m_pcm ? static_cast<std::uint64_t>(m_pos) : m_startFrame};
}

void Mm1CdMusic::load(std::stop_token stop, int generation, Track track, std::uint64_t frame) {
    try {
        const RandomAccessFile& f = *m_files[track.file];
        auto pcm = std::make_shared<std::vector<std::int16_t>>(track.count * kSector / 2);
        const auto bytes = std::as_writable_bytes(std::span(*pcm));
        constexpr std::uint64_t kBlock = 512;
        for (std::uint64_t done = 0; done < track.count; done += kBlock) {
            if (stop.stop_requested() || m_generation.load() != generation)
                return; // another track was asked for, or the music stopped
            const auto part = bytes.subspan(done * kSector, std::min(kBlock, track.count - done) * kSector);
            if (f.readAt((track.first + done) * kSector, part) != part.size()) {
                log::warn("mm1 music: cannot read track {}", track.number);
                return;
            }
        }
        if (track.bigEndian)
            for (std::int16_t& s : *pcm)
                s = std::byteswap(s);
        std::lock_guard lock(m_mutex);
        if (m_generation.load() != generation)
            return; // stop() or play() came while it loaded
        const auto frames = static_cast<std::uint64_t>(pcm->size() / 2);
        m_pcm = std::move(pcm);
        m_pos = frame + 1 < frames ? static_cast<double>(frame) : 0.0;
        m_fade = 0.0f;
    } catch (const std::exception& e) {
        log::warn("mm1 music: loading track {}: {}", track.number, e.what());
    }
}

void Mm1CdMusic::render(float* stereo, int frames) {
    std::unique_lock lock(m_mutex, std::try_to_lock);
    if (!lock || !m_pcm || m_pcm->size() < 4) {
        std::fill(stereo, stereo + static_cast<std::size_t>(frames) * 2, 0.0f);
        return;
    }
    const std::vector<std::int16_t>& pcm = *m_pcm;
    const double step = kCdRate / static_cast<double>(m_rate);
    const double frameCount = static_cast<double>(pcm.size() / 2);
    const float ramp = 1.0f / (kRampSeconds * static_cast<float>(m_rate));
    for (int i = 0; i < frames; ++i) {
        if (m_pos + 1.0 >= frameCount)
            m_pos = 0.0; // CDMan's play mode 0: the track starts again when it ends
        const auto idx = static_cast<std::size_t>(m_pos);
        const float frac = static_cast<float>(m_pos - static_cast<double>(idx));
        const float gain = std::min(1.0f, m_fade);
        for (std::size_t c = 0; c < 2; ++c) {
            const float a = static_cast<float>(pcm[idx * 2 + c]);
            const float b = static_cast<float>(pcm[(idx + 1) * 2 + c]);
            stereo[static_cast<std::size_t>(i) * 2 + c] = (a + (b - a) * frac) * (1.0f / 32768.0f) * gain;
        }
        m_pos += step;
        m_fade = std::min(1.0f, m_fade + ramp);
    }
}

} // namespace mm2::audio
