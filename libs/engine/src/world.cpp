#include <engine/world.h>
#include <engine/systems.h>
#include <engine/ai.h>
#include <engine/action.h>
#include <engine/constants.h>

#include <spdlog/spdlog.h>
#include <utility>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace engine {

namespace {

// Items, mobs and props share the same display fields.
template <typename Template>
Renderable make_renderable(const Template& tmpl) {
    return {tmpl.glyph, tmpl.fg_color, tmpl.bg_color, tmpl.bold, tmpl.render_order};
}

} // namespace

World::World(const GameData& data, const MapBuilderState& map, uint32_t seed)
    : data_(data), map_entity_(registry_.create()), player_entity_(registry_.create()),
      camera_entity_(registry_.create()), rng_(seed) {
    auto& map_component = registry_.emplace<MapComponent>(map_entity_, map.width, map.height, map.depth, map.name);
    map_component.map = map.finalize();

    // Create player entity with Position, Player, Renderable, Vision, and ActionCooldown components
    registry_.emplace<Position>(player_entity_, map.player_start_position.x, map.player_start_position.y);
    registry_.emplace<Player>(player_entity_);
    registry_.emplace<Renderable>(player_entity_, "@", ftxui::Color::Yellow, ftxui::Color::Default, true, constants::RENDER_ORDER_PLAYER);
    registry_.emplace<VisionComponent>(player_entity_, constants::DEFAULT_VISION_RANGE);
    registry_.emplace<ActionCooldown>(player_entity_, 0);  // Player starts ready to act

    registry_.emplace<Camera>(camera_entity_, 0, 0);

    for (const auto& spawn : map.entity_spawns) {
        const auto entity = data_.props.has(spawn.type) ? spawn_prop(spawn.type, spawn.position)
                                                        : spawn_mob(spawn.type, spawn.position);
        if (entity == entt::null) {
            spdlog::warn("Map '{}': no prop or mob is named '{}'", map.name, spawn.type);
        }
    }
}

int World::get_width() const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    return map_comp ? map_comp->map.width : 0;
}

int World::get_height() const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    return map_comp ? map_comp->map.height : 0;
}

std::string World::get_map_name() const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    return map_comp ? map_comp->name : "";
}

Position World::get_player_position() const {
    const auto* pos = registry_.try_get<Position>(player_entity_);
    return pos ? *pos : Position{.x = 0, .y = 0};
}

void World::apply_player_action(std::unique_ptr<Action> action) {
    if (player_dead_) return;

    queue_action(std::move(action));

    // Drain the player's action and any alternatives it queues (bump-door,
    // bump-attack).
    while (has_queued_actions()) {
        process_next_action();
    }

    // Now run the AI tick loop. Each iteration:
    //   - Snapshot non-player actors with cooldown 0, then let each one act.
    //     We snapshot first because combat may destroy entities and the
    //     iterator can't survive that.
    //   - If the player became ready, break.
    //   - If nothing acted this iteration, advance time so the next ready
    //     actor surfaces. The safety net break protects against an empty
    //     world (no cooldowns at all).
    while (!player_dead_) {
        std::vector<entt::entity> ready;
        auto view = registry_.view<ActionCooldown>(entt::exclude<Player>);
        for (auto e : view) {
            if (view.get<ActionCooldown>(e).cooldown == 0) {
                ready.push_back(e);
            }
        }

        bool any_acted = false;
        for (auto e : ready) {
            if (!registry_.valid(e)) continue;  // Destroyed earlier this round.
            systems::ai_take_turn(*this, e, rng_);
            while (has_queued_actions()) {
                process_next_action();
            }
            any_acted = true;
            if (player_dead_) break;
        }

        if (auto* pc = registry_.try_get<ActionCooldown>(player_entity_); pc && pc->cooldown == 0) {
            break;
        }

        if (!any_acted && !systems::advance_time(registry_)) break;
    }
}

