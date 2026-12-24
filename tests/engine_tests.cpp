#include <engine/action.h>
#include <engine/builders/town_builder.h>
#include <engine/engine.h>
#include <engine/world.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (condition) return;
    std::fprintf(stderr, "FAILED: %s\n", message.c_str());
    ++failures;
}

engine::Item make_item(const std::string& id, engine::ItemSlotKind kind, bool two_handed = false) {
    engine::Item item;
    item.id = id;
    item.name = id;
    item.glyph = "/";
    item.equip_slot = kind;
    item.two_handed = two_handed;
    return item;
}

// Every slot must have its own letter in a..z, or the player can't select it.
void check_letters(const engine::InventoryComponent& inv) {
    std::set<char> letters;
    for (const auto& slot : inv.slots) {
        check(slot.letter >= 'a' && slot.letter <= 'z', "bag letter is in a..z");
        check(letters.insert(slot.letter).second, "bag letter is unique");
    }
}

void equip_with_full_bag() {
    engine::ItemRegistry items;
    items.register_item("sword", make_item("sword", engine::ItemSlotKind::MAIN_HAND));
    items.register_item("shield", make_item("shield", engine::ItemSlotKind::OFF_HAND));
    items.register_item("greatsword", make_item("greatsword", engine::ItemSlotKind::MAIN_HAND, true));

    engine::World world(10, 10, "test");
    world.set_item_registry(&items);
    auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    auto& inv = registry.emplace<engine::InventoryComponent>(player);
    auto& equip = registry.emplace<engine::EquipmentComponent>(player);

    const auto fill_bag = [&](const std::string& id) {
        while (inv.slots.size() < engine::InventoryComponent::MAX_SLOTS) {
            if (!world.give_item_to(player, id)) break;
        }
        check(inv.slots.size() == engine::InventoryComponent::MAX_SLOTS, "bag is full");
    };

    // Swap a one-handed weapon with a full bag.
    world.give_item_to(player, "sword");
    world.apply_player_action(std::make_unique<engine::EquipAction>(player, 'a'));
    const auto old_sword = equip.slots.at(engine::EquipmentSlot::MAIN_HAND);
    fill_bag("sword");
    const auto chosen = std::ranges::find(inv.slots, 'm', &engine::InventorySlot::letter);
    if (chosen == inv.slots.end()) {
        check(false, "slot m exists");
        return;
    }
    const auto new_sword = chosen->unique_item;
    world.apply_player_action(std::make_unique<engine::EquipAction>(player, 'm'));
    check(equip.slots.at(engine::EquipmentSlot::MAIN_HAND) == new_sword, "chosen sword is worn");
    check(inv.slots.size() == engine::InventoryComponent::MAX_SLOTS, "swap keeps the bag full");
    check(std::ranges::any_of(inv.slots, [&](const auto& s) { return s.unique_item == old_sword; }),
          "old sword is back in the bag");
    check_letters(inv);

    // A two-handed weapon that would evict two items must be refused, with
    // nothing changed.
    inv.slots.clear();
    world.give_item_to(player, "shield");
    world.apply_player_action(std::make_unique<engine::EquipAction>(player, 'a'));
    fill_bag("greatsword");
    world.apply_player_action(std::make_unique<engine::EquipAction>(player, 'a'));
    check(equip.slots.at(engine::EquipmentSlot::MAIN_HAND) == new_sword, "refused swap keeps the sword");
    check(equip.slots.contains(engine::EquipmentSlot::OFF_HAND), "refused swap keeps the shield");
    check(inv.slots.size() == engine::InventoryComponent::MAX_SLOTS, "refused swap keeps the bag");
    check_letters(inv);

    // With room for the extra item, both are evicted.
    inv.slots.pop_back();
    world.apply_player_action(std::make_unique<engine::EquipAction>(player, 'a'));
    check(!equip.slots.contains(engine::EquipmentSlot::OFF_HAND), "two-hander evicts the shield");
    check(inv.slots.size() == engine::InventoryComponent::MAX_SLOTS, "both evicted items are in the bag");
    check_letters(inv);
}

