/*
    OpenMM2 - spoken lines. MM1's commentary (mmVoiceCommentary: its groups
    and their line ranges from CatName, GetRandomPreRace) and police line
    (aiAudioManager::LoadCopVoice, CatName) are derived from Open1560
    (code/midtown/game.asm), Copyright (C) 2020 Brick, GPL-3.0-or-later.
*/
// Announcer and creature voices, ported from MM2 (mmSpeechContainer,
// mmRaceSpeech, mmCNRSpeech, mmCCSpeech, AudSpeech, AudSpeechData,
// mmPlayer::InitSpeechAudio, AudCreature, AudCreatureAvoid,
// AudCreatureImpact), and MM1's commentary (above). See docs/audio.md.
#include "audio/game/Voices.h"

#include "audio/AngelRandom.h"
#include "audio/TextFields.h"
#include "core/StringUtil.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace mm2::audio::game {
namespace {

const char* modeTable(AnnouncerMode m) {
    switch (m) {
    case AnnouncerMode::Blitz: return "blitz";
    case AnnouncerMode::Checkpoint: return "checkpoint";
    case AnnouncerMode::Circuit: return "circuit";
    default: return "cruise";
    }
}

// mmRaceSpeech::PlayPreRace, mmCCSpeech::PlayPreRace.
constexpr float kPreRaceDelay = 1.5f;
// PlayUnlockRace / PlayUnlockVehicle.
constexpr float kUnlockDelay = 0.1f;
// mmCNRSpeech::Play(char*), mmCCSpeech::PlayUnlock.
constexpr float kShortDelay = 0.01f;
// AudSpeechData::GetRandomName's range end, 0.99 as a float.
constexpr float kAlmostOne = 0.99f;

// AudCreatureAvoid::Update: a queued line is dropped after 5 s, and only
// plays within 50 m (2500 m^2).
constexpr float kAvoidQueueTimeout = 5.0f;
constexpr float kAvoidMaxDistance2 = 2500.0f;
// AudCreatureImpact::QueuePlay: one impact line a minute across all creatures.
constexpr float kImpactCooldown = 60.0f;

// The shared creature state (zero-initialised globals in MM2, never reset):
// the impact clock and the last avoidance and impact lines chosen, which the
// next pick avoids.
float g_impactClock = 0.0f;
int g_lastAvoidLine = 0;
int g_lastImpactLine = 0;

// The file name of a line: the part after a "AL1\" folder in the Cops &
// Robbers names. MM2 keeps the rest as is, so the trailing space of
// cnrlondon.csv's "AL1\AL1ROBROB " stays in the name and that file is never
// found (inferred from AudStream::PlayOnce's path, which nothing trims).
std::string fileName(std::string_view line) {
    if (const auto slash = line.find_last_of("\\/"); slash != std::string_view::npos)
        line.remove_prefix(slash + 1);
    return str::lower(line);
}

} // namespace

// --- Announcer ----------------------------------------------------------------------

int Announcer::pickLine(float end, float add, int last, double drawn) {
    (void)add;
    int n = static_cast<int>(drawn);
    if (last == n && 1.0f < end) {
        ++n;
        if (static_cast<int>(end) < n)
            n = 1;
    }
    return n;
}

std::string Announcer::lineName(std::string_view prefix, int n) {
    // sprintf("%d"), then a leading 0 below 10.
    return n < 10 && n >= 0 ? std::format("{}0{}", prefix, n) : std::format("{}{}", prefix, n);
}

int Announcer::randomGroup(float first, float last) {
    return static_cast<int>(randomizeNumber(first, last + kAlmostOne));
}

bool Announcer::load(const vfs::Vfs& vfs, SoundBank& bank, Mixer& mixer, std::string_view city) {
    m_mm1 = false;
    m_vfs = &vfs;
    m_bank = &bank;
    m_mixer = &mixer;
    m_city = str::lower(city);
    m_tables.clear();
    reset(Kind::None);
    auto text = readText(vfs, std::format("aud/spchdata/{}.csv", m_city));
    if (!text)
        return false;
    auto list = parseAnnouncerList(*text);
    if (!list)
        return false;
    m_prefix = list->prefix;
    m_count = list->count;
    return loadCityInfo();
}

bool Announcer::loadMm1(const vfs::Vfs& vfs, SoundBank& bank, Mixer& mixer) {
    m_vfs = &vfs;
    m_bank = &bank;
    m_mixer = &mixer;
    m_tables.clear();
    m_city = "chicago";
    if (bank.resolve("mm1:aprerace01").empty())
        return false; // no MM1 commentary in this install
    m_mm1 = true;
    reset(Kind::None);
    return true;
}