std::optional<Terrain> World::get_terrain(int x, int y) const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    if (!map_comp) return std::nullopt;
    return map_comp->map.get(x, y);
}

bool World::set_terrain(int x, int y, const Terrain& terrain) {
    auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    if (!map_comp) return false;

    auto existing = map_comp->map.get(x, y);
    if (!existing.has_value()) {
        return false;
    }
    map_comp->map.tiles[(y * map_comp->map.width) + x] = terrain;
    return true;
}

bool World::is_passable(int x, int y) const {
    // Check terrain passability
    auto terrain = get_terrain(x, y);
    if (!terrain.has_value() || !terrain->passable) {
        return false;
    }

    // No blocking entity at this position
    auto view = registry_.view<Position, BlocksMovement>();
    return std::ranges::none_of(view, [&](auto entity) {
        const auto& pos = view.get<Position>(entity);
        return pos.x == x && pos.y == y;
    });
}

bool World::is_visible(int x, int y) const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    if (!map_comp) return false;
    return map_comp->map.is_visible(x, y);
}

bool World::is_revealed(int x, int y) const {
    const auto* map_comp = registry_.try_get<MapComponent>(map_entity_);
    if (!map_comp) return false;
    return map_comp->map.is_revealed(x, y);
}

std::vector<entt::entity> World::get_entities_at(int x, int y) const {
    std::vector<entt::entity> result;

    auto view = registry_.view<Position, Renderable>();
    for (auto entity : view) {
        const auto& pos = view.get<Position>(entity);
        if (pos.x == x && pos.y == y) {
            result.push_back(entity);
        }
    }

    // Sort by render_order
    std::ranges::sort(result, [this](entt::entity a, entt::entity b) {
        const auto* render_a = registry_.try_get<Renderable>(a);
        const auto* render_b = registry_.try_get<Renderable>(b);
        int order_a = render_a ? render_a->render_order : 0;
        int order_b = render_b ? render_b->render_order : 0;
        return order_a < order_b;
    });

    return result;
}

void World::fill_rect(int x, int y, int width, int height, const Terrain& terrain) {
    for (int dy = 0; dy < height; ++dy) {
        for (int dx = 0; dx < width; ++dx) {
            set_terrain(x + dx, y + dy, terrain);
        }
    }
}

const MapComponent* World::get_map_component() const {
    return registry_.try_get<MapComponent>(map_entity_);
}

MapComponent* World::get_map_component() {
    return registry_.try_get<MapComponent>(map_entity_);
}

void World::clear_registry() {
    registry_.clear();
    // Recreate essential entities
    map_entity_ = registry_.create();
    player_entity_ = registry_.create();
    camera_entity_ = registry_.create();
}

entt::entity World::spawn_mob(std::string_view id, Vector2 at) {
    const auto tmpl = data_.mobs.get(id);
    if (!tmpl) return entt::null;

    auto e = registry_.create();
    registry_.emplace<Position>(e, at.x, at.y);
    registry_.emplace<Renderable>(e, make_renderable(*tmpl));
    registry_.emplace<NameComponent>(e, tmpl->name);
    if (tmpl->blocks_movement) registry_.emplace<BlocksMovement>(e);
    if (tmpl->blocks_vision) registry_.emplace<BlocksVision>(e);
    if (tmpl->vision_range > 0) registry_.emplace<VisionComponent>(e, tmpl->vision_range);
    registry_.emplace<ActionCooldown>(e, 0);  // Starts ready to act

    // Faction drives AI targeting and bump-attack relationships.
    registry_.emplace<FactionComponent>(e, tmpl->faction_id);

    // Stats: prefer the explicit stats block from Lua; otherwise
    // synthesize from legacy hp/defense/power so old data still works.
    Stats stats;
    if (tmpl->base_stats) {
        stats = *tmpl->base_stats;
        stats.calculate_max_resources();
        stats.refill_resources();
    } else {
        // Legacy conversion. The stat formula HEALTH = CON*10 + STR*2
        // dwarfs legacy max_hp values, so pin max HEALTH to max_hp
        // directly while picking STR/CON to drive the combat formula
        // (dmg = STR - target.CON/2) at roughly the old feel.
        stats.set_stat(CoreStat::STRENGTH, std::max(1, 6 + tmpl->power));
        stats.set_stat(CoreStat::CONSTITUTION, std::max(1, 10 + tmpl->defense));
        stats.set_stat(CoreStat::DEXTERITY, 10);
        stats.max_resources[ResourcePool::HEALTH] = tmpl->max_hp;
        stats.current_resources[ResourcePool::HEALTH] = tmpl->max_hp;
    }
    registry_.emplace<StatsComponent>(e, std::move(stats));

    // Copy the drop table onto the entity so the death handler can
    // look it up without walking back to the template.
    if (!tmpl->drops.empty()) {
        registry_.emplace<DropsComponent>(e, DropsComponent{tmpl->drops});
    }
    return e;
}

