#include "gameplay_scene.h"
#include <engine/engine.h>
#include <engine/ui/log_panel.h>
#include <engine/ui/world_panel.h>
#include <engine/ui/stats_panel.h>
#include <engine/ui/inventory_panel.h>
#include <engine/builders/town_builder.h>
#include <engine/components.h>
#include <engine/map_builder.h>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <spdlog/spdlog.h>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include "main_menu_scene.h"
#include "game_over_scene.h"

using namespace ftxui;

namespace {

engine::MapBuilderState build_town(const engine::GameData& data, uint32_t seed) {
    const auto require_terrain = [&](const std::string& id) {
        auto terrain = data.terrain.get(id);
        if (!terrain) throw std::runtime_error("Terrain '" + id + "' is not defined");
        return *terrain;
    };

    engine::MapBuilderChain chain;
    chain.start_with<engine::TownBuilder>(
        require_terrain("wall"), require_terrain("floor"),
        require_terrain("water"), require_terrain("grass"));

    auto town = chain.build_state(100, 50, seed);
    town.name = "The Town of Millhaven";
    return town;
}

} // namespace

GameplayScene::GameplayScene(engine::Engine* engine, engine::CharacterCreationData character_data)
    : engine::Scene(engine), character_data_(std::move(character_data)),
      seed_(engine->get_fixed_seed().value_or(std::random_device{}())),
      // Offset the seed so combat rolls don't replay the map's random sequence.
      world_(engine->get_data(), build_town(engine->get_data(), seed_), seed_ ^ 0x9E3779B9U) {

    spdlog::info("New game with seed {}", seed_);

    world_.setup_player(character_data_);
    add_initial_log_messages();
    setup_ui();
}

void GameplayScene::add_initial_log_messages() {
    // Get race and class names for welcome message
    std::string race_name = "Unknown";
    std::string class_name = "Unknown";

    if (auto race = get_engine()->get_data().races.get(character_data_.race_id)) {
        race_name = race->name;
    }
    if (auto char_class = get_engine()->get_data().classes.get(character_data_.class_id)) {
        class_name = char_class->name;
    }

    auto& log = world_.get_game_log();
    log.entry()
            .color(Color::Green)
            .text("Welcome to the game, ")
            .bold()
            .text(character_data_.name)
            .reset_style()
            .color(Color::Green)
            .text("!")
            .log();

    log.entry()
            .text("You are a ")
            .text(race_name)
            .text(" ")
            .text(class_name)
            .text(" exploring the world.")
            .log();
}

void GameplayScene::setup_ui() {
    auto log_panel = engine::ui::create_log_panel(world_.get_game_log());
    auto world_panel = engine::ui::create_world_panel(world_);
    auto stats_panel = engine::ui::create_stats_panel(world_);

    // 3-pane layout: [stats | world | log]. ResizableSplitLeft anchors stats
    // on the left; ResizableSplitRight anchors the log on the right of the
    // remaining space.
    auto right_split = ResizableSplitRight(log_panel, world_panel, &log_width_);
    auto split = ResizableSplitLeft(stats_panel, right_split, &stats_width_);

    // Create a component that handles keyboard input for player movement
    component_ = CatchEvent(Renderer(split, [this, split, log_panel] {
        auto status_text = log_panel->Focused()
            ? text("TAB: Game | Arrow/J/K: Scroll | PgUp/PgDn/Home/End: Jump | Q: Quit") | dim | center
            : text("TAB: Log | Arrow/Numpad: Move | g/d/i: Pickup/Drop/Inv | w/T: Equip/TakeOff | 5/.: Wait | Q: Quit") | dim | center;

        Element body = split->Render() | flex;
        if (modal_) {
            // Overlay the modal on top of the world. dbox stacks elements
            // back-to-front; the modal is the front layer.
            body = dbox({split->Render(), modal_->render(world_)}) | flex;
        }

        return vbox({
            text(world_.get_map_name()) | bold | center,
            separator(),
            body,
            separator(),
            status_text,
        }) | border;
    }), [this, log_panel, world_panel](const Event& event) {
        // An open modal swallows every event, so that nothing moves under it.
        if (modal_) {
            apply_modal_result(event == Event::Escape
                ? engine::ui::Close{}
                : modal_->on_event(world_, event));
            return true;
        }

        // Q to quit
        if (event == Event::Character('q') || event == Event::Character('Q')) {
            get_engine()->get_scene_manager().set_scene(std::make_unique<MainMenuScene>(get_engine()));
            return true;
        }

        // Tab to toggle focus
        if (event == Event::Tab) {
            if (!log_panel->Focused()) {
                log_panel->TakeFocus();
            } else {
                world_panel->TakeFocus();
            }
            return true;
        }

        // Inventory actions are routed only when the world panel has focus —
        // otherwise log-panel scrolling would steal letters.
        if (world_panel->Focused()) {
            const auto open = [this](engine::ui::ModalResult result) {
                apply_modal_result(std::move(result));
                return true;
            };
            if (event == Event::Character('i')) return open(engine::ui::open_inventory());
            if (event == Event::Character('d')) return open(engine::ui::open_drop(world_));
            if (event == Event::Character('g')) return open(engine::ui::open_pickup(world_));
            if (event == Event::Character('w')) return open(engine::ui::open_equip(world_));
            if (event == Event::Character('T')) return open(engine::ui::open_unequip(world_));
        }

        return false;
    });
}

void GameplayScene::apply_modal_result(engine::ui::ModalResult result) {
    if (std::holds_alternative<engine::ui::StayOpen>(result)) return;

    modal_.reset();
    if (auto* next = std::get_if<std::unique_ptr<engine::ui::Modal>>(&result)) {
        modal_ = std::move(*next);
    } else if (auto* action = std::get_if<std::unique_ptr<engine::Action>>(&result)) {
        world_.apply_player_action(std::move(*action));
    }
}

void GameplayScene::update() {
    // Update all game systems (camera, AI, physics, etc.)
    world_.update_systems();

    // If the player has died, snapshot their final stats and transition to
    // the game-over scene. The world is still alive — we just stop processing
    // it from this scene.
    if (world_.is_player_dead()) {
        auto& registry = world_.get_registry();
        auto player_entity = world_.get_player_entity();
        engine::Stats final_stats;
        if (auto* sc = registry.try_get<engine::StatsComponent>(player_entity)) {
            final_stats = static_cast<engine::Stats>(*sc);
        }
        std::string cause = world_.get_player_death_cause().value_or("an unknown foe");

        get_engine()->get_scene_manager().set_scene(
            std::make_unique<GameOverScene>(
                get_engine(),
                character_data_,
                std::move(final_stats),
                std::move(cause)));
    }
}

Component GameplayScene::get_component() {
    return component_;
}

void GameplayScene::on_enter() {
    spdlog::info("Entered gameplay scene");
}

void GameplayScene::on_exit() {
    spdlog::info("Exited gameplay scene");
}