void Announcer::beginMm1Race(AnnouncerMode mode, int raceIndex, std::string_view car, int timeOfDay, int weather) {
    if (!m_mm1 || !m_bank)
        return;
    reset(Kind::Race);
    // mmVoiceCommentary::GetRandomPreRace's groups (decoded from MM1's code): the time of day's lines, the
    // weather's, and the mode's (a checkpoint race's season lines by its number, a blitz's or circuit's by
    // its number, the general ones, MMSTATE +0x2C: 1 checkpoint race, 3 circuit, 4 blitz). Every group is the
    // lines mmVoiceCommentary::CatName(prefix, count, add) draws from: add + 1 to add + count.
    const auto lines = [this](std::string_view prefix, int count, int add = 0) {
        return addMm1Range(prefix, add + 1, add + count);
    };
    const int digit = std::clamp(raceIndex, 0, 9);
    m_mm1Mode = mode;
    m_mm1Tod = timeOfDay;
    // GetRandomTimeOfDay.
    static constexpr std::pair<const char*, int> kTods[] = {
        {"atimemorn", 4}, {"atimenoon", 3}, {"atimesun", 2}, {"atimenight", 3}};
    if (timeOfDay >= 0 && timeOfDay < 4)
        m_mm1TodGroup = lines(kTods[timeOfDay].first, kTods[timeOfDay].second);
    // GetRandomWeather: clear, cloudy (half "cloudy" 1-3, half "cloud" 4-5), rain, snow (no fog lines).
    switch (weather) {
    case 0:
        m_mm1Weather[0] = lines("aweaclear", 5);
        break;
    case 1:
        m_mm1Weather[0] = lines("aweacloudy", 3);
        m_mm1Weather[1] = lines("aweacloud", 2, 3);
        break;
    case 3:
        m_mm1Weather[0] = lines("awearain", 5);
        break;
    case 4:
        m_mm1Weather[0] = lines("aweasnow", 5);
        break;
    default: break;
    }
    // A checkpoint race's season lines, by its number.
    static constexpr std::pair<const char*, int> kSeasons[] = {
        {"aspring1", 6}, {"aspring2", 5}, {"aspring3", 3}, {"asummer1", 7}, {"asummer2", 4}, {"asummer3", 4},
        {"afall1", 4},   {"afall2", 3},   {"afall3", 3},   {"awinter1", 3}, {"awinter2", 4}, {"awinter3", 3}};
    // A blitz's or circuit's own lines, by its number.
    static constexpr int kBlitz[] = {2, 3, 3, 2, 4, 2, 3, 5, 3, 2};
    static constexpr int kCircuit[] = {3, 2, 3, 2, 3, 3, 2, 2, 3, 3};
    switch (mode) {
    case AnnouncerMode::Cruise: // PlayRoam
        m_mm1ModeGroup = lines("acruisemode", 5);
        break;
    case AnnouncerMode::Blitz:
        m_mm1ModeGroup = lines(std::format("ablitz{}", digit), kBlitz[digit]);
        break;
    case AnnouncerMode::Circuit:
        m_mm1ModeGroup = lines(std::format("acircuit{}", digit), kCircuit[digit]);
        break;
    case AnnouncerMode::Checkpoint: {
        const auto& [season, count] = kSeasons[std::clamp(raceIndex, 0, 11)];
        m_mm1Season = lines(season, count);
        m_mm1PreA = lines("aprerace", 12, 5);
        m_mm1PreB = lines("aprerace", 1, 3);
        break;
    }
    }
    // GetRandomResultsWin / Mid / Poor.
    m_resultsWin = lines("aresultwin", 18);
    m_resultsMid = lines("aresultmid", 11);
    m_resultsPoor = lines("aresultpoor", 19);
    // The car's own results lines, chosen by the car's name (GetRandomResultsWinVeh, MidVeh, PoorVeh): win,
    // mid and lose prefixes and counts (and the mid lines' add). The bullet and the Cadillac take general mid
    // lines 1-9, and the semi takes the general win and poor lines.
    struct CarLines {
        const char* car;
        const char* win;
        int winCount;
        const char* mid;
        int midCount, midAdd;
        const char* lose;
        int loseCount;
    };
    static constexpr CarLines kCars[] = {
        {"vpford", "afordwin", 2, "afordmid", 2, 0, "afordlose", 2},
        {"vpbug", "avolkswin", 2, "avolksmid", 2, 0, "avolkslose", 3},
        {"vpmustang99", "amustwin", 2, "amustmid", 2, 0, "amustlose", 2},
        {"vpcop", "acopcruiserwin", 2, "acopcruisermid", 2, 0, "acopcruiserlose", 2},
        {"vpbullet", "afastwin", 1, "aresultmid", 9, 0, "afastlose", 1},
        {"vpcaddie", "aeldowin", 2, "aresultmid", 9, 0, "aeldolose", 1},
        {"vpsemi", "aresultwin", 18, "afreightmid", 1, 0, "aresultpoor", 19},
        {"vppanoz", "aroadsterwin", 1, "aroadstermid", 1, 0, "aroadsterlose", 1},
        {"vppanozgt", "agtrwin", 2, "aesparmid", 1, 1, "agtrlose", 1},
        {"vpbus", "abuswin", 2, "abusmid", 2, 0, "abuslose", 2},
    };
    for (const CarLines& c : kCars) {
        if (!str::iequals(car, c.car))
            continue;
        m_vehicleResultsWin = lines(c.win, c.winCount);
        m_vehicleResultsMid = lines(c.mid, c.midCount, c.midAdd);
        m_vehicleResultsPoor = lines(c.lose, c.loseCount);
    }
    // PlayEndRaceDamage: ADAMAGE lines 5-11 (lines 1-2 are PlayTimePenalty's).
    m_damagePenalty = lines("adamage", 7, 4);
    // GetRandomPreRaceVeh: the semi's lines (afreight 1-2) and the Panoz GT's (agtr1 1-3).
    if (str::iequals(car, "vpsemi"))
        m_vehiclePreRace = lines("afreight", 2);
    else if (str::iequals(car, "vppanozgt"))
        m_vehiclePreRace = lines("agtr1", 3);
    // PlayFinalCheckPoint: ARACECHECK lines 6-8; PlayFinalLap: ARACELAPS lines 2-3.
    m_finalCheckpoint = lines("aracecheck", 3, 5);
    m_finalLap = lines("aracelaps", 2, 1);
}