entt::entity World::spawn_prop(std::string_view id, Vector2 at) {
    const auto tmpl = data_.props.get(id);
    if (!tmpl) return entt::null;

    auto e = registry_.create();
    registry_.emplace<Position>(e, at.x, at.y);
    registry_.emplace<Renderable>(e, make_renderable(*tmpl));
    registry_.emplace<NameComponent>(e, tmpl->name);
    if (tmpl->blocks_movement) registry_.emplace<BlocksMovement>(e);
    if (tmpl->blocks_vision) registry_.emplace<BlocksVision>(e);

    // Openable prop -> attach Door for the toggle action to act on.
    if (tmpl->open_glyph) registry_.emplace<Door>(e, tmpl->glyph, *tmpl->open_glyph);
    return e;
}

entt::entity World::create_item(std::string_view id) {
    const auto tmpl = data_.items.get(id);
    if (!tmpl) return entt::null;

    auto e = registry_.create();
    registry_.emplace<Renderable>(e, make_renderable(*tmpl));
    registry_.emplace<NameComponent>(e, tmpl->name);
    registry_.emplace<ItemComponent>(e, ItemComponent{
        .item_id = std::string(id), .is_stackable = tmpl->is_stackable, .count = 1});
    return e;
}

void World::setup_player(const CharacterCreationData& character) {
    // Either may be missing; build_initial_stats tolerates nulls.
    const auto race = data_.races.get(character.race_id);
    const auto cls = data_.classes.get(character.class_id);

    registry_.emplace<StatsComponent>(player_entity_,
                                      build_initial_stats(character, race ? &*race : nullptr, cls ? &*cls : nullptr),
                                      cls ? cls->growth_pattern_id : std::string{});
    registry_.emplace<FactionComponent>(player_entity_, "player");
    // "You" reads naturally in combat log messages.
    registry_.emplace<NameComponent>(player_entity_, "You");
    registry_.emplace<InventoryComponent>(player_entity_);
    auto& equip = registry_.emplace<EquipmentComponent>(player_entity_);
    if (!cls) return;

    // Engine::validate_item_references has already rejected unknown ids and
    // items that don't fit the configured slot.
    for (const auto& [slot, item_id] : cls->starting_equipment) {
        const auto e = create_item(item_id);
        if (e == entt::null) {
            spdlog::warn("Starting loadout: unknown item id '{}' for slot {}", item_id, to_string(slot));
            continue;
        }
        registry_.emplace<Carried>(e, Carried{player_entity_});
        registry_.emplace<Equipped>(e, Equipped{.owner = player_entity_, .slot = slot});
        equip.slots[slot] = e;
    }

    // give_item_to handles stackable merging and lettering.
    for (const auto& item_id : cls->starting_inventory) {
        if (!give_item_to(player_entity_, item_id)) {
            spdlog::warn("Starting loadout: failed to give '{}' to player", item_id);
        }
    }
}

