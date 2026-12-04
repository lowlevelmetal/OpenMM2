// MM1 AngelRes (ARES) archives, read as Open1560's VirtualFileSystem does.
#include "TestData.h"
#include "core/File.h"
#include "vfs/AresArchive.h"
#include "vfs/Mm1Source.h"
#include "vfs/PrefixFs.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace mm2;
using namespace std::string_view_literals;

namespace {

void put32(std::vector<std::byte>& d, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        d.push_back(std::byte(v >> (8 * i)));
}

void putStr(std::vector<std::byte>& d, std::string_view s) {
    for (char c : s)
        d.push_back(std::byte(c));
}

void node(std::vector<std::byte>& d, std::uint32_t f0, std::uint32_t size, std::uint32_t ext, bool dir,
          std::uint32_t number, std::uint32_t name) {
    put32(d, f0);
    put32(d, size | (ext << 23));
    put32(d, (dir ? 1u : 0u) | (number << 1) | (name << 14));
}

// Roots: CITY/ (one child, TEX7.BMP via the '\1' number escape) and README.TXT.
std::vector<std::byte> sampleArchive() {
    const std::string names{"\0CITY\0README\0TXT\0TEX\1\0BMP\0", 26};
    constexpr std::uint32_t kData = 16 + 3 * 12 + 26;
    std::vector<std::byte> d;
    putStr(d, "ARES");
    put32(d, 3);
    put32(d, 2);
    put32(d, static_cast<std::uint32_t>(names.size()));
    node(d, 2, 1, 0, true, 0, 1);         // CITY/ -> node 2
    node(d, kData, 5, 13, false, 0, 6);   // README.TXT
    node(d, kData + 5, 3, 22, false, 7, 17); // TEX7.BMP
    putStr(d, names);
    putStr(d, "hellopix");
    return d;
}

std::string readAll(const RandomAccessFile& f) {
    std::string s(f.size(), '\0');
    EXPECT_TRUE(f.readExact(0, std::as_writable_bytes(std::span(s))));
    return s;
}

} // namespace

TEST(AresArchive, ListsAndReadsNestedFiles) {
    std::string err;
    auto ar = vfs::AresArchive::open(std::make_shared<MemoryFile>(sampleArchive()), "core.ar", &err);
    ASSERT_TRUE(ar) << err;
    ASSERT_EQ(ar->entries().size(), 2u);
    EXPECT_EQ(ar->entries()[0].name, "CITY/TEX7.BMP");
    EXPECT_EQ(ar->entries()[1].name, "README.TXT");

    auto tex = ar->open("city/tex7.bmp"sv); // lookups ignore case
    ASSERT_TRUE(tex);
    EXPECT_EQ(readAll(*tex), "pix");
    auto readme = ar->open("README.TXT"sv);
    ASSERT_TRUE(readme);
    EXPECT_EQ(readAll(*readme), "hello");
    EXPECT_FALSE(ar->exists("city"));
}

TEST(AresArchive, RejectsCorruptArchives) {
    std::string err;
    auto bad = sampleArchive();
    bad[0] = std::byte{'X'};
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(bad), "a.ar", &err));

    // A file running past the end of the archive.
    auto past = sampleArchive();
    past.resize(past.size() - 2);
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(past), "b.ar", &err));

    // A directory whose children run past the node table.
    auto dir = sampleArchive();
    dir[16 + 4] = std::byte{9};
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(dir), "c.ar", &err));

    // A directory that lists itself as its child.
    auto self = sampleArchive();
    self[16] = std::byte{0};
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(self), "d.ar", &err));
    EXPECT_NE(err.find("listed twice"), std::string::npos) << err;
}

