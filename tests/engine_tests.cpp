#include <engine/action.h>
#include <engine/builders/town_builder.h>
#include <engine/engine.h>
#include <engine/ui/inventory_panel.h>
#include <engine/world.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <cstddef>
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
#include <variant>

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
    engine::GameData data;
    auto& items = data.items;
    items.register_item("sword", make_item("sword", engine::ItemSlotKind::MAIN_HAND));
    items.register_item("shield", make_item("shield", engine::ItemSlotKind::OFF_HAND));
    items.register_item("greatsword", make_item("greatsword", engine::ItemSlotKind::MAIN_HAND, true));

    engine::World world(data, engine::MapBuilderState(10, 10), 1);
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

engine::Mob make_mob(const std::string& name) {
    engine::Mob mob;
    mob.name = name;
    mob.glyph = "m";
    mob.max_hp = 1;
    return mob;
}

void map_entities() {
    engine::GameData data;
    data.mobs.register_item("rat", make_mob("Rat"));
    engine::Prop door;
    door.name = "Door";
    door.glyph = "+";
    door.blocks_movement = true;
    door.open_glyph = "'";
    data.props.register_item("door", door);

    engine::MapBuilderState map(10, 8);
    map.name = "Cellar";
    map.player_start_position = {2, 3};
    map.entity_spawns = {{.position = {4, 4}, .type = "door"},
                         {.position = {5, 5}, .type = "rat"},
                         {.position = {6, 6}, .type = "missing"}};
    engine::World world(data, map, 1);
    const auto& registry = world.get_registry();

    check(world.get_map_name() == "Cellar", "map name is kept");
    check(world.get_width() == 10 && world.get_height() == 8, "map size is kept");
    const auto start = world.get_player_position();
    check(start.x == 2 && start.y == 3, "player is at the start position");

    const auto doors = world.entities_at(4, 4);
    check(doors.size() == 1 && registry.all_of<engine::Door, engine::BlocksMovement>(doors.front()),
          "door is spawned");
    const auto rats = world.entities_at(5, 5);
    check(rats.size() == 1 &&
              registry.all_of<engine::StatsComponent, engine::FactionComponent, engine::ActionCooldown>(rats.front()),
          "mob is spawned");
    check(world.entities_at(6, 6).empty(), "unknown spawn is skipped");
    check(world.spawn_mob("door", {1, 1}) == entt::null, "a prop is not a mob");
    check(world.spawn_prop("rat", {1, 1}) == entt::null, "a mob is not a prop");
}

void tile_occupancy() {
    engine::GameData data;
    data.mobs.register_item("rat", make_mob("Rat"));
    data.items.register_item("sword", make_item("sword", engine::ItemSlotKind::MAIN_HAND));
    engine::Prop door;
    door.glyph = "+";
    door.blocks_movement = true;
    door.open_glyph = "'";
    data.props.register_item("door", door);

    engine::Terrain floor;
    floor.passable = true;
    engine::World world(data, engine::MapBuilderState(10, 10), 1);
    world.fill_rect(0, 0, 10, 10, floor);
    auto& registry = world.get_registry();
    const auto player = world.get_player_entity();

    // A mob must not be able to step onto the player.
    check(world.blocker_at(0, 0) == player, "the player blocks their tile");
    check(!world.is_passable(0, 0), "the player's tile is not passable");
    const auto rat = world.spawn_mob("rat", {1, 0});
    world.queue_action(std::make_unique<engine::MoveAction>(rat, -1, 0));
    world.process_next_action();
    check(world.blocker_at(1, 0) == rat, "the mob stays off the player's tile");

    world.queue_action(std::make_unique<engine::MoveAction>(rat, 1, 0));
    world.process_next_action();
    check(world.entities_at(1, 0).empty() && world.blocker_at(2, 0) == rat, "a move changes the tile");

    const auto sword = world.spawn_ground_item("sword", 2, 0);
    check(world.entities_at(2, 0).size() == 2, "a tile can hold a mob and an item");
    world.move_entity(sword, 5, 5);
    check(world.blocker_at(5, 5) == entt::null && world.is_passable(5, 5), "items do not block");

    // Bump a door open, then close it only once its tile is clear.
    const auto door_entity = world.spawn_prop("door", {0, 1});
    const auto run = [&](std::unique_ptr<engine::Action> action) {
        world.queue_action(std::move(action));
        while (world.has_queued_actions()) world.process_next_action();
    };
    run(std::make_unique<engine::MoveAction>(player, 0, 1));
    check(world.blocker_at(0, 0) == player && world.is_passable(0, 1), "a bump opens the door");
    world.move_entity(sword, 0, 1);
    run(std::make_unique<engine::CloseDoorAction>(player, 0, 1));
    check(registry.get<engine::Door>(door_entity).is_open, "an item keeps the door open");
    world.move_entity(sword, 5, 5);
    run(std::make_unique<engine::CloseDoorAction>(player, 0, 1));
    check(world.blocker_at(0, 1) == door_entity, "a clear door closes");
}