int Announcer::addMm1Range(std::string_view prefix, int first, int last) {
    // OpenMM2: a group none of whose lines is installed is left out, so it plays nothing.
    bool any = false;
    for (int n = first; n <= last && !any; ++n)
        any = !m_bank->resolve("mm1:" + str::lower(lineName(prefix, n))).empty();
    if (!any)
        return -1;
    // Lines are drawn from add + 1 to end.
    m_groupCount += 1.0f;
    m_groups.push_back({std::string(prefix), static_cast<float>(last), static_cast<float>(first - 1), 0});
    return static_cast<int>(m_groups.size()) - 1;
}

std::string Announcer::playMm1PreRace() {
    // GetRandomPreRace: r = Random x 0.3. Up to 0.05 the time of day's line (not in a circuit); to 0.1 the
    // weather's in the morning, else the time of day's (not in a circuit); then the mode's lines: a circuit's
    // or blitz's own; a checkpoint race's season lines (0.1-0.2), general lines 6-17 (to 0.27), else line 4.
    // 0.1-0.15: the car's own lines (the semi and the Panoz GT have some), else the mode's.
    // A cruise (PlayRoam) plays one of its own.
    if (m_kind != Kind::Race)
        return {};
    stop();
    if (m_mm1Mode == AnnouncerMode::Cruise)
        return play(m_mm1ModeGroup, kPreRaceDelay);
    const double r = randomizeNumber(0.3f);
    const bool circuit = m_mm1Mode == AnnouncerMode::Circuit;
    int group = -1;
    if (r <= 0.05 && !circuit) {
        group = m_mm1TodGroup;
    } else if (r > 0.05 && r <= 0.1 && (m_mm1Tod == 0 || !circuit)) {
        if (m_mm1Tod == 0) {
            group = m_mm1Weather[1] != -1 && randomizeNumber(0.1f) > 0.05 ? m_mm1Weather[1] : m_mm1Weather[0];
        } else {
            group = m_mm1TodGroup;
        }
    } else if (r > 0.1 && r <= 0.15 && m_vehiclePreRace != -1) {
        group = m_vehiclePreRace;
    } else if (m_mm1Mode == AnnouncerMode::Checkpoint) {
        group = (r > 0.1 && r <= 0.2) ? m_mm1Season : (r > 0.2 && r <= 0.27) ? m_mm1PreA : m_mm1PreB;
    } else {
        group = m_mm1ModeGroup;
    }
    if (group == -1)
        return {};
    return play(group, kPreRaceDelay);
}

std::string mm1CatName(std::string_view prefix, int count, int add, std::int32_t seed, std::string& last) {
    // Random::Seed(time(0)); (float)(count x 0.01) (flt_61FE68, flt_61B38C) x Number() x -100 (flt_61FE6C,
    // flt_61B390), truncated (__ftol), gives minus the line's offset.
    AngelRandom random(seed);
    const float scale = static_cast<float>(count) * 0.01f;
    const auto offset = static_cast<int>(random.number() * static_cast<double>(scale) * -100.0);
    int n = add - offset + 1;
    std::string name = Announcer::lineName(prefix, n);
    if (count > 1 && name == last) {
        n += 1 - add;
        if (n > count)
            n = 1;
        n += add;
        name = Announcer::lineName(prefix, n);
    }
    last = name;
    return name;
}

std::string mm1CopVoiceLine(std::int32_t seed, std::string& last) {
    // LoadCopVoice: Random::Seed(time(0)), Number() x 0.1 (flt_61B384) against 0.05 (flt_61B388), then
    // CatName(prefix, count, 0), which seeds the same Random with time(0) again.
    AngelRandom choice(seed);
    const bool scott = !(choice.number() * static_cast<double>(0.1f) <= static_cast<double>(0.05f));
    return scott ? mm1CatName("ACOPAPPSCOTT", 23, 0, seed, last) : mm1CatName("ACOPAPP", 20, 0, seed, last);
}

void Announcer::beginSession(int index) {
    m_forcedIndex = index > 0 ? index : -1;
    loadCityInfo();
}

std::string Announcer::announcerId() const { return std::format("{}{}", m_prefix, m_index); }

bool Announcer::loadCityInfo() {
    if (m_mm1)
        return true; // MM1's commentary has no per-race announcer
    // mmRaceSpeech::LoadCityInfo: only SF and London have announcers.
    if (str::iequals(m_city, "sf"))
        m_cityKind = 1;
    else if (str::iequals(m_city, "london"))
        m_cityKind = 2;
    else
        m_cityKind = 0;
    if (m_cityKind == 0 || m_count <= 0.0f)
        return false;
    if (m_forcedIndex > 0) {
        m_index = m_forcedIndex;
        return true;
    }
    // A minimum install would use announcer 1 (AudManager::MinInstall); the
    // game data OpenMM2 reads always has them all.
    m_index = static_cast<int>(randomizeNumber(1.0f, m_count + kAlmostOne));
    if (m_cityKind == 1 && m_index == 3)
        m_index = 4;
    return true;
}