// Directories sharing children would make a tree walk revisit them once per
// path to them (exponential in the chain length), so such archives are
// rejected the first time a node is reached twice.
TEST(AresArchive, RejectsDirectoriesThatShareChildren) {
    const std::string names{"\0A\0B\0F\0", 7};
    constexpr std::uint32_t kData = 16 + 3 * 12 + 7;
    std::vector<std::byte> d;
    putStr(d, "ARES");
    put32(d, 3);
    put32(d, 2);
    put32(d, static_cast<std::uint32_t>(names.size()));
    node(d, 2, 1, 0, true, 0, 1);      // A/ -> node 2
    node(d, 2, 1, 0, true, 0, 3);      // B/ -> node 2 as well
    node(d, kData, 1, 0, false, 0, 5); // F
    putStr(d, names);
    putStr(d, "x");
    std::string err;
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(d), "shared.ar", &err));
    EXPECT_NE(err.find("listed twice"), std::string::npos) << err;

    // A chain where directory i holds every later node: 2^30 paths for a tree
    // walk, but it fails at the first repeat.
    constexpr std::uint32_t kNodes = 32;
    const std::string chainNames{"\0D\1\0", 4};
    std::vector<std::byte> c;
    putStr(c, "ARES");
    put32(c, kNodes);
    put32(c, 1);
    put32(c, static_cast<std::uint32_t>(chainNames.size()));
    for (std::uint32_t i = 0; i + 1 < kNodes; ++i)
        node(c, i + 1, kNodes - i - 1, 0, true, i, 1);
    node(c, 0, 0, 0, false, kNodes - 1, 1);
    putStr(c, chainNames);
    EXPECT_FALSE(vfs::AresArchive::open(std::make_shared<MemoryFile>(c), "chain.ar", &err));
    EXPECT_NE(err.find("listed twice"), std::string::npos) << err;
}

TEST(PrefixFs, ServesFilesUnderThePrefixOnly) {
    std::string err;
    auto ar = vfs::AresArchive::open(std::make_shared<MemoryFile>(sampleArchive()), "core.ar", &err);
    ASSERT_TRUE(ar) << err;
    vfs::PrefixFs fs(ar, "MM1");
    EXPECT_TRUE(fs.exists("mm1/city/tex7.bmp"));
    EXPECT_FALSE(fs.exists("city/tex7.bmp"));
    auto f = fs.open("mm1/README.TXT"sv);
    ASSERT_TRUE(f);
    EXPECT_EQ(readAll(*f), "hello");
    std::vector<std::string> paths;
    fs.forEachFile([&](const vfs::EntryInfo& e) { paths.push_back(e.path); });
    ASSERT_EQ(paths.size(), 2u);
    EXPECT_EQ(paths[0], "mm1/city/tex7.bmp");
}

namespace {

// An archive holding one root file `name`.`ext`.
std::vector<std::byte> oneFileArchive(std::string_view name, std::string_view ext,
                                      std::string_view contents) {
    std::string names(1, '\0');
    names += name;
    names += '\0';
    const auto extOffset = static_cast<std::uint32_t>(names.size());
    names += ext;
    names += '\0';
    std::vector<std::byte> d;
    putStr(d, "ARES");
    put32(d, 1);
    put32(d, 1);
    put32(d, static_cast<std::uint32_t>(names.size()));
    node(d, static_cast<std::uint32_t>(16 + 12 + names.size()), static_cast<std::uint32_t>(contents.size()),
         extOffset, false, 0, 1);
    putStr(d, names);
    putStr(d, contents);
    return d;
}

} // namespace

// Picking CORE.AR itself mounts UI.AR and AUDIO.AR from its folder too, as
// picking the folder does (whatever the case of their names).
TEST(Mm1Source, CoreArMountsUiAndAudioBesideIt) {
    const test::TempDir temp("ares");
    const std::filesystem::path& dir = temp.path();
    ASSERT_TRUE(file::writeAtomic(dir / "CORE.AR", oneFileArchive("CORE", "TXT", "core")));
    ASSERT_TRUE(file::writeAtomic(dir / "Ui.ar", oneFileArchive("UI", "TXT", "ui")));
    ASSERT_TRUE(file::writeAtomic(dir / "audio.AR", oneFileArchive("AUDIO", "TXT", "audio")));
    for (const auto& source : {dir / "CORE.AR", dir}) {
        vfs::Vfs v;
        std::string err;
        ASSERT_TRUE(vfs::mountMm1Source(v, source, &err)) << err;
        EXPECT_TRUE(v.exists("mm1/core.txt"));
        EXPECT_TRUE(v.exists("mm1/ui.txt"));
        EXPECT_TRUE(v.exists("mm1/audio.txt"));
        EXPECT_FALSE(v.exists("ui.txt")); // only under the prefix
    }
    // CORE.AR on its own still mounts.
    std::filesystem::remove(dir / "Ui.ar");
    std::filesystem::remove(dir / "audio.AR");
    vfs::Vfs v;
    std::string err;
    ASSERT_TRUE(vfs::mountMm1Source(v, dir / "CORE.AR", &err)) << err;
    EXPECT_TRUE(v.exists("mm1/core.txt"));
    EXPECT_FALSE(v.exists("mm1/ui.txt"));
}

