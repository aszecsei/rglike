#include "gameplay_scene.h"
#include <engine/engine.h>
#include <engine/ui/log_panel.h>
#include <engine/ui/world_panel.h>
#include <engine/ui/stats_panel.h>
#include <engine/ui/inventory_panel.h>
#include <engine/action.h>
#include <engine/builders/town_builder.h>
#include <engine/components.h>
#include <engine/equipment.h>
#include <engine/map_builder.h>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>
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
        if (modal_kind_ != engine::ui::InventoryModalKind::None) {
            // Overlay the modal on top of the world. dbox stacks elements
            // back-to-front; the modal is the front layer.
            auto modal = engine::ui::render_inventory_modal(
                world_, modal_kind_, pickup_choices_);
            body = dbox({split->Render(), modal}) | flex;
        }

        return vbox({
            text(world_.get_map_name()) | bold | center,
            separator(),
            body,
            separator(),
            status_text,
        }) | border;
    }), [this, log_panel, world_panel](const Event& event) {
        // Modal keys win when a modal is open. They handle Esc + slot letters
        // and dispatch the corresponding action.
        if (modal_kind_ != engine::ui::InventoryModalKind::None) {
            return handle_modal_event(event);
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
            if (event == Event::Character('i')) {
                modal_kind_ = engine::ui::InventoryModalKind::Inspect;
                return true;
            }
            if (event == Event::Character('d')) {
                auto& registry = world_.get_registry();
                auto* inv = registry.try_get<engine::InventoryComponent>(
                    world_.get_player_entity());
                if (!inv || inv->slots.empty()) {
                    world_.get_game_log().entry()
                        .text("You have nothing to drop.")
                        .log();
                } else {
                    modal_kind_ = engine::ui::InventoryModalKind::DropChoice;
                }
                return true;
            }
            if (event == Event::Character('g')) {
                open_pickup_choice();
                return true;
            }
            if (event == Event::Character('w')) {
                // Open equip modal only if the bag holds at least one
                // equippable item; otherwise log a hint.
                auto& registry = world_.get_registry();
                auto player = world_.get_player_entity();
                const auto* inv = registry.try_get<engine::InventoryComponent>(player);
                const auto& items = world_.get_data().items;
                bool any = false;
                if (inv) {
                    for (const auto& slot : inv->slots) {
                        if (!slot.unique_item) continue;
                        if (!registry.valid(*slot.unique_item)) continue;
                        const auto* ic = registry.try_get<engine::ItemComponent>(*slot.unique_item);
                        if (!ic) continue;
                        if (auto tmpl = items.get(ic->item_id)) {
                            if (tmpl->equip_slot) { any = true; break; }
                        }
                    }
                }
                if (!any) {
                    world_.get_game_log().entry()
                        .text("You have nothing to equip.").log();
                } else {
                    modal_kind_ = engine::ui::InventoryModalKind::EquipChoice;
                }
                return true;
            }
            if (event == Event::Character('T')) {
                // Open unequip modal only if anything is worn.
                auto& registry = world_.get_registry();
                auto player = world_.get_player_entity();
                const auto* equip = registry.try_get<engine::EquipmentComponent>(player);
                if (!equip || equip->slots.empty()) {
                    world_.get_game_log().entry()
                        .text("You aren't wearing anything to take off.").log();
                } else {
                    modal_kind_ = engine::ui::InventoryModalKind::UnequipChoice;
                }
                return true;
            }
        }

        return false;
    });
}

void GameplayScene::open_pickup_choice() {
    // Collect ground items on the player's tile.
    auto& registry = world_.get_registry();
    auto player = world_.get_player_entity();
    const auto* pos = registry.try_get<engine::Position>(player);
    if (!pos) return;

    std::vector<entt::entity> items;
    auto view = registry.view<engine::Position, engine::ItemComponent>();
    for (auto e : view) {
        const auto& p = view.get<engine::Position>(e);
        if (p.x == pos->x && p.y == pos->y) {
            items.push_back(e);
        }
    }

    if (items.empty()) {
        world_.get_game_log().entry().text("There is nothing here to pick up.").log();
        return;
    }
    if (items.size() == 1) {
        world_.apply_player_action(
            std::make_unique<engine::PickupAction>(player, items.front()));
        return;
    }
    pickup_choices_ = std::move(items);
    modal_kind_ = engine::ui::InventoryModalKind::PickupChoice;
}