void Announcer::reset(Kind kind) {
    stop();
    m_kind = kind;
    m_groups.clear();
    m_groupCount = 0.0f;
    m_preRaceFirst = m_preRaceLast = -1.0f;
    m_unlockRaceFirst = m_unlockRaceLast = -1.0f;
    m_unlockVehicleFirst = m_unlockVehicleLast = -1.0f;
    m_unlockCount = 0;
    m_finalCheckpoint = m_raceProgress = m_resultsPoor = m_resultsMid = m_resultsWin = -1;
    m_damagePenalty = m_vehiclePreRace = m_vehicleResultsWin = m_vehicleResultsMid = -1;
    m_vehicleResultsPoor = m_timeOfDay = m_weather = m_finalLap = m_unlockTexture = -1;
    m_events.clear();
    m_ccPreRace = m_ccUnlock = m_ccCheckPoint = m_ccResultsPoor = m_ccResultsWin = -1;
    m_ccUnlockCount = 0;
    m_ccCheckPointLines.clear();
    m_mm1Mode = AnnouncerMode::Cruise;
    m_mm1Tod = m_mm1TodGroup = m_mm1Weather[0] = m_mm1Weather[1] = -1;
    m_mm1ModeGroup = m_mm1Season = m_mm1PreA = m_mm1PreB = -1;
    m_mm1Last.clear();
    // AudSpeech's constructor allocates one queue slot.
    m_queue.assign(1, {});
}

const SpeechTable* Announcer::table(const std::string& path) {
    if (auto it = m_tables.find(path); it != m_tables.end())
        return it->second ? &*it->second : nullptr;
    std::optional<SpeechTable> t;
    if (m_vfs)
        if (auto text = readText(*m_vfs, path))
            t = parseSpeechTable(*text);
    auto& slot = m_tables[path] = std::move(t);
    return slot ? &*slot : nullptr;
}

int Announcer::addGroup(std::string prefix, float end, float add) {
    // AudSpeech::AllocateSpeechData.
    m_groups.push_back({std::move(prefix), end, add, 0});
    return static_cast<int>(m_groups.size()) - 1;
}

bool Announcer::loadRaceGroup(std::string_view name) {
    if (m_kind != Kind::Race || m_cityKind == 0)
        return false;
    const char* folder = m_cityKind == 1 ? "as" : "al";
    const SpeechTable* t = table(std::format("aud/spchdata/{}{}/{}.csv", folder, m_index, str::lower(name)));
    if (!t)
        return false;
    // mmRaceSpeech::LoadGroup / SetReadState.
    const std::string announcer = str::upper(m_prefix) + std::to_string(m_index);
    int state = -1;
    m_unlockCount = 0;
    for (const auto& row : t->rows) {
        if (row.header()) {
            const float at = m_groupCount;
            const int index = static_cast<int>(at);
            if (row.headerIs("PRERACE")) {
                state = 0;
                m_preRaceFirst = at;
            } else if (row.headerIs("UNLOCKRACE") || row.headerIs("UNLOCKVEHICLE")) {
                const bool race = row.headerIs("UNLOCKRACE");
                state = race ? 1 : 2;
                (race ? m_unlockRaceFirst : m_unlockVehicleFirst) = at;
                if (++m_unlockCount >= 2)
                    allocateQueueSlot();
            } else if (row.headerIs("UNLOCKTEXTURE")) {
                state = 0x10;
                m_unlockTexture = index;
            } else if (row.headerIs("FINALCHECKPOINT")) {
                state = 3;
                m_finalCheckpoint = index;
            } else if (row.headerIs("FINALLAP")) {
                state = 0xe;
                m_finalLap = index;
            } else if (row.headerIs("RACEPROGRESS")) {
                state = 4;
                m_raceProgress = index;
            } else if (row.headerIs("RESULTSPOOR")) {
                state = 5;
                m_resultsPoor = index;
            } else if (row.headerIs("RESULTSMID")) {
                state = 6;
                m_resultsMid = index;
            } else if (row.headerIs("RESULTSWIN")) {
                state = 7;
                m_resultsWin = index;
            } else if (row.headerIs("VEHICLERESULTSPOOR")) {
                state = 0xb;
                m_vehicleResultsPoor = index;
            } else if (row.headerIs("VEHICLERESULTSMID")) {
                state = 10;
                m_vehicleResultsMid = index;
            } else if (row.headerIs("VEHICLERESULTSWIN")) {
                state = 9;
                m_vehicleResultsWin = index;
            } else if (row.headerIs("VEHICLEPRERACE")) {
                state = 8;
                m_vehiclePreRace = index;
            } else if (row.headerIs("TIMEOFDAY")) {
                state = 0xc;
                m_timeOfDay = index;
            } else if (row.headerIs("WEATHER")) {
                state = 0xd;
                m_weather = index;
            } else if (row.headerIs("DAMAGEPENALTY")) {
                state = 0xf;
                m_damagePenalty = index;
            }
            // Any other header keeps the state: its rows extend the last range.
            continue;
        }
        if (state == 0) {
            m_preRaceLast = m_groupCount;
        } else if (state == 1) {
            m_unlockRaceLast = m_groupCount;
        } else if (state == 2) {
            m_unlockVehicleLast = m_groupCount;
            if (++m_unlockCount > 1)
                allocateQueueSlot();
        }
        addGroup(announcer + row.name, row.end, row.add);
        m_groupCount += 1.0f;
    }
    return true;
}

