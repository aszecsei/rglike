#include "engine/engine.h"
#include "engine/equipment.h"
#include "engine/lua_bindings.h"
#include "utils.hpp"
#include <ftxui/component/screen_interactive.hpp>
#include <spdlog/sinks/basic_file_sink.h>
#include <algorithm>
#include <filesystem>
#include <utility>

namespace engine {

Engine::Engine() {
    // Log to a file only: FTXUI draws to the terminal, so console output
    // would land on top of the game.
    auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>("logs/engine.log", true);

    logger_ = std::make_shared<spdlog::logger>("engine", std::move(file_sink));
    logger_->set_level(spdlog::level::debug);
    logger_->flush_on(spdlog::level::warn);
    logger_->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");

    spdlog::set_default_logger(logger_);

    logger_->info("Engine initialized");

    // Initialize Lua bindings
    LuaBindings::initialize(lua_, this, logger_);
    auto lua_exception_handler = utils::fnptr<int(lua_State*, sol::optional<const std::exception&>, sol::string_view)>(
        [this](lua_State* lua_state, sol::optional<const std::exception&> maybe_exception, sol::string_view description) {
            if (maybe_exception.has_value()) {
                logger_->error("<LuaError>[Exception]: {}", maybe_exception.value().what());
            } else {
                logger_->error("<LuaError>[Error]: {}", description);
            }
            return sol::stack::push(lua_state, description);
        }
    );
    lua_.set_exception_handler(lua_exception_handler);
    logger_->info("Lua initialized");
}

Engine::~Engine() {
    shutdown();
}

void Engine::load_data_files(const std::string& data_dir) {
    namespace fs = std::filesystem;

    if (!fs::exists(data_dir) || !fs::is_directory(data_dir)) {
        logger_->error("Data directory '{}' does not exist or is not a directory", data_dir);
        return;
    }

    logger_->info("Loading data files from '{}'", data_dir);
    bool failed_any_load = false;

    // Recursively iterate through all .lua files in the data directory
    for (const auto& entry : fs::recursive_directory_iterator(data_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".lua") {
            const auto& path = entry.path();
            logger_->info("Loading Lua script: {}", path.string());

            try {
                lua_.script_file(path.string());
                logger_->debug("Successfully loaded: {}", path.string());
            } catch (const sol::error& e) {
                logger_->error("Error loading {}: {}", path.string(), e.what());
                failed_any_load = true;
            }
        }
    }

    // A script that failed to load would make its items look undefined, so
    // only check references once everything has loaded.
    loaded_ = !failed_any_load && validate_item_references();
    logger_->info("Finished loading data files");
}

bool Engine::validate_item_references() const {
    bool valid = true;

    for (const auto& mob_id : mob_registry_.get_all_ids()) {
        const auto mob = mob_registry_.get(mob_id);
        if (!mob) continue;
        for (const auto& drop : mob->drops) {
            if (!item_registry_.has(drop.item_id)) {
                logger_->error("Mob '{}': drops unknown item '{}'", mob_id, drop.item_id);
                valid = false;
            }
        }
    }

    for (const auto& class_id : class_registry_.get_all_ids()) {
        const auto cls = class_registry_.get(class_id);
        if (!cls) continue;
        for (const auto& [slot, item_id] : cls->starting_equipment) {
            const auto item = item_registry_.get(item_id);
            if (!item) {
                logger_->error("Class '{}': starting_loadout.{} is unknown item '{}'",
                               class_id, to_string(slot), item_id);
                valid = false;
                continue;
            }
            const auto kind = item->equip_slot;
            const auto slots = kind ? physical_slots_for(*kind) : std::vector<EquipmentSlot>{};
            if (std::ranges::find(slots, slot) == slots.end()) {
                logger_->error("Class '{}': item '{}' cannot be worn in starting_loadout.{}",
                               class_id, item_id, to_string(slot));
                valid = false;
            }
        }
        for (const auto& item_id : cls->starting_inventory) {
            if (!item_registry_.has(item_id)) {
                logger_->error("Class '{}': starting_loadout.inventory has unknown item '{}'",
                               class_id, item_id);
                valid = false;
            }
        }
    }

    return valid;
}

void Engine::run() {
    running_ = true;
    logger_->info("Starting engine main loop");

    if (scene_manager_.empty()) {
        logger_->warn("No scenes in scene stack, engine will display empty screen");
    }

    auto screen = ftxui::ScreenInteractive::Fullscreen();
    screen_ = &screen;

    // Create a component that updates scene logic before rendering
    auto component = ftxui::Renderer(scene_manager_.get_component(), [this] {
        scene_manager_.update();  // Update scene logic each frame
        return scene_manager_.get_component()->Render();
    });

    screen.Loop(component);

    screen_ = nullptr;
    logger_->info("Engine main loop ended");
}

void Engine::shutdown() {
    if (running_) {
        logger_->info("Shutting down engine");
        running_ = false;
        if (screen_) {
            screen_->Exit();
        }
    }
}

} // namespace engine