void create_item() {
    engine::GameData data;
    data.items.register_item("sword", make_item("sword", engine::ItemSlotKind::MAIN_HAND));
    engine::Item gold;
    gold.name = "Gold";
    gold.glyph = "$";
    gold.is_stackable = true;
    data.items.register_item("gold", gold);
    engine::World world(data, engine::MapBuilderState(10, 10), 1);
    const auto& registry = world.get_registry();

    const auto sword = world.create_item("sword");
    check(registry.all_of<engine::Renderable, engine::NameComponent, engine::ItemComponent>(sword),
          "item has its display and item components");
    check(!registry.any_of<engine::Position, engine::Carried>(sword), "new item is nowhere");
    check(world.create_item("missing") == entt::null, "unknown item is not created");

    const auto count_at = [&](std::string_view id, int count) {
        const auto e = world.spawn_ground_item(id, 1, 1, count);
        return registry.get<engine::ItemComponent>(e).count;
    };
    check(count_at("gold", 5) == 5, "stack keeps its count");
    check(count_at("sword", 5) == 1, "non-stackable item has a count of 1");
    check(world.spawn_ground_item("missing", 1, 1) == entt::null, "unknown ground item is not created");
}

void player_setup() {
    engine::Engine game;
    game.load_data_files(RGLIKE_DATA_DIR);
    const auto& data = game.get_data();
    engine::World world(data, engine::MapBuilderState(10, 10), 1);
    world.setup_player({.name = "Test", .race_id = "dwarf", .class_id = "warrior"});
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();

    const auto& stats = registry.get<engine::StatsComponent>(player);
    check(stats.get_stat(engine::CoreStat::STRENGTH) == 17, "race and class bonuses are applied");
    check(stats.growth_pattern_id == "warrior_growth", "class growth pattern is used");

    const auto cls = data.classes.get("warrior");
    const auto& equip = registry.get<engine::EquipmentComponent>(player);
    check(cls && equip.slots.size() == cls->starting_equipment.size(), "all starting gear is worn");
    for (const auto& [slot, item] : equip.slots) {
        const auto* carried = registry.try_get<engine::Carried>(item);
        const auto* equipped = registry.try_get<engine::Equipped>(item);
        check(carried && carried->owner == player, "worn gear is carried by the player");
        check(equipped && equipped->owner == player && equipped->slot == slot, "worn gear knows its slot");
    }
    check(registry.get<engine::InventoryComponent>(player).slots.size() == 1, "bag has the starting items");
}

void level_up_in_combat() {
    engine::GameData data;
    data.mobs.register_item("rat", make_mob("Rat"));
    engine::StatGrowthPattern growth;
    growth.growth_rates[engine::CoreStat::STRENGTH] = 1.0F;
    data.growth.register_item("strong", growth);
    engine::CharacterClass cls;
    cls.growth_pattern_id = "strong";
    data.classes.register_item("fighter", cls);

    engine::World world(data, engine::MapBuilderState(10, 10), 1);
    world.setup_player({.class_id = "fighter"});
    const auto player = world.get_player_entity();
    auto& stats = world.get_registry().get<engine::StatsComponent>(player);
    stats.experience = stats.experience_to_next_level - 1;

    const auto rat = world.spawn_mob("rat", {1, 0});
    world.apply_player_action(std::make_unique<engine::AttackAction>(player, rat));
    check(!world.get_registry().valid(rat), "rat is dead");
    check(stats.level == 2, "the kill levels the player up without a scene");
    check(stats.get_stat(engine::CoreStat::STRENGTH) > 10, "growth pattern is applied");

    // 150 XP to reach level 3, then 225 to reach level 4.
    stats.experience = 0;
    world.award_experience(player, 380);
    check(stats.level == 4, "one award can give several levels");
    check(stats.experience == 5, "left-over experience is kept");
}