void Announcer::beginRace(AnnouncerMode mode, std::string_view car, int timeOfDay, int weather) {
    // mmSpeechContainer::InitRace: a new mmRaceSpeech, a new announcer.
    reset(Kind::Race);
    if (!loadCityInfo()) {
        reset(Kind::None);
        return;
    }
    loadRaceGroup(modeTable(mode));
    // mmPlayer::InitSpeechAudio.
    static const char* weathers[] = {"weaclr", "weacldy", "weafog", "wearain"};
    if (weather >= 0 && weather < 4)
        loadRaceGroup(std::format("{}_prerace", weathers[weather]));
    const char* tod = timeOfDay == 0   ? "timemorn"
                      : timeOfDay == 1 ? "timenoon"
                      : timeOfDay == 2 ? (weather == 0 ? "timeeve" : nullptr)
                      : timeOfDay == 3 ? "timenight"
                                       : nullptr;
    if (tod)
        loadRaceGroup(std::format("{}_prerace", tod));
    loadRaceGroup(std::format("{}_prerace", car));
    loadRaceGroup(std::format("{}_results", car));
    loadRaceGroup("finallap");
    loadRaceGroup(mode == AnnouncerMode::Cruise ? "cruisedamage" : "racedamage");
}

bool Announcer::loadVehicleUnlock(std::string_view car) {
    return loadRaceGroup(std::format("{}_unlock", car));
}

bool Announcer::loadTextureUnlock(std::string_view car) {
    return loadRaceGroup(std::format("{}_texture", car));
}

std::string Announcer::start(int group, int line) {
    if (group < 0 || static_cast<std::size_t>(group) >= m_groups.size())
        return {};
    Group& g = m_groups[static_cast<std::size_t>(group)];
    std::string name;
    if (m_mm1 && line < 0) {
        // MM1: mmVoiceCommentary::CatName(prefix, count, add), its last name shared by every group.
        name = mm1CatName(g.prefix, static_cast<int>(g.end - g.add), static_cast<int>(g.add), randomizeSeed(),
                          m_mm1Last);
    } else {
        // AudSpeechData::GetName (a given line) / GetRandomName.
        const int n = line >= 0
                          ? line
                          : pickLine(g.end, g.add, g.last, randomizeNumber(g.add + 1.0f, g.end + kAlmostOne));
        g.last = n;
        name = lineName(g.prefix, n);
    }
    // AudStream::PlayOnce: a line whose file does not exist plays nothing.
    if (m_mixer && m_bank &&
        m_current.load(*m_mixer, *m_bank, m_mm1 ? "mm1:" + fileName(name) : fileName(name), Bus::Voice)) {
        // AudSpeech::SetVolume(1) (mmPlayer::InitSpeechAudio, InitCC).
        m_current.setVolume(1.0f);
        m_current.playOnce();
    }
    return fileName(name);
}

bool Announcer::putInQueue(int group, int line, float delay) {
    // AudSpeech::PutInQueue: the first free slot, else the play is dropped.
    for (auto& q : m_queue) {
        if (q.group == -1) {
            q = {group, line, delay};
            return true;
        }
    }
    return false;
}

std::string Announcer::play(int group, float delay, int line) {
    if (group < 0 || static_cast<std::size_t>(group) >= m_groups.size())
        return {};
    if (delay == 0.0f) {
        // AudSpeech::PlayStream: stop the line playing, start this one.
        if (m_current.playing())
            m_current.stop();
        return start(group, line);
    }
    if (!putInQueue(group, line, delay))
        return {};
    return fileName(m_groups[static_cast<std::size_t>(group)].prefix);
}

std::string Announcer::playPreRace() {
    // mmRaceSpeech::PlayPreRace: r in [0, 11.5): up to 7.5 the mode's lines,
    // to 8.5 the time of day, to 9.5 the weather (nothing if that group was
    // not loaded), above that the car (else the mode's lines). An unset range
    // (-1, -1) draws group 0.
    if (m_kind != Kind::Race)
        return {};
    if (m_mm1)
        return playMm1PreRace();
    const double r = randomizeNumber(11.5f);
    int group;
    if (r <= 7.5)
        group = randomGroup(m_preRaceFirst, m_preRaceLast);
    else if (r <= 8.5)
        group = m_timeOfDay;
    else if (r <= 9.5)
        group = m_weather;
    else
        group = m_vehiclePreRace != -1 ? m_vehiclePreRace : randomGroup(m_preRaceFirst, m_preRaceLast);
    if (group == -1)
        return {};
    stop();
    return play(group, kPreRaceDelay);
}

std::string Announcer::playFinalCheckpoint() {
    if (m_finalCheckpoint == -1)
        return {};
    stop();
    return play(m_finalCheckpoint, 0.0f);
}

std::string Announcer::playFinalLap() {
    // mmRaceSpeech::PlayFinalLap stops the line playing even without a
    // final-lap group (and would then read past the groups; OpenMM2 plays
    // nothing).
    stop();
    return play(m_finalLap, 0.0f);
}

std::string Announcer::playDamagePenalty() {
    if (m_damagePenalty == -1)
        return {};
    stop();
    return play(m_damagePenalty, 0.0f);
}

std::string Announcer::playRaceProgress() {
    if (m_raceProgress == -1)
        return {};
    stop();
    return play(m_raceProgress, 0.0f);
}