void town_start_position() {
    const auto color = ftxui::Color::Default;
    const engine::TownBuilder builder(
        engine::Terrain("#", color, color, color, false, true),
        engine::Terrain(".", color, color, color, true),
        engine::Terrain("~", color, color, color, false),
        engine::Terrain("\"", color, color, color, true));

    std::set<std::size_t> layouts;
    for (std::uint32_t seed = 0; seed < 3000; ++seed) {
        engine::WELL512 rng(seed);
        const auto state = builder.build(100, 50, rng);
        const auto start = state.player_start_position;
        const auto terrain = state.get(start.x, start.y);
        const auto label = "seed " + std::to_string(seed);

        check(terrain && terrain->passable, label + ": start is passable");
        check(std::ranges::none_of(state.entity_spawns, [&](const auto& s) {
                  return s.position.x == start.x && s.position.y == start.y;
              }), label + ": start is unoccupied");
        check(std::ranges::none_of(state.rooms, [&](const engine::Rect& r) {
                  return start.x >= r.x && start.x < r.x + r.w && start.y >= r.y && start.y < r.y + r.h;
              }), label + ": start is outside buildings");

        std::string glyphs;
        for (const auto& tile : state.tiles) glyphs += tile.glyph;
        layouts.insert(std::hash<std::string>{}(glyphs));
    }
    check(layouts.size() > 2900, "different seeds give different towns");
}

// Load the shipped data plus one extra script and report whether it is accepted.
bool loads_with(const std::string& extra_script) {
    namespace fs = std::filesystem;
    const fs::path dir = "test_data";
    fs::remove_all(dir);
    fs::copy(RGLIKE_DATA_DIR, dir, fs::copy_options::recursive);
    std::ofstream(dir / "extra.lua") << extra_script;

    engine::Engine game;
    game.load_data_files(dir.string());
    fs::remove_all(dir);
    return game.loaded();
}

std::string class_with(const std::string& loadout) {
    return "Engine.CreateClass({ id = 'x', name = 'X', starting_loadout = { " + loadout + " } })";
}

std::string mob_with_drop(const std::string& item_id) {
    return "Engine.CreateMob({ id = 'x', name = 'X', glyph = 'x', fg_color = {1, 1, 1}, vision_range = 1, "
           "max_hp = 1, defense = 0, power = 0, drops = { { id = '" + item_id + "' } } })";
}

void item_references() {
    check(loads_with(""), "shipped data is valid");
    check(loads_with(mob_with_drop("gold")), "known drop is accepted");
    check(!loads_with(mob_with_drop("glod")), "misspelled drop is rejected");
    check(loads_with(class_with("main_hand = 'dagger', inventory = { 'gold' }")), "valid loadout is accepted");
    check(!loads_with(class_with("main_hand = 'dager'")), "misspelled equipment is rejected");
    check(!loads_with(class_with("head = 'dagger'")), "equipment in the wrong slot is rejected");
    check(!loads_with(class_with("head = 'gold'")), "unwearable equipment is rejected");
    check(!loads_with(class_with("inventory = { 'glod' }")), "misspelled bag item is rejected");
}

void logger_has_no_console() {
    engine::Engine game;
    for (const auto& sink : game.get_logger()->sinks()) {
        check(std::dynamic_pointer_cast<spdlog::sinks::basic_file_sink_mt>(sink) != nullptr,
              "logger only writes to files");
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "";
    try {
        if (name == "equip_with_full_bag") equip_with_full_bag();
        else if (name == "town_start_position") town_start_position();
        else if (name == "item_references") item_references();
        else if (name == "logger_has_no_console") logger_has_no_console();
        else check(false, "unknown test '" + std::string(name) + "'");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: unexpected exception: %s\n", e.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "FAILED: unknown exception\n");
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
