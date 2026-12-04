// MM1's CD music: GetCDTrack's choice, cue sheets and the player, on invented discs written to a temporary
// folder.
#include "TestData.h"
#include "audio/Mm1CdMusic.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace mm2::audio;

namespace {

std::span<const std::byte> bytesOf(std::string_view s) {
    return std::as_bytes(std::span(s.data(), s.size()));
}

std::set<int> tracksFor(Mm1CdTrackRequest request) {
    std::set<int> seen;
    for (std::int32_t seed = 0; seed < 3000; ++seed) {
        bool resultsPlayed = false;
        seen.insert(mm1CdTrack(request, resultsPlayed, seed));
    }
    return seen;
}

constexpr std::size_t kSector = 2352;

// `sectors` raw sectors whose stereo samples are all `left`, `right`.
void appendSectors(std::vector<std::int16_t>& out, std::size_t sectors, std::int16_t left,
                   std::int16_t right) {
    for (std::size_t i = 0; i < sectors * kSector / 4; ++i) {
        out.push_back(left);
        out.push_back(right);
    }
}

void writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Renders until the music sounds (it loads in the background), at most two seconds.
bool waitForSound(Mm1CdMusic& music, std::vector<float>& out) {
    for (int i = 0; i < 200; ++i) {
        music.render(out.data(), static_cast<int>(out.size() / 2));
        if (out.back() != 0.0f)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

} // namespace

TEST(Mm1CdTrack, ChoosesByModeAsGetCDTrack) {
    EXPECT_EQ(tracksFor({Mm1GameMode::Cruise}), (std::set<int>{8, 9, 15}));
    EXPECT_EQ(tracksFor({Mm1GameMode::Checkpoint}), (std::set<int>{4, 5, 7, 14, 15}));
    EXPECT_EQ(tracksFor({Mm1GameMode::CopsAndRobbers}), (std::set<int>{10}));
    EXPECT_EQ(tracksFor({Mm1GameMode::Circuit}), (std::set<int>{4, 5, 7, 14}));
    EXPECT_EQ(tracksFor({Mm1GameMode::Blitz}), (std::set<int>{4, 5, 7, 14}));
    EXPECT_EQ(tracksFor({Mm1GameMode::Other}), (std::set<int>{3}));
}

TEST(Mm1CdTrack, NightOrSnowComesBeforeTheMode) {
    const std::set<int> dark{6, 12, 13, 16};
    EXPECT_EQ(tracksFor({Mm1GameMode::CopsAndRobbers, true, false}), dark);
    EXPECT_EQ(tracksFor({Mm1GameMode::Cruise, false, true}), dark);
    EXPECT_EQ(tracksFor({Mm1GameMode::Blitz, true, true}), dark);
}

TEST(Mm1CdTrack, SameSeedSameTrack) {
    for (std::int32_t seed : {1, 77, 123456}) {
        bool a = false, b = false;
        EXPECT_EQ(mm1CdTrack({Mm1GameMode::Checkpoint}, a, seed),
                  mm1CdTrack({Mm1GameMode::Checkpoint}, b, seed));
    }
}

TEST(Mm1CdTrack, ResultsTrackPlaysOnceUntilADayRace) {
    bool resultsPlayed = false;
    Mm1CdTrackRequest over{Mm1GameMode::Circuit};
    over.raceOver = true;
    EXPECT_EQ(mm1CdTrack(over, resultsPlayed, 5), 11);
    EXPECT_TRUE(resultsPlayed);
    EXPECT_EQ(mm1CdTrack(over, resultsPlayed, 5), -1);
    // A night race leaves the flag alone; a day race clears it.
    mm1CdTrack({Mm1GameMode::Circuit, true, false}, resultsPlayed, 5);
    EXPECT_TRUE(resultsPlayed);
    mm1CdTrack({Mm1GameMode::Circuit}, resultsPlayed, 5);
    EXPECT_FALSE(resultsPlayed);
    EXPECT_EQ(mm1CdTrack(over, resultsPlayed, 5), 11);
}

TEST(CueSheet, ReadsFilesTracksAndIndexes) {
    const std::string text = "\xEF\xBB\xBFREM an invented disc\r\n"
                             "FILE \"Invented Disc (Track 1).bin\" BINARY\r\n"
                             "  TRACK 01 MODE1/2352\r\n"
                             "    INDEX 01 00:00:00\r\n"
                             "FILE audio.bin motorola\r\n"
                             "  TRACK 02 AUDIO\r\n"
                             "    PREGAP 00:02:00\r\n"
                             "    INDEX 00 00:00:00\r\n"
                             "    INDEX 01 00:02:00\r\n"
                             "  TRACK 03 AUDIO\r\n"
                             "    INDEX 01 01:00:74\r\n"
                             "  TRACK 04 AUDIO\r\n"
                             "    INDEX 01 00:61:00\r\n"; // malformed: no INDEX 01
    std::string error;
    const auto sheet = parseCueSheet(bytesOf(text), &error);
    ASSERT_TRUE(sheet) << error;
    ASSERT_EQ(sheet->files.size(), 2u);
    EXPECT_EQ(sheet->files[0].name, "Invented Disc (Track 1).bin");
    EXPECT_EQ(sheet->files[0].type, "BINARY");
    EXPECT_EQ(sheet->files[1].name, "audio.bin");
    EXPECT_EQ(sheet->files[1].type, "MOTOROLA");
    ASSERT_EQ(sheet->tracks.size(), 4u);
    EXPECT_EQ(sheet->tracks[0].number, 1);
    EXPECT_EQ(sheet->tracks[0].mode, "MODE1/2352");
    EXPECT_EQ(sheet->tracks[0].file, 0u);
    EXPECT_EQ(sheet->tracks[1].mode, "AUDIO");
    EXPECT_EQ(sheet->tracks[1].file, 1u);
    EXPECT_EQ(sheet->tracks[1].index1, 150);
    EXPECT_EQ(sheet->tracks[2].index1, 60 * 75 + 74);
    EXPECT_EQ(sheet->tracks[3].index1, -1);
}

TEST(CueSheet, RejectsMalformedSheetsWithoutThrowing) {
    std::string error;
    EXPECT_FALSE(parseCueSheet({}, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(parseCueSheet(bytesOf("TRACK 01 AUDIO\nINDEX 01 00:00:00\n"), &error));
    EXPECT_FALSE(parseCueSheet(bytesOf("FILE \"\" BINARY\nTRACK 01 AUDIO\n"), &error));
    EXPECT_FALSE(parseCueSheet(bytesOf("FILE a.bin BINARY\n"), &error));
    const std::vector<std::byte> noise(4096, std::byte{0xFF});
    EXPECT_FALSE(parseCueSheet(noise, &error));
}

TEST(Mm1CdMusic, PlaysRepeatsStopsAndResumesACueSheetsTracks) {
    const mm2::test::TempDir dir("mm1cd");
    // Track 1: 10 sectors of data; track 2: 20 sectors of one level; track 3: 15 sectors of another.
    std::vector<std::int16_t> image;
    appendSectors(image, 10, 0x1234, 0x5678);
    appendSectors(image, 20, 1000, -1000);
    appendSectors(image, 15, 2000, -2000);
    writeFile(dir.path() / "invented disc.bin", std::as_bytes(std::span(image)));
    const std::string cue = "FILE \"invented disc.bin\" BINARY\n"
                            "TRACK 01 MODE1/2352\nINDEX 01 00:00:00\n"
                            "TRACK 02 AUDIO\nINDEX 01 00:00:10\n"
                            "TRACK 03 AUDIO\nINDEX 01 00:00:30\n";
    writeFile(dir.path() / "invented.cue", bytesOf(cue));

    const auto music = Mm1CdMusic::open(dir.path() / "invented.cue", 44100);
    ASSERT_TRUE(music);
    EXPECT_TRUE(music->scanned());
    EXPECT_EQ(music->trackCount(), 2);
    EXPECT_FALSE(music->hasTrack(1));
    EXPECT_TRUE(music->hasTrack(2));
    EXPECT_TRUE(music->hasTrack(3));
    EXPECT_FALSE(music->play(1));
    EXPECT_FALSE(music->play(4));
    EXPECT_FALSE(music->playing());

    // Track 3 (8820 frames) plays over and over.
    ASSERT_TRUE(music->play(3));
    EXPECT_TRUE(music->playing());
    std::vector<float> out(2 * 4096);
    ASSERT_TRUE(waitForSound(*music, out));
    for (int i = 0; i < 5; ++i)
        music->render(out.data(), 4096);
    EXPECT_NEAR(out[out.size() - 2], 2000.0f / 32768.0f, 1e-4f);
    EXPECT_NEAR(out[out.size() - 1], -2000.0f / 32768.0f, 1e-4f);
    const Mm1CdMusic::Position at = music->position();
    EXPECT_EQ(at.track, 3);
    EXPECT_LT(at.frame, 15u * 588u);

    // Stopped, it is silent and remembers where it was.
    music->stop();
    EXPECT_FALSE(music->playing());
    music->render(out.data(), 4096);
    EXPECT_EQ(out.back(), 0.0f);
    EXPECT_EQ(music->position().track, 3);
    EXPECT_EQ(music->position().frame, at.frame);

    // Track 2 from a frame into it.
    ASSERT_TRUE(music->play(2, 5000));
    ASSERT_TRUE(waitForSound(*music, out));
    for (int i = 0; i < 3; ++i)
        music->render(out.data(), 4096);
    EXPECT_NEAR(out.back(), -1000.0f / 32768.0f, 1e-4f);
    EXPECT_EQ(music->position().track, 2);
}

TEST(Mm1CdMusic, StopRightAfterPlayStaysSilent) {
    const mm2::test::TempDir dir("mm1cd");
    std::vector<std::int16_t> image;
    appendSectors(image, 600, 3000, 3000);
    writeFile(dir.path() / "a.bin", std::as_bytes(std::span(image)));
    writeFile(dir.path() / "a.cue", bytesOf("FILE a.bin BINARY\nTRACK 02 AUDIO\nINDEX 01 00:00:00\n"));
    const auto music = Mm1CdMusic::open(dir.path() / "a.cue", 48000);
    ASSERT_TRUE(music);
    for (int i = 0; i < 20; ++i) {
        ASSERT_TRUE(music->play(2));
        music->stop();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::vector<float> out(2 * 1024, 1.0f);
    music->render(out.data(), 1024);
    EXPECT_EQ(out.back(), 0.0f);
    EXPECT_FALSE(music->playing());
}

TEST(Mm1CdMusic, RejectsWhatIsNotACdImage) {
    const mm2::test::TempDir dir("mm1cd");
    EXPECT_FALSE(Mm1CdMusic::open(dir.path() / "missing.bin", 48000));
    EXPECT_FALSE(Mm1CdMusic::open(dir.path() / "missing.cue", 48000));
    const std::vector<std::byte> small(kSector * 200, std::byte{0});
    writeFile(dir.path() / "zeros.bin", small);
    EXPECT_FALSE(Mm1CdMusic::open(dir.path() / "zeros.bin", 48000)); // no ISO volume descriptor
    // A cue sheet whose only audio track's file is missing.
    writeFile(dir.path() / "b.cue", bytesOf("FILE nothere.bin BINARY\nTRACK 02 AUDIO\nINDEX 01 00:00:00\n"));
    EXPECT_FALSE(Mm1CdMusic::open(dir.path() / "b.cue", 48000));
}

TEST(Mm1CdMusic, ScansARawImageForItsTracks) {
    const mm2::test::TempDir dir("mm1cd");
    // A 200-sector data track (an ISO volume descriptor in sector 16 giving its size), then 1600 sectors of
    // sound, 100 silent, 1700 of sound and 1200 nearly silent.
    constexpr std::size_t kData = 200;
    std::vector<std::int16_t> image;
    appendSectors(image, kData, 0, 0);
    auto* sector16 = reinterpret_cast<std::uint8_t*>(image.data()) + 16 * kSector;
    sector16[15] = 1; // mode 1
    sector16[16] = 1; // the primary volume descriptor
    std::memcpy(sector16 + 17, "CD001", 5);
    sector16[16 + 80] = static_cast<std::uint8_t>(kData);
    appendSectors(image, 1600, 4000, -4000);
    appendSectors(image, 100, 0, 0);
    appendSectors(image, 1700, 5000, -5000);
    appendSectors(image, 1200, 3, -3);
    writeFile(dir.path() / "raw.bin", std::as_bytes(std::span(image)));

    const auto music = Mm1CdMusic::open(dir.path() / "raw.bin", 44100);
    ASSERT_TRUE(music);
    for (int i = 0; i < 500 && !music->scanned(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_TRUE(music->scanned());
    EXPECT_EQ(music->trackCount(), 2);
    EXPECT_TRUE(music->hasTrack(2));
    EXPECT_TRUE(music->hasTrack(3));
    ASSERT_TRUE(music->play(3));
    std::vector<float> out(2 * 4096);
    ASSERT_TRUE(waitForSound(*music, out));
    music->render(out.data(), 4096);
    EXPECT_NEAR(out.back(), -5000.0f / 32768.0f, 1e-4f);

    // Destroyed while it scans: the scan stops rather than holding it up.
    const auto start = std::chrono::steady_clock::now();
    Mm1CdMusic::open(dir.path() / "raw.bin", 44100).reset();
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(5));
}

TEST(Mm1CdMusic, ScanHearsBothChannels) {
    const mm2::test::TempDir dir("mm1cd");
    // A data track, then one song with a 100-sector passage on the right channel only, and one with a
    // passage on the left only: two tracks, neither cut in two.
    constexpr std::size_t kData = 200;
    std::vector<std::int16_t> image;
    appendSectors(image, kData, 0, 0);
    auto* sector16 = reinterpret_cast<std::uint8_t*>(image.data()) + 16 * kSector;
    sector16[15] = 1;
    sector16[16] = 1;
    std::memcpy(sector16 + 17, "CD001", 5);
    sector16[16 + 80] = static_cast<std::uint8_t>(kData);
    appendSectors(image, 1600, 4000, -4000);
    appendSectors(image, 100, 0, 3000);
    appendSectors(image, 1600, 4000, -4000);
    appendSectors(image, 100, 0, 0);
    appendSectors(image, 1600, 5000, -5000);
    appendSectors(image, 100, -3000, 0);
    appendSectors(image, 1600, 5000, -5000);
    writeFile(dir.path() / "raw.bin", std::as_bytes(std::span(image)));

    const auto music = Mm1CdMusic::open(dir.path() / "raw.bin", 44100);
    ASSERT_TRUE(music);
    for (int i = 0; i < 500 && !music->scanned(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_TRUE(music->scanned());
    EXPECT_EQ(music->trackCount(), 2);
    EXPECT_TRUE(music->hasTrack(2));
    EXPECT_TRUE(music->hasTrack(3));
}
