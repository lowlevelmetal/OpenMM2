#pragma once

#include "app/CommandLine.h"
#include "app/Settings.h"
#include "audio/AudioDevice.h"
#include "audio/Mm1CdMusic.h"
#include "audio/Music.h"
#include "audio/Mixer.h"
#include "game/Catalog.h"
#include "game/Strings.h"
#include "game/net/NetGame.h"
#include "platform/Input.h"
#include "render/DisplaySettings.h"
#include "render/ImGuiRenderer.h"
#include "render/Overlay2D.h"
#include "render/Renderer.h"
#include "vfs/GameSource.h"
#include "vfs/Vfs.h"

#include <filesystem>
#include <functional>
#include <vector>
#include <memory>
#include <optional>

namespace mm2::app {

class Screen;

// The mounted original game data and the tables every screen needs.
struct GameData {
    vfs::GameSource source;
    vfs::Vfs vfs;
    game::Catalog catalog;
    game::Strings strings;
    // OpenMM2: the MM1 source mountConfiguredMm1Source tried (UTF-8; empty: none), whether
    // OPENMM2_MM1_SOURCE named it, and why it could not be mounted (empty: it was mounted under mm1/), for
    // the Options page's disc card and MM1's CD music.
    std::string mm1Source;
    bool mm1FromEnvironment = false;
    std::string mm1Error;
};

// Long-lived state shared by all screens.
struct Context {
    CommandLine commandLine;
    Settings settings;
    std::filesystem::path settingsPath;
    render::DisplaySettings display;

    render::Renderer renderer;
    platform::Input input;
    std::unique_ptr<render::Overlay2D> overlay;
    std::unique_ptr<render::ImGuiRenderer> imgui;

    std::shared_ptr<audio::Mixer> mixer;
    audio::AudioDevice audioDevice;

    std::unique_ptr<GameData> game; // null until a usable game source is mounted

    // Multiplayer: exists while the multiplayer menus are open and during
    // multiplayer races (see docs/multiplayer.md).
    std::unique_ptr<game::NetGame> netGame;

    render::Device& device() { return *renderer.device; }
    platform::Window& window() { return *renderer.window; }

    // Work to run after the current frame is presented (e.g. applying new
    // display settings outside of any render pass).
    std::vector<std::function<void()>> afterFrame;

    // Screen switching: set `nextScreen` to change screens at the end of the
    // frame; set `quit` to leave the game.
    std::unique_ptr<Screen> nextScreen;
    bool quit = false;
    // OpenMM2: F9 in a race shows the original look (no tweaks) until pressed
    // again; not saved (Tweaks.h drawnTweaks).
    bool originalLook = false;
    // OpenMM2: F10's frame rate counter ([Display] ShowFps, read at start).
    // Kept out of settings.ini until saveSettings writes it, so an options
    // page's Cancel, which puts back its copy of the settings, does not undo
    // F10.
    bool showFps = false;
    // Automation: this frame is the last (as --frames' last, with its
    // --screenshot); set by OPENMM2_DEBUG_NET_SHOT_MS in a network race.
    bool lastFrameRequested = false;
    // Automation: --screenshot's picture of this frame as well, saved as
    // "<name>-<tag>.<ext>" (OPENMM2_DEBUG_NET_SHOT_MS's earlier times).
    int captureTag = -1;

    // Writes settings (including [Display]) to disk.
    void saveSettings();
    // Pushes volume settings to the mixer.
    void applyAudioSettings();

    // The interactive soundtrack, created on first use once game data is
    // mounted (null before that). Its streams play on Bus::Music.
    audio::MusicPlayer* music();
    void shutdownMusic();
    // OpenMM2: MM1's CD audio (its music) read from the mounted MM1 source (GameData::mm1Source),
    // opened on first use and again when that source changes (null without a cue sheet or raw disc image with
    // audio tracks). Its stream plays on Bus::Music.
    std::shared_ptr<audio::Mm1CdMusic> mm1CdMusic();

private:
    std::unique_ptr<audio::MusicPlayer> m_music;
    int m_musicStream = 0, m_ambienceStream = 0;
    std::shared_ptr<audio::Mm1CdMusic> m_cdMusic;
    int m_cdMusicStream = 0;
    std::optional<std::string> m_cdMusicSource; // the source m_cdMusic was tried from

public:
};

// One full-window state of the application: setup, frontend menus, a race.
// Per frame the app calls update() (inside an ImGui frame, so screens may use
// ImGui), then drawScene() if usesScene(), then drawOverlay().
class Screen {
public:
    virtual ~Screen() = default;
    virtual void update(Context& ctx, double dt) = 0;
    virtual bool usesScene() const { return false; }
    virtual void drawScene(Context&) {}
    virtual void drawOverlay(Context&) {}
    // The window was activated again after another application had it.
    virtual void activated(Context&) {}
    // OpenMM2: the screen's controls bind the key (app::run then leaves F11 and F12 to them).
    virtual bool bindsKey(platform::Key) const { return false; }
};

// Mounts `source` and loads the catalog and strings. Returns null (and sets
// `error`) when the archives cannot be read.
std::unique_ptr<GameData> loadGameData(const vfs::GameSource& source, std::string* error);

// OpenMM2 Enhanced: mounts Midtown Madness 1's data under mm1/ for its
// cities, from the OPENMM2_MM1_SOURCE environment variable or else
// [GameData] MM1Source. Logs and carries on when there is none or it fails,
// recording what it tried in `game` (mm1Source, mm1Error).
void mountConfiguredMm1Source(GameData& game, const Settings& settings);

} // namespace mm2::app
