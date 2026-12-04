#include "TestData.h"

#include "core/Log.h"
#include "core/StringUtil.h"
#include "vfs/GameSource.h"
#include "vfs/Mm1Source.h"

#include <gtest/gtest.h>

#include <cctype>
#include <cstdlib>
#include <format>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace mm2::test {

const vfs::Vfs* gameData() {
    static const std::unique_ptr<vfs::Vfs> instance = []() -> std::unique_ptr<vfs::Vfs> {
        const char* env = std::getenv("OPENMM2_GAME_DATA");
        if (!env || !*env)
            return nullptr;
        std::string error;
        auto source = vfs::probeGameSource(str::toPath(env), &error);
        if (!source || !source->usable()) {
            log::error("OPENMM2_GAME_DATA: {}", source ? "missing archives" : error);
            return nullptr;
        }
        auto v = std::make_unique<vfs::Vfs>();
        if (!vfs::mountGameSource(*v, *source, &error)) {
            log::error("OPENMM2_GAME_DATA: {}", error);
            return nullptr;
        }
        return v;
    }();
    return instance.get();
}

const vfs::Vfs* mm1Data() {
    static const std::unique_ptr<vfs::Vfs> instance = []() -> std::unique_ptr<vfs::Vfs> {
        const char* env = std::getenv("OPENMM2_MM1_SOURCE");
        if (!env || !*env)
            return nullptr;
        std::string error;
        auto v = std::make_unique<vfs::Vfs>();
        if (!vfs::mountMm1Source(*v, str::toPath(env), &error)) {
            log::error("OPENMM2_MM1_SOURCE: {}", error);
            return nullptr;
        }
        return v;
    }();
    return instance.get();
}

std::vector<std::string> mm1Files(std::string_view dir, std::string_view suffix) {
    std::vector<std::string> out;
    if (const vfs::Vfs* v = mm1Data())
        for (const auto& e : v->listFiles())
            if (!e.isDirectory && str::istartsWith(e.path, dir) && str::iendsWith(e.path, suffix))
                out.push_back(e.path);
    return out;
}

TempDir::TempDir(std::string_view tag) {
#ifdef _WIN32
    const auto pid = static_cast<unsigned long>(_getpid());
#else
    const auto pid = static_cast<unsigned long>(getpid());
#endif
    std::string test = "test";
    if (const auto* info = ::testing::UnitTest::GetInstance()->current_test_info())
        test = std::format("{}_{}", info->test_suite_name(), info->name());
    for (char& c : test) // parameterised tests' names hold '/'
        if (!std::isalnum(static_cast<unsigned char>(c)))
            c = '_';
    m_path = std::filesystem::temp_directory_path() / std::format("openmm2_{}_{}_{}", tag, test, pid);
    std::error_code ec;
    std::filesystem::remove_all(m_path, ec);
    std::filesystem::create_directories(m_path);
}

TempDir::~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(m_path, ec);
}

} // namespace mm2::test