bool GameplayScene::handle_modal_event(const ftxui::Event& event) {
    if (event == Event::Escape) {
        modal_kind_ = engine::ui::InventoryModalKind::None;
        pickup_choices_.clear();
        pending_equip_letter_ = 0;
        return true;
    }

    // For the inspect modal, only Esc closes; any other key passes through
    // (but we still swallow it to avoid surprising movement under the modal).
    if (modal_kind_ == engine::ui::InventoryModalKind::Inspect) {
        return true;
    }

    if (!event.is_character()) return true;
    std::string ch = event.character();
    if (ch.size() != 1) return true;
    char ch0 = ch[0];

    auto player = world_.get_player_entity();

    // RingSlotChoice consumes digit keys '1'/'2' instead of letters.
    if (modal_kind_ == engine::ui::InventoryModalKind::RingSlotChoice) {
        if (pending_equip_letter_ == 0) {
            modal_kind_ = engine::ui::InventoryModalKind::None;
            return true;
        }
        std::optional<engine::EquipmentSlot> choice;
        if (ch0 == '1') choice = engine::EquipmentSlot::RING_1;
        else if (ch0 == '2') choice = engine::EquipmentSlot::RING_2;
        if (!choice) return true;
        char letter = pending_equip_letter_;
        pending_equip_letter_ = 0;
        modal_kind_ = engine::ui::InventoryModalKind::None;
        world_.apply_player_action(
            std::make_unique<engine::EquipAction>(player, letter, *choice));
        return true;
    }

    char letter = ch0;
    if (letter < 'a' || letter > 'z') return true;

    if (modal_kind_ == engine::ui::InventoryModalKind::DropChoice) {
        // Verify the slot exists before dispatching, so an unknown letter is
        // a no-op rather than a wasted turn.
        auto& registry = world_.get_registry();
        const auto* inv = registry.try_get<engine::InventoryComponent>(player);
        if (!inv) {
            modal_kind_ = engine::ui::InventoryModalKind::None;
            return true;
        }
        auto it = std::ranges::find_if(inv->slots,
            [letter](const engine::InventorySlot& s) { return s.letter == letter; });
        if (it == inv->slots.end()) {
            return true;  // ignore stray letters
        }
        modal_kind_ = engine::ui::InventoryModalKind::None;
        world_.apply_player_action(std::make_unique<engine::DropAction>(player, letter));
        return true;
    }

    if (modal_kind_ == engine::ui::InventoryModalKind::PickupChoice) {
        auto idx = static_cast<std::size_t>(letter - 'a');
        if (idx >= pickup_choices_.size()) {
            return true;
        }
        entt::entity chosen = pickup_choices_[idx];
        modal_kind_ = engine::ui::InventoryModalKind::None;
        pickup_choices_.clear();
        world_.apply_player_action(std::make_unique<engine::PickupAction>(player, chosen));
        return true;
    }

    if (modal_kind_ == engine::ui::InventoryModalKind::EquipChoice) {
        // Verify the slot exists and the item is equippable before
        // dispatching. If it is a ring and both ring slots are full, pivot
        // to the RingSlotChoice modal instead of queueing the action.
        auto& registry = world_.get_registry();
        const auto* inv = registry.try_get<engine::InventoryComponent>(player);
        const auto& items = world_.get_data().items;
        if (!inv) {
            modal_kind_ = engine::ui::InventoryModalKind::None;
            return true;
        }
        auto it = std::ranges::find_if(inv->slots,
            [letter](const engine::InventorySlot& s) { return s.letter == letter; });
        if (it == inv->slots.end()) return true;
        const auto item = it->unique_item;
        if (!item) return true;
        const auto* ic = registry.try_get<engine::ItemComponent>(*item);
        if (!ic) return true;
        auto tmpl = items.get(ic->item_id);
        if (!tmpl || !tmpl->equip_slot) return true;

        if (*tmpl->equip_slot == engine::ItemSlotKind::RING) {
            const auto* equip = registry.try_get<engine::EquipmentComponent>(player);
            const bool r1 = equip && equip->slots.contains(engine::EquipmentSlot::RING_1);
            const bool r2 = equip && equip->slots.contains(engine::EquipmentSlot::RING_2);
            if (r1 && r2) {
                pending_equip_letter_ = letter;
                modal_kind_ = engine::ui::InventoryModalKind::RingSlotChoice;
                return true;
            }
        }

        modal_kind_ = engine::ui::InventoryModalKind::None;
        world_.apply_player_action(std::make_unique<engine::EquipAction>(player, letter));
        return true;
    }

    if (modal_kind_ == engine::ui::InventoryModalKind::UnequipChoice) {
        auto slot = engine::ui::unequip_letter_to_slot(world_, letter);
        if (!slot) return true;  // ignore stray letters
        modal_kind_ = engine::ui::InventoryModalKind::None;
        world_.apply_player_action(std::make_unique<engine::UnequipAction>(player, *slot));
        return true;
    }

    return true;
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