// The expected values replay the rolls in enum order. Another order gives
// different increases for the same seed.
void level_up_roll_order() {
    engine::StatGrowthPattern growth;
    // Set in reverse, so that insertion order can't pass for enum order.
    for (std::size_t i = engine::CORE_STATS.size(); i-- > 0;) {
        growth.growth_rates[engine::CORE_STATS[i].stat] = 0.5F;
    }

    for (std::uint32_t seed = 0; seed < 20; ++seed) {
        engine::Stats stats;
        engine::WELL512 rng(seed);
        const auto increases = growth.apply_level_up(stats, rng);

        engine::WELL512 replay(seed);
        for (const auto& info : engine::CORE_STATS) {
            const int expected = replay.uniform() < 0.5 ? replay.range(1, 3) : 0;
            check(increases[info.stat] == expected, std::string(info.key) + " rolls in enum order");
            check(stats.get_stat(info.stat) == 10 + expected, std::string(info.key) + " gets its increase");
        }
    }
}

// Every kind of stat table must read all the stats.
void lua_stat_tables() {
    namespace fs = std::filesystem;
    std::string stats;
    std::string rates;
    int value = 20;
    for (const auto& info : engine::CORE_STATS) {
        stats += std::string(info.key) + " = " + std::to_string(value) + ", ";
        rates += std::string(info.key) + " = " + std::to_string(value) + " / 64, ";
        ++value;
    }

    const fs::path dir = "test_stat_data";
    fs::remove_all(dir);
    fs::create_directory(dir);
    std::ofstream(dir / "stats.lua")
        << "Engine.CreateMob({ id = 'x', name = 'X', glyph = 'x', fg_color = {1, 1, 1}, vision_range = 1, stats = { "
        << stats << "} })\n"
        << "Engine.CreateMob({ id = 'partial', name = 'X', glyph = 'x', fg_color = {1, 1, 1}, vision_range = 1, "
        << "stats = { strength = 150 } })\n"
        << "Engine.CreateItem({ id = 'x', glyph = 'x', fg_color = {1, 1, 1}, stat_bonuses = { " << stats << "} })\n"
        << "Engine.CreateRace({ id = 'x', name = 'X', stat_modifiers = { " << stats << "} })\n"
        << "Engine.CreateClass({ id = 'x', name = 'X', starting_stats = { " << stats << "} })\n"
        << "Engine.CreateGrowthPattern({ id = 'x', name = 'X', growth_rates = { " << rates << "} })\n";
    engine::Engine game;
    game.load_data_files(dir.string());
    fs::remove_all(dir);

    const auto& data = game.get_data();
    const auto mob = data.mobs.get("x");
    const auto partial = data.mobs.get("partial");
    const auto item = data.items.get("x");
    const auto race = data.races.get("x");
    const auto cls = data.classes.get("x");
    const auto growth = data.growth.get("x");
    if (!mob || !mob->base_stats || !partial || !partial->base_stats || !item || !race || !cls || !growth) {
        check(false, "stat data is loaded");
        return;
    }
    value = 20;
    for (const auto& info : engine::CORE_STATS) {
        const std::string key = info.key;
        check(mob->base_stats->get_stat(info.stat) == value, "mob reads " + key);
        check(item->stat_bonuses[info.stat] == value, "item reads " + key);
        check(race->stat_modifiers[info.stat] == value, "race reads " + key);
        check(cls->starting_stats[info.stat] == value, "class reads " + key);
        check(growth->growth_rates[info.stat] == static_cast<float>(value) / 64.0F, "growth pattern reads " + key);
        ++value;
    }
    check(partial->base_stats->get_stat(engine::CoreStat::STRENGTH) == 100, "mob stat is clamped");
    check(partial->base_stats->get_stat(engine::CoreStat::DEXTERITY) == 10, "missing mob stat keeps the baseline");
    check(partial->base_stats->get_max_resource(engine::ResourcePool::HEALTH) == 300, "mob health follows its stats");
}