void World::award_experience(entt::entity actor, int amount) {
    auto* stats = registry_.try_get<StatsComponent>(actor);
    if (!stats) return;

    const bool is_player = registry_.all_of<Player>(actor);
    const auto pattern = data_.growth.get(stats->growth_pattern_id);

    stats->add_experience(amount);
    while (stats->experience >= stats->experience_to_next_level) {
        stats->level_up();
        std::unordered_map<CoreStat, int> increases;
        if (pattern) increases = pattern->apply_level_up(*stats, rng_);
        if (!is_player) continue;

        game_log_.entry()
            .color(ftxui::Color::YellowLight).bold()
            .text("You reach level " + std::to_string(stats->level) + "!")
            .log();
        for (const auto& [stat, delta] : increases) {
            game_log_.entry().color(ftxui::Color::YellowLight)
                .text("  " + std::string(get_stat_name(stat)) + " +" + std::to_string(delta))
                .log();
        }
    }
}

entt::entity World::spawn_ground_item(std::string_view item_id, int x, int y, int count) {
    const auto e = create_item(item_id);
    if (e == entt::null) return entt::null;

    registry_.emplace<Position>(e, x, y);
    auto& item = registry_.get<ItemComponent>(e);
    if (item.is_stackable) item.count = std::max(count, 1);
    return e;
}

bool World::give_item_to(entt::entity actor, std::string_view item_id, int count) {
    const auto tmpl = data_.items.get(item_id);
    if (!tmpl) return false;
    count = std::max(count, 1);

    auto* inv = registry_.try_get<InventoryComponent>(actor);
    if (!inv) return false;

    // Stackable: merge into an existing same-id slot if one exists.
    if (tmpl->is_stackable) {
        for (auto& slot : inv->slots) {
            if (slot.stack_item_id && *slot.stack_item_id == item_id) {
                slot.count += count;
                return true;
            }
        }
    }

    char letter = allocate_inventory_letter(*inv);
    if (letter == 0) return false;

    InventorySlot new_slot;
    new_slot.letter = letter;
    if (tmpl->is_stackable) {
        new_slot.stack_item_id = std::string(item_id);
        new_slot.count = count;
    } else {
        // Non-stackable: back the slot with an entity that has no Position,
        // so it does not render on the map.
        const auto e = create_item(item_id);
        registry_.emplace<Carried>(e, Carried{actor});
        new_slot.unique_item = e;
        new_slot.count = 1;
    }
    inv->slots.push_back(std::move(new_slot));
    return true;
}

void World::update_systems() {
    // Update field-of-view for entities with vision
    systems::update_viewshed(registry_, map_entity_);

    // Update camera to follow player with deadzone
    systems::update_camera_follow(registry_, player_entity_, camera_entity_, constants::CAMERA_DEADZONE_TILES);

    // Future: Add more systems here (AI, physics, etc.)
}

// Action queue system implementation
void World::queue_action(std::unique_ptr<Action> action) {
    action_queue_.push(std::move(action));
}

bool World::process_next_action() {
    if (action_queue_.empty()) {
        return false;
    }

    auto action = std::move(action_queue_.front());
    action_queue_.pop();

    // Get the entity performing this action
    entt::entity actor = action->get_actor();

    // Execute the action
    ActionResult result = action->execute(*this, action_queue_);

    // Apply cooldown cost if the action succeeded or failed
    if (result.status == ActionResult::Status::Success || result.status == ActionResult::Status::Failure) {
        auto* cooldown = registry_.try_get<ActionCooldown>(actor);
        if (cooldown) {
            cooldown->cooldown += result.cooldown_cost;
        }
        return true;  // Turn was consumed
    }

    // Return true if the turn was consumed
    return false;
}

void World::clear_action_queue() {
    while (!action_queue_.empty()) {
        action_queue_.pop();
    }
}

bool World::has_queued_actions() const {
    return !action_queue_.empty();
}

} // namespace engine