std::string Announcer::playResults(int position, int racers) {
    if (position == 1)
        return playResults(RaceOutcome::Win);
    if (0 < position - 1 && position - 1 < racers / 2)
        return playResults(RaceOutcome::Mid);
    return playResults(RaceOutcome::Poor);
}

std::string Announcer::playResults(RaceOutcome outcome) {
    // PlayResultsWin / Mid: the car's line when r > 5 (of 10) and it has one;
    // PlayResultsPoor: when r > 8. Otherwise the mode's line, or nothing.
    const double r = randomizeNumber(10.0f);
    int group = -1;
    switch (outcome) {
    case RaceOutcome::Win:
        group = 5.0 < r && m_vehicleResultsWin != -1 ? m_vehicleResultsWin : m_resultsWin;
        break;
    case RaceOutcome::Mid:
        group = 5.0 < r && m_vehicleResultsMid != -1 ? m_vehicleResultsMid : m_resultsMid;
        break;
    case RaceOutcome::Poor:
        group = 8.0 < r && m_vehicleResultsPoor != -1 ? m_vehicleResultsPoor : m_resultsPoor;
        break;
    }
    if (group == -1)
        return {};
    stop();
    return play(group, 0.0f);
}

std::string Announcer::playUnlockRace() {
    // No Stop: the line waits in the queue behind the one playing.
    if (m_unlockRaceFirst == -1.0f)
        return {};
    return play(randomGroup(m_unlockRaceFirst, m_unlockRaceLast), kUnlockDelay);
}

std::string Announcer::playUnlockVehicle() {
    if (m_unlockVehicleFirst == -1.0f)
        return {};
    return play(randomGroup(m_unlockVehicleFirst, m_unlockVehicleLast), kUnlockDelay);
}

std::string Announcer::playUnlockTexture() {
    if (m_unlockTexture == -1)
        return {};
    stop();
    return play(m_unlockTexture, 0.0f);
}

void Announcer::beginCopsAndRobbers() {
    // mmSpeechContainer::InitCNR: "BULLSHIT" (bullshit.csv) in SF, CNRLONDON
    // everywhere else; mmCNRSpeech::LoadGroup / SetReadState.
    reset(Kind::CopsAndRobbers);
    const SpeechTable* t =
        table(std::format("aud/spchdata/{}.csv", str::iequals(m_city, "sf") ? "bullshit" : "cnrlondon"));
    if (!t)
        return;
    for (const auto& row : t->rows) {
        if (row.header()) {
            m_events.push_back({row.eventName(), m_groupCount, m_groupCount});
            continue;
        }
        if (m_events.empty())
            continue; // MM2 would write before its first event
        m_events.back().last = m_groupCount;
        float end = row.end, add = row.add;
        // "num used": a random window of that many lines.
        if (row.numUsed < end - add) {
            const double first = randomizeNumber(add, (end - row.numUsed) + kAlmostOne);
            add = static_cast<float>(static_cast<int>(first));
            end = row.numUsed + add;
        }
        addGroup(row.name, end, add);
        m_groupCount += 1.0f;
    }
}

std::string Announcer::playCopsAndRobbers(std::string_view event) {
    // mmCNRSpeech::Play(char*).
    if (m_kind != Kind::CopsAndRobbers)
        return {};
    for (const auto& e : m_events) {
        if (!str::iequals(e.name, event))
            continue;
        const int group = e.first != e.last ? randomGroup(e.first, e.last) : static_cast<int>(e.first);
        if (group == -1)
            return {};
        stop();
        return play(group, kShortDelay);
    }
    return {};
}

bool Announcer::loadCrashCourseGroup(const std::string& name) {
    const char* folder = m_cityKind == 1 ? "ccs" : "ccl";
    const SpeechTable* t = table(std::format("aud/spchdata/{}/{}.csv", folder, name));
    if (!t)
        return false;
    // mmCCSpeech::LoadGroup / SetReadState.
    int state = -1;
    m_ccUnlockCount = 0;
    for (const auto& row : t->rows) {
        if (row.header()) {
            const int index = static_cast<int>(m_groupCount);
            if (row.headerIs("PRERACE")) {
                state = 0;
                m_ccPreRace = index;
            } else if (row.headerIs("UNLOCK")) {
                state = 1;
                m_ccUnlock = index;
                if (++m_ccUnlockCount > 1)
                    allocateQueueSlot();
            } else if (row.headerIs("CHECKPOINT")) {
                state = 2;
                m_ccCheckPoint = index;
            } else if (row.headerIs("RESULTSPOOR")) {
                state = 3;
                m_ccResultsPoor = index;
            } else if (row.headerIs("RESULTSWIN")) {
                state = 4;
                m_ccResultsWin = index;
            }
            continue;
        }
        addGroup(row.name, row.end, row.add);
        // Pre-race rows get one more queue slot per line.
        if (state == 0) {
            const int end = static_cast<int>(row.end), add = static_cast<int>(row.add);
            for (int k = add + 1; k <= end; ++k)
                allocateQueueSlot();
        }
        m_groupCount += 1.0f;
    }
    return true;
}