// The retail archives (OPENMM2_MM1_SOURCE): every node passes the checks and
// the walk lists every file (13,872 in the retail CORE.AR).
TEST(AresArchive, RetailArchivesListCompletely) {
    MM2_REQUIRE_MM1_DATA();
    std::size_t mm1 = 0;
    for (const auto& e : test::mm1Data()->listFiles())
        mm1 += e.path.starts_with("mm1/") ? 1 : 0;
    EXPECT_GT(mm1, 13000u);
    for (std::string_view path :
         {"mm1/city/chicago.cells", "mm1/city/chicago.ptl", "mm1/mtl/global.tsh", "mm1/tune/lighting.csv"})
        EXPECT_TRUE(test::mm1Data()->exists(path)) << path;
}

namespace {

// An archive of `files` empty root files, each named by the name table's
// string at offset 1 with name number `number`, or, with `dir`, of the
// directory `dir` holding one such file.
std::vector<std::byte> namedArchive(std::string_view table, std::uint32_t number, std::uint32_t files = 1,
                                    std::string_view dir = {}) {
    std::string names(1, '\0');
    names += table;
    const auto dirOffset = static_cast<std::uint32_t>(names.size());
    if (!dir.empty()) {
        names += dir;
        names += '\0';
    }
    const std::uint32_t nodes = dir.empty() ? files : 2;
    std::vector<std::byte> d;
    putStr(d, "ARES");
    put32(d, nodes);
    put32(d, dir.empty() ? files : 1);
    put32(d, static_cast<std::uint32_t>(names.size()));
    if (!dir.empty())
        node(d, 1, 1, 0, true, 0, dirOffset);
    for (std::uint32_t i = 0; i < (dir.empty() ? files : 1); ++i)
        node(d, 0, 0, 0, false, number, 1);
    putStr(d, names);
    return d;
}

} // namespace

// Names and paths are bounded as MM1's buffers bound them (255 characters of
// a name, 127 of a path): a name table without the NUL that ends a name is
// not read to its end for every node, and a small archive cannot make the
// reader keep gigabytes of paths.
TEST(AresArchive, RejectsNamesAndPathsBeyondMm1sBuffers) {
    std::string err;
    auto open = [&](const std::vector<std::byte>& d) {
        return vfs::AresArchive::open(std::make_shared<MemoryFile>(d), "bounds.ar", &err);
    };
    // A 127-character path, the longest MM1 can open, and one of 128.
    const std::string dir(100, 'D');
    auto ok = open(namedArchive(std::string(26, 'F') + '\0', 0, 1, dir));
    ASSERT_TRUE(ok) << err;
    ASSERT_EQ(ok->entries().size(), 1u);
    EXPECT_EQ(ok->entries()[0].name, dir + '/' + std::string(26, 'F'));
    EXPECT_FALSE(open(namedArchive(std::string(27, 'F') + '\0', 0, 1, dir)));
    EXPECT_NE(err.find("longer than 127"), std::string::npos) << err;

    // A name of 255 characters passes as a name (and is then too long a path
    // for a root file); one of 256, one with no NUL before the table ends and
    // one whose '\1's expand past 255 (four digits each for name number 8191)
    // refuse the archive.
    EXPECT_FALSE(open(namedArchive(std::string(255, 'N') + '\0', 0)));
    EXPECT_NE(err.find("longer than 127"), std::string::npos) << err;
    for (const std::string& table :
         {std::string(256, 'N') + '\0', std::string(40, 'N'), std::string(64, '\1') + '\0'}) {
        EXPECT_FALSE(open(namedArchive(table, 8191))) << table.size();
        EXPECT_NE(err.find("more than 255 characters"), std::string::npos) << err;
    }

    // 80,000 files under one 120-character name: each passes, but their
    // paths would take over 16 MiB (as stored and lowercased).
    EXPECT_FALSE(open(namedArchive(std::string(120, 'P') + '\0', 0, 80000)));
    EXPECT_NE(err.find("more than 16 MiB"), std::string::npos) << err;
}
