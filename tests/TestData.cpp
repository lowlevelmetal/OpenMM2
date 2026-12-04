#include "TestData.h"

#include "core/Log.h"
#include "core/StringUtil.h"
#include "vfs/GameSource.h"
#include "vfs/Mm1Source.h"

#include <cstdlib>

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

} // namespace mm2::test