bool Announcer::beginCrashCourse(int lesson) {
    // mmSpeechContainer::InitCC / mmCCSpeech::SetSubPath: SF or London only.
    reset(Kind::CrashCourse);
    if (str::iequals(m_city, "sf"))
        m_cityKind = 1;
    else if (str::iequals(m_city, "london"))
        m_cityKind = 2;
    else {
        reset(Kind::None);
        return false;
    }
    const bool london = str::iequals(m_city, "london");
    loadCrashCourseGroup(std::format("{}{}", london ? "ccl" : "ccs", lesson));
    if (lesson == 4) {
        loadCrashCourseGroup("cc_cpoint_waveinfo");
        // LoadCheckPointIndexInfo: one line number (atoi) per checkpoint.
        if (m_vfs)
            if (auto text = readText(*m_vfs, std::format("aud/spchdata/{}/cc_cpoint_indexinfo.csv",
                                                         m_cityKind == 1 ? "ccs" : "ccl"))) {
                const auto lines = fgetsLines(*text);
                for (std::size_t i = 1; i < lines.size(); ++i)
                    m_ccCheckPointLines.push_back(crtAtoi(field(strtokFields(lines[i]), 0)));
            }
    }
    return true;
}

std::string Announcer::playCrashCoursePreRace() {
    // mmCCSpeech::PlayPreRace (its RandomizeNumber(10) is unused).
    if (m_kind != Kind::CrashCourse)
        return {};
    stop();
    std::string line = play(m_ccPreRace, kPreRaceDelay);
    playCrashCourseCheckPoint(0, kPreRaceDelay + kShortDelay);
    return line;
}

std::string Announcer::playCrashCourseCheckPoint(int index, float delay) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_ccCheckPointLines.size())
        return {};
    const int line = m_ccCheckPointLines[static_cast<std::size_t>(index)];
    if (line == -1)
        return {};
    return play(m_ccCheckPoint, delay, line);
}

std::string Announcer::playCrashCourseResults(bool passed) {
    if (m_kind != Kind::CrashCourse)
        return {};
    stop();
    return play(passed ? m_ccResultsWin : m_ccResultsPoor, 0.0f);
}

std::string Announcer::playCrashCourseUnlock() { return play(m_ccUnlock, kShortDelay); }

void Announcer::update(float dt) {
    // AudSpeech::Update.
    for (auto& q : m_queue) {
        q.delay -= dt;
        if (m_current.playing())
            continue;
        if (q.group != -1 && q.delay <= 0.0f) {
            const Queued due = q;
            q = {};
            play(due.group, 0.0f, due.line);
            return;
        }
    }
}

bool Announcer::speaking() const {
    if (m_current.playing())
        return true;
    return std::any_of(m_queue.begin(), m_queue.end(), [](const Queued& q) { return q.group != -1; });
}

void Announcer::stop() {
    // AudSpeech::Stop: EmptyQueue, then stop the line playing.
    for (auto& q : m_queue)
        q = {};
    if (m_current.playing())
        m_current.stop();
}

// --- CreatureVoice --------------------------------------------------------------------

void CreatureVoice::advanceClock(float dt) { g_impactClock += dt; }

void CreatureVoice::resetGlobals() {
    g_impactClock = 0.0f;
    g_lastAvoidLine = 0;
    g_lastImpactLine = 0;
}

void CreatureVoice::load(Mixer& mixer, SoundBank& bank, CreatureVoiceDef def) {
    m_def = std::move(def);
    m_avoids.clear();
    for (const auto& t : m_def.triggers) {
        Avoid a;
        a.def = t;
        a.slots.resize(t.lines.size());
        a.speakers.assign(t.lines.size(), nullptr);
        for (std::size_t i = 0; i < t.lines.size(); ++i)
            a.slots[i].load(mixer, bank, t.lines[i].wave, Bus::Effects);
        m_avoids.push_back(std::move(a));
    }
    m_impactSlots.clear();
    m_impactSlots.resize(m_def.impactLines.size());
    m_impactSpeakers.assign(m_def.impactLines.size(), nullptr);
    for (std::size_t i = 0; i < m_def.impactLines.size(); ++i)
        m_impactSlots[i].load(mixer, bank, m_def.impactLines[i].wave, Bus::Effects);
    m_impactQueued = false;
    m_attenuation = 1.0f;
    m_pan = m_distance2 = 0.0f;
}

bool CreatureVoice::eligible(const Avoid& a) const {
    // AudCreatureAvoid::IsEligible.
    return !(a.timeIn < a.def.minTimeInRange && a.def.maxTimeOutOfRange < a.timeOut);
}

void CreatureVoice::avoid() {
    for (auto& a : m_avoids) {
        if (!eligible(a) || a.queued || a.slots.empty())
            continue;
        // QueuePlay: RandomizeNumber(2n) below n picks that line, else none;
        // the line said last by any creature moves on by one.
        const int n = static_cast<int>(a.slots.size());
        int line = static_cast<int>(randomizeNumber(static_cast<float>(n * 2)));
        if (n <= line)
            continue;
        if (line == g_lastAvoidLine && n <= ++line)
            line = 0;
        g_lastAvoidLine = line;
        a.line = static_cast<std::size_t>(line);
        a.queued = true;
        a.queueTime = 0.0f;
    }
}

void CreatureVoice::impact(float force) {
    // AudCreatureImpact::QueuePlay.
    if (m_impactQueued || m_impactSlots.empty() || g_impactClock < kImpactCooldown ||
        force < m_def.minImpactForce)
        return;
    m_impactTime = 0.0f;
    const int n = static_cast<int>(m_impactSlots.size());
    int line = static_cast<int>(randomizeNumber(static_cast<float>(n) - 0.01f));
    if (line == g_lastImpactLine && n <= ++line)
        line = 0;
    g_lastImpactLine = line;
    m_impactLine = static_cast<std::size_t>(line);
    m_impactQueued = true;
}

