#include <engine/engine.h>
#include <engine/lua_bindings.h>
#include "main_menu_scene.h"
#include <CLI/CLI.hpp>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <string>

int main(int argc, char** argv) {
    try {
        std::string data_dir = "data";
        std::optional<std::uint32_t> seed;

        CLI::App app{"A terminal roguelike", "rglike"};
        app.add_option("--data", data_dir, "Directory to load game data from")
            ->check(CLI::ExistingDirectory)
            ->capture_default_str();
        app.add_option("--seed", seed, "Seed for every new game (default: random)");
        CLI11_PARSE(app, argc, argv);

        engine::Engine game_engine{};

        // Generate Lua type definitions for editor support
        // engine::LuaBindings::generate_type_definitions("data/engine_api.lua");

        game_engine.load_data_files(data_dir);
        game_engine.set_fixed_seed(seed);

        game_engine.get_scene_manager().set_scene(std::make_unique<MainMenuScene>(&game_engine));

        game_engine.run();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Fatal: %s\n", e.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "Fatal: unknown exception\n");
        return 1;
    }
}