void inventory_modals() {
    namespace ui = engine::ui;
    using ActionPtr = std::unique_ptr<engine::Action>;
    using ModalPtr = std::unique_ptr<ui::Modal>;

    engine::GameData data;
    data.items.register_item("ring", make_item("ring", engine::ItemSlotKind::RING));
    engine::Item gem;
    gem.id = "gem";
    gem.name = "gem";
    data.items.register_item("gem", gem);
    engine::World world(data, engine::MapBuilderState(10, 10), 1);
    auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    auto& inv = registry.emplace<engine::InventoryComponent>(player);
    auto& equip = registry.emplace<engine::EquipmentComponent>(player);

    // Each step returns the modal it opens, or null if the result is another kind.
    const auto opened = [](ui::ModalResult result) {
        auto* modal = std::get_if<ModalPtr>(&result);
        return modal ? std::move(*modal) : ModalPtr{};
    };
    const auto press = [&](ui::Modal& modal, char key) {
        return modal.on_event(world, ftxui::Event::Character(key));
    };
    const auto run = [&](ui::ModalResult result) {
        auto* action = std::get_if<ActionPtr>(&result);
        check(action != nullptr, "the key runs an action");
        if (action) world.apply_player_action(std::move(*action));
    };
    const auto stays_open = [&](ui::Modal& modal, char key) {
        return std::holds_alternative<ui::StayOpen>(press(modal, key));
    };

    // Nothing to act on.
    check(std::holds_alternative<ui::Close>(ui::open_drop(world)), "an empty bag has nothing to drop");
    check(std::holds_alternative<ui::Close>(ui::open_pickup(world)), "a bare tile has nothing to pick up");
    check(std::holds_alternative<ui::Close>(ui::open_unequip(world)), "nothing is worn");
    world.give_item_to(player, "gem");
    check(std::holds_alternative<ui::Close>(ui::open_equip(world)), "a gem can't be equipped");

    // One item is picked up at once; several need a choice.
    const auto pos = world.get_player_position();
    world.spawn_ground_item("ring", pos.x, pos.y);
    run(ui::open_pickup(world));
    check(inv.slots.size() == 2, "a lone item is picked up without a modal");
    world.spawn_ground_item("ring", pos.x, pos.y);
    world.spawn_ground_item("ring", pos.x, pos.y);
    const auto pickup = opened(ui::open_pickup(world));
    if (!pickup) {
        check(false, "several items open the pickup modal");
        return;
    }
    check(stays_open(*pickup, 'c'), "an unknown pickup letter is ignored");
    run(press(*pickup, 'b'));
    run(ui::open_pickup(world));
    check(inv.slots.size() == 4, "all rings are in the bag");

    // The gem is a, the rings are b, c and d. The third ring needs a slot.
    for (const char letter : {'b', 'c'}) {
        const auto modal = opened(ui::open_equip(world));
        if (!modal) {
            check(false, "the equip modal opens");
            return;
        }
        check(stays_open(*modal, 'a'), "an item that can't be equipped is ignored");
        run(press(*modal, letter));
    }
    check(equip.slots.size() == 2, "both ring slots are full");
    const auto third = inv.slots.back().unique_item;
    const auto equip_modal = opened(ui::open_equip(world));
    if (!equip_modal) {
        check(false, "the equip modal opens");
        return;
    }
    const auto ring_modal = opened(press(*equip_modal, 'd'));
    if (!ring_modal) {
        check(false, "a third ring opens the ring slot modal");
        return;
    }
    check(stays_open(*ring_modal, '3'), "an unknown ring slot is ignored");
    run(press(*ring_modal, '2'));
    check(equip.slots.at(engine::EquipmentSlot::RING_2) == third, "the chosen ring slot is replaced");

    const auto unequip = opened(ui::open_unequip(world));
    if (!unequip) {
        check(false, "the unequip modal opens");
        return;
    }
    check(stays_open(*unequip, 'c'), "an unknown unequip letter is ignored");
    run(press(*unequip, 'b'));
    check(!equip.slots.contains(engine::EquipmentSlot::RING_2), "unequip letters follow the worn slots");

    const auto drop = opened(ui::open_drop(world));
    if (!drop) {
        check(false, "the drop modal opens");
        return;
    }
    check(stays_open(*drop, 'z'), "an unknown drop letter is ignored");
    run(press(*drop, 'a'));
    check(std::ranges::none_of(inv.slots, [](const auto& s) { return s.letter == 'a'; }), "the gem is dropped");

    const auto inventory = opened(ui::open_inventory());
    check(inventory && stays_open(*inventory, 'a'), "the inventory ignores letters");
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "";
    try {
        if (name == "equip_with_full_bag") equip_with_full_bag();
        else if (name == "town_start_position") town_start_position();
        else if (name == "item_references") item_references();
        else if (name == "logger_has_no_console") logger_has_no_console();
        else if (name == "map_entities") map_entities();
        else if (name == "tile_occupancy") tile_occupancy();
        else if (name == "create_item") create_item();
        else if (name == "player_setup") player_setup();
        else if (name == "level_up_in_combat") level_up_in_combat();
        else if (name == "level_up_roll_order") level_up_roll_order();
        else if (name == "lua_stat_tables") lua_stat_tables();
        else if (name == "inventory_modals") inventory_modals();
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