bool CreatureVoice::ownerHasSlot() {
    // Play: Aud3DObject::UpdateNonVirtual on the container, which must then
    // hold a slot. Without a container nothing is checked.
    return !m_owner || m_owner->requestSlot();
}

void CreatureVoice::playAvoid(Avoid& a) {
    // AudCreatureAvoid::Play: a line already playing stays queued.
    auto& slot = a.slots[a.line];
    if (slot.playing() || !ownerHasSlot())
        return;
    slot.setVolume(m_attenuation * a.def.lines[a.line].volume);
    slot.setPan(m_pan);
    slot.playOnce();
    a.speakers[a.line] = m_owner;
    a.queued = false;
}

void CreatureVoice::playImpact() {
    // AudCreatureImpact::Play.
    auto& slot = m_impactSlots[m_impactLine];
    if (!slot.valid() || slot.playing() || !ownerHasSlot())
        return;
    slot.setVolume(m_attenuation * m_def.impactLines[m_impactLine].volume);
    slot.setPan(m_pan);
    slot.playOnce();
    m_impactSpeakers[m_impactLine] = m_owner;
    g_lastImpactLine = static_cast<int>(m_impactLine);
    m_impactQueued = false;
    g_impactClock = 0.0f;
}

void CreatureVoice::updateAttenuation(float attenuation, float pan, float distance2) {
    // AudCreature::UpdateAttenuation: the lines being said follow; the
    // squared distance gates the near-miss lines.
    m_attenuation = attenuation;
    m_pan = pan;
    for (auto& a : m_avoids)
        for (std::size_t i = 0; i < a.slots.size(); ++i)
            if (a.slots[i].playing()) {
                a.slots[i].setVolume(a.def.lines[i].volume * m_attenuation);
                a.slots[i].setPan(m_pan);
            }
    m_distance2 = distance2;
    for (std::size_t i = 0; i < m_impactSlots.size(); ++i)
        if (m_impactSlots[i].playing()) {
            m_impactSlots[i].setVolume(m_def.impactLines[i].volume * m_attenuation);
            m_impactSlots[i].setPan(m_pan);
        }
}

void CreatureVoice::update(float speed, float dt) {
    // AudCreatureAvoid::Update.
    for (auto& a : m_avoids) {
        if (a.def.minSpeed <= speed && speed < a.def.maxSpeed) {
            a.timeIn += dt;
            a.timeOut = 0.0f;
        } else {
            a.timeOut += dt;
            a.timeIn = 0.0f;
        }
        if (!a.queued)
            continue;
        a.queueTime += dt;
        if (kAvoidQueueTimeout <= a.queueTime) {
            a.queued = false;
            continue;
        }
        if (m_distance2 <= kAvoidMaxDistance2)
            playAvoid(a);
    }
    // AudCreatureImpact::Update: the timer restarts whether or not the line
    // could play.
    if (m_impactQueued) {
        m_impactTime += dt;
        if (m_def.impactLines[m_impactLine].delay <= m_impactTime) {
            playImpact();
            m_impactTime = 0.0f;
        }
    }
}

void CreatureVoice::unassign() {
    for (auto& a : m_avoids)
        a.queued = false;
    m_impactQueued = false;
}

void CreatureVoice::stop() {
    unassign();
    for (auto& a : m_avoids) {
        for (auto& s : a.slots)
            s.stop();
        std::ranges::fill(a.speakers, nullptr);
    }
    for (auto& s : m_impactSlots)
        s.stop();
    std::ranges::fill(m_impactSpeakers, nullptr);
}

void CreatureVoice::stopLinesOf(const Owner* speaker) {
    if (!speaker)
        return;
    auto stopIn = [speaker](std::vector<SoundSlot>& slots, std::vector<const Owner*>& speakers) {
        for (std::size_t i = 0; i < slots.size() && i < speakers.size(); ++i)
            if (speakers[i] == speaker) {
                slots[i].stop();
                speakers[i] = nullptr;
            }
    };
    for (auto& a : m_avoids)
        stopIn(a.slots, a.speakers);
    stopIn(m_impactSlots, m_impactSpeakers);
}

bool CreatureVoice::speaking() const {
    for (const auto& a : m_avoids)
        if (!a.slots.empty() && a.slots[a.line].playing())
            return true;
    return !m_impactSlots.empty() && m_impactSlots[m_impactLine].playing();
}

void CreatureVoice::echoOn(float delay) {
    auto on = [&](SoundSlot& s) {
        s.enableEcho();
        s.setEchoDelay(delay);
        s.setEchoAttenuation(kEchoAttenuation);
    };
    for (auto& a : m_avoids)
        for (auto& s : a.slots)
            on(s);
    for (auto& s : m_impactSlots)
        on(s);
}

void CreatureVoice::echoOff() {
    for (auto& a : m_avoids)
        for (auto& s : a.slots)
            s.disableEcho();
    for (auto& s : m_impactSlots)
        s.disableEcho();
}

void CreatureVoice::updateEcho(float dt) {
    for (auto& a : m_avoids)
        for (auto& s : a.slots)
            s.updateEcho(dt);
    for (auto& s : m_impactSlots)
        s.updateEcho(dt);
}

} // namespace mm2::audio::game
