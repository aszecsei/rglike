#pragma once

#include "scene_manager.h"
#include "game_data.h"
#include <ftxui/component/screen_interactive.hpp>
#include <sol/sol.hpp>
#include <spdlog/spdlog.h>
#include <cstdint>
#include <memory>
#include <optional>

namespace engine {

class Scene;

/**
 * @brief Core engine managing game lifecycle, rendering, and subsystems.
 *
 * The Engine owns:
 * - FTXUI screen for terminal rendering
 * - Lua state for data/scripting
 * - Scene manager for game state transitions
 * - Game data (the templates loaded from Lua)
 * - Logging system (file output only: FTXUI owns the terminal)
 *
 * Lifecycle:
 * 1. Construct engine (initializes subsystems)
 * 2. Load data files via load_data_files()
 * 3. Set initial scene via get_scene_manager().set_scene()
 * 4. Call run() to start main loop (blocks until exit)
 * 5. Shutdown via shutdown() or destructor
 *
 * @example
 * Engine engine;
 * engine.load_data_files("data");
 * engine.get_scene_manager().set_scene(std::make_unique<MainMenuScene>(&engine));
 * engine.run();
 */
class Engine {
public:
    Engine();
    ~Engine();

    void run();
    void shutdown();

    // Load Lua data files from a directory. loaded() is true afterwards only
    // if every script ran and every item reference resolved.
    void load_data_files(const std::string& data_dir);

    sol::state& get_lua_state() { return lua_; }
    std::shared_ptr<spdlog::logger> get_logger() { return logger_; }
    SceneManager& get_scene_manager() { return scene_manager_; }
    ftxui::ScreenInteractive* get_screen() { return screen_; }
    [[nodiscard]] const GameData& get_data() const { return data_; }

    // When set, every new game uses this seed instead of a random one.
    void set_fixed_seed(std::optional<std::uint32_t> seed) { fixed_seed_ = seed; }
    [[nodiscard]] std::optional<std::uint32_t> get_fixed_seed() const { return fixed_seed_; }

    [[nodiscard]] bool loaded() const { return loaded_; }

private:
    // Check that every item id used by mob drops and class loadouts exists,
    // and that worn gear fits its slot. Logs each problem and returns false
    // if there were any. Must run after all scripts, since they load in
    // filesystem order.
    [[nodiscard]] bool validate_item_references() const;

    GameData data_;  // Declared before lua_, whose bindings refer to it.
    sol::state lua_;
    std::shared_ptr<spdlog::logger> logger_;
    SceneManager scene_manager_;
    ftxui::ScreenInteractive* screen_ = nullptr;
    std::optional<std::uint32_t> fixed_seed_;
    bool running_ = false;
    bool loaded_ = false;
};

} // namespace engine
