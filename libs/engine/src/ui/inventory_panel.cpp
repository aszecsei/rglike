#include <engine/ui/inventory_panel.h>
#include <engine/components.h>
#include <engine/equipment.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace engine::ui {
using namespace ftxui;

namespace {

// One row: "<letter> - <glyph> <name> [xN]" with the glyph rendered in its
// template color before the name so the modal is scannable.
Element slot_row(char letter,
                 const std::string& glyph,
                 Color fg,
                 bool bold_glyph,
                 const std::string& name,
                 int count,
                 bool stackable,
                 const std::string& trailing = "") {
    Element glyph_el = text(glyph);
    if (fg != Color::Default) glyph_el |= color(fg);
    if (bold_glyph) glyph_el |= bold;

    std::string suffix;
    if (stackable && count > 1) {
        suffix = " (x" + std::to_string(count) + ")";
    }
    if (!trailing.empty()) suffix += " " + trailing;

    return hbox({
        text(std::string(1, letter)) | bold,
        text(" - "),
        glyph_el,
        text(" "),
        text(name + suffix),
    });
}

// Pull the glyph / color / name fields out of a non-stackable item entity.
struct ItemDisplay {
    std::string name = "item";
    std::string glyph = "?";
    Color fg = Color::Default;
    bool bold_glyph = false;
};
ItemDisplay describe_entity(const entt::registry& registry, entt::entity e) {
    ItemDisplay d;
    if (registry.all_of<NameComponent>(e)) {
        d.name = registry.get<NameComponent>(e).name;
    }
    if (const auto* r = registry.try_get<Renderable>(e)) {
        d.glyph = r->glyph;
        d.fg = r->fg_color;
        d.bold_glyph = r->bold;
    }
    return d;
}

// Sort a copy of an inventory's slots by letter for stable rendering.
std::vector<InventorySlot> sorted_slots(const InventoryComponent& inv) {
    std::vector<InventorySlot> sorted = inv.slots;
    std::ranges::sort(sorted,
              [](const InventorySlot& a, const InventorySlot& b) {
                  return a.letter < b.letter;
              });
    return sorted;
}

// Render one inventory slot. Stackable slots resolve display fields from
// the item registry; non-stackable slots use the entity's components.
Element render_one_slot(const World& world, const InventorySlot& slot) {
    const auto& registry = world.get_registry();
    if (slot.stack_item_id) {
        std::string name = *slot.stack_item_id;
        std::string glyph = "?";
        Color fg = Color::Default;
        bool bold_glyph = false;
        if (auto tmpl = world.get_data().items.get(*slot.stack_item_id)) {
            name = tmpl->name;
            glyph = tmpl->glyph;
            fg = tmpl->fg_color;
            bold_glyph = tmpl->bold;
        }
        return slot_row(slot.letter, glyph, fg, bold_glyph,
                        name, slot.count, /*stackable=*/true);
    }
    if (slot.unique_item && registry.valid(*slot.unique_item)) {
        auto d = describe_entity(registry, *slot.unique_item);
        return slot_row(slot.letter, d.glyph, d.fg, d.bold_glyph,
                        d.name, 1, /*stackable=*/false);
    }
    return text("");
}

// Bag listing: every non-empty slot.
std::vector<Element> render_inventory_rows(const World& world) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* inv = registry.try_get<InventoryComponent>(player);
    if (!inv || inv->slots.empty()) {
        rows.push_back(text("(empty)") | dim | center);
        return rows;
    }
    for (const auto& slot : sorted_slots(*inv)) {
        rows.push_back(render_one_slot(world, slot));
    }
    return rows;
}

// Bag listing filtered to equippable items, for the equip modal.
std::vector<Element> render_equippable_rows(const World& world) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* inv = registry.try_get<InventoryComponent>(player);
    if (!inv || inv->slots.empty()) {
        rows.push_back(text("(no equippable items)") | dim | center);
        return rows;
    }
    bool any = false;
    for (const auto& slot : sorted_slots(*inv)) {
        if (!equip_kind(registry, world.get_data().items, slot)) continue;
        rows.push_back(render_one_slot(world, slot));
        any = true;
    }
    if (!any) rows.push_back(text("(no equippable items)") | dim | center);
    return rows;
}

std::vector<Element> render_pickup_choice_rows(const World& world,
                                                const std::vector<entt::entity>& choices) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    if (choices.empty()) {
        rows.push_back(text("(nothing)") | dim | center);
        return rows;
    }
    char letter = 'a';
    for (entt::entity e : choices) {
        if (!registry.valid(e)) { ++letter; continue; }
        auto d = describe_entity(registry, e);
        int count = 1;
        bool stackable = false;
        if (const auto* ic = registry.try_get<ItemComponent>(e)) {
            count = ic->count;
            stackable = ic->is_stackable;
        }
        rows.push_back(slot_row(letter, d.glyph, d.fg, d.bold_glyph,
                                d.name, count, stackable));
        ++letter;
        if (letter > 'z') break;
    }
    return rows;
}

// Header + occupant for the "Equipped" panel of the inventory modal.
std::vector<Element> render_equipment_rows(const World& world,
                                            bool include_empty) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* equip = registry.try_get<EquipmentComponent>(player);
    if (!equip) {
        if (include_empty) {
            rows.push_back(text("(no equipment slots)") | dim | center);
        }
        return rows;
    }
    for (EquipmentSlot slot : kAllEquipmentSlots) {
        auto it = equip->slots.find(slot);
        if (it == equip->slots.end()) {
            if (include_empty) {
                rows.push_back(hbox({
                    text(std::string(display_name(slot))) | dim,
                    text(": ") | dim,
                    text("(empty)") | dim,
                }));
            }
            continue;
        }
        auto d = describe_entity(registry, it->second);
        Element glyph_el = text(d.glyph);
        if (d.fg != Color::Default) glyph_el |= color(d.fg);
        if (d.bold_glyph) glyph_el |= bold;
        rows.push_back(hbox({
            text(std::string(display_name(slot))) | bold,
            text(": "),
            glyph_el,
            text(" "),
            text(d.name),
        }));
    }
    if (rows.empty() && !include_empty) {
        rows.push_back(text("(nothing equipped)") | dim | center);
    }
    return rows;
}

// Ordered list of (letter, slot, entity) for occupied slots — used by
// the unequip modal to render rows and to translate the picked letter back
// to a slot.
struct UnequipEntry {
    char letter = 0;
    EquipmentSlot slot = EquipmentSlot::MAIN_HAND;
    entt::entity entity = entt::null;
};
std::vector<UnequipEntry> live_unequip_entries(const World& world) {
    std::vector<UnequipEntry> out;
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* equip = registry.try_get<EquipmentComponent>(player);
    if (!equip) return out;
    char letter = 'a';
    for (EquipmentSlot slot : kAllEquipmentSlots) {
        auto it = equip->slots.find(slot);
        if (it == equip->slots.end()) continue;
        out.push_back({.letter = letter, .slot = slot, .entity = it->second});
        ++letter;
        if (letter > 'z') break;
    }
    return out;
}

std::vector<Element> render_unequip_rows(const World& world) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    auto entries = live_unequip_entries(world);
    if (entries.empty()) {
        rows.push_back(text("(nothing equipped)") | dim | center);
        return rows;
    }
    for (const auto& entry : entries) {
        auto d = describe_entity(registry, entry.entity);
        Element glyph_el = text(d.glyph);
        if (d.fg != Color::Default) glyph_el |= color(d.fg);
        if (d.bold_glyph) glyph_el |= bold;
        rows.push_back(hbox({
            text(std::string(1, entry.letter)) | bold,
            text(" - "),
            text(std::string(display_name(entry.slot))) | bold,
            text(": "),
            glyph_el,
            text(" "),
            text(d.name),
        }));
    }
    return rows;
}

std::vector<Element> render_ring_slot_choice_rows(const World& world) {
    std::vector<Element> rows;
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* equip = registry.try_get<EquipmentComponent>(player);

    auto describe = [&](EquipmentSlot slot, char digit) {
        std::string label = std::string(display_name(slot));
        std::string occupant = "(empty)";
        if (equip) {
            auto it = equip->slots.find(slot);
            if (it != equip->slots.end()) {
                occupant = describe_entity(registry, it->second).name;
            }
        }
        return hbox({
            text(std::string(1, digit)) | bold,
            text(" - "),
            text(label) | bold,
            text(": "),
            text(occupant),
        });
    };

    rows.push_back(describe(EquipmentSlot::RING_1, '1'));
    rows.push_back(describe(EquipmentSlot::RING_2, '2'));
    return rows;
}

constexpr const char* LETTER_PROMPT = "Press a letter, or Esc to cancel";

// Put a border, title and prompt around the rows of a modal.
Element modal_frame(const std::string& title, const std::string& prompt, Elements rows) {
    Elements framed;
    framed.push_back(text(title) | bold | center);
    framed.push_back(separator());
    for (auto& row : rows) framed.push_back(std::move(row));
    framed.push_back(separator());
    framed.push_back(text(prompt) | dim | center);

    // clear_under wipes the area beneath the modal so the world view does not
    // bleed through. Without it dbox composites the modal as a translucent
    // overlay and the map shows behind the slot rows.
    auto modal = vbox(std::move(framed))
                 | borderDouble
                 | size(WIDTH, GREATER_THAN, 32)
                 | size(HEIGHT, GREATER_THAN, 6);
    return clear_under(modal) | center;
}

// The single-byte character typed, or 0 for any other event.
char typed_char(const Event& event) {
    if (!event.is_character()) return 0;
    const std::string ch = event.character();
    return ch.size() == 1 ? ch[0] : '\0';
}

const InventorySlot* find_bag_slot(const World& world, char letter) {
    const auto* inv = world.get_registry().try_get<InventoryComponent>(world.get_player_entity());
    if (!inv) return nullptr;
    const auto it = std::ranges::find(inv->slots, letter, &InventorySlot::letter);
    return it == inv->slots.end() ? nullptr : &*it;
}

// In all of these, a key that selects nothing leaves the modal open rather
// than wasting a turn.

class InventoryModal final : public Modal {
public:
    [[nodiscard]] Element render(const World& world) const override {
        Elements rows;
        rows.push_back(text("Equipped") | bold);
        for (auto& r : render_equipment_rows(world, /*include_empty=*/true)) rows.push_back(std::move(r));
        rows.push_back(separator());
        rows.push_back(text("Bag") | bold);
        for (auto& r : render_inventory_rows(world)) rows.push_back(std::move(r));
        return modal_frame("Inventory", "Esc to close", std::move(rows));
    }

    [[nodiscard]] ModalResult on_event(const World& /*world*/, const Event& /*event*/) override {
        return StayOpen{};
    }
};

class DropModal final : public Modal {
public:
    [[nodiscard]] Element render(const World& world) const override {
        return modal_frame("Drop which?", LETTER_PROMPT, render_inventory_rows(world));
    }

    [[nodiscard]] ModalResult on_event(const World& world, const Event& event) override {
        const char letter = typed_char(event);
        if (!find_bag_slot(world, letter)) return StayOpen{};
        return std::make_unique<DropAction>(world.get_player_entity(), letter);
    }
};

class PickupModal final : public Modal {
public:
    explicit PickupModal(std::vector<entt::entity> choices) : choices_(std::move(choices)) {}

    [[nodiscard]] Element render(const World& world) const override {
        return modal_frame("Pick up which?", LETTER_PROMPT, render_pickup_choice_rows(world, choices_));
    }

    [[nodiscard]] ModalResult on_event(const World& world, const Event& event) override {
        const char letter = typed_char(event);
        if (letter < 'a' || letter > 'z') return StayOpen{};
        const auto index = static_cast<std::size_t>(letter - 'a');
        if (index >= choices_.size()) return StayOpen{};
        return std::make_unique<PickupAction>(world.get_player_entity(), choices_[index]);
    }

private:
    std::vector<entt::entity> choices_;
};

// Follow-up to EquipModal when both ring slots are full.
class RingSlotModal final : public Modal {
public:
    explicit RingSlotModal(char letter) : letter_(letter) {}

    [[nodiscard]] Element render(const World& world) const override {
        return modal_frame("Which ring slot?", "Press 1 or 2, or Esc to cancel",
                           render_ring_slot_choice_rows(world));
    }

    [[nodiscard]] ModalResult on_event(const World& world, const Event& event) override {
        const auto player = world.get_player_entity();
        switch (typed_char(event)) {
            case '1': return std::make_unique<EquipAction>(player, letter_, EquipmentSlot::RING_1);
            case '2': return std::make_unique<EquipAction>(player, letter_, EquipmentSlot::RING_2);
            default:  return StayOpen{};
        }
    }

private:
    char letter_;  // Bag letter of the ring to equip
};

class EquipModal final : public Modal {
public:
    [[nodiscard]] Element render(const World& world) const override {
        return modal_frame("Equip which?", LETTER_PROMPT, render_equippable_rows(world));
    }

    [[nodiscard]] ModalResult on_event(const World& world, const Event& event) override {
        const char letter = typed_char(event);
        const auto* slot = find_bag_slot(world, letter);
        if (!slot) return StayOpen{};

        const auto& registry = world.get_registry();
        const auto kind = equip_kind(registry, world.get_data().items, *slot);
        if (!kind) return StayOpen{};

        const auto player = world.get_player_entity();
        if (*kind == ItemSlotKind::RING) {
            const auto* equip = registry.try_get<EquipmentComponent>(player);
            if (equip && equip->slots.contains(EquipmentSlot::RING_1)
                && equip->slots.contains(EquipmentSlot::RING_2)) {
                return std::make_unique<RingSlotModal>(letter);
            }
        }
        return std::make_unique<EquipAction>(player, letter);
    }
};

class UnequipModal final : public Modal {
public:
    [[nodiscard]] Element render(const World& world) const override {
        return modal_frame("Take off which?", LETTER_PROMPT, render_unequip_rows(world));
    }

    [[nodiscard]] ModalResult on_event(const World& world, const Event& event) override {
        const auto entries = live_unequip_entries(world);
        const auto it = std::ranges::find(entries, typed_char(event), &UnequipEntry::letter);
        if (it == entries.end()) return StayOpen{};
        return std::make_unique<UnequipAction>(world.get_player_entity(), it->slot);
    }
};

ModalResult refuse(World& world, const std::string& reason) {
    world.get_game_log().entry().text(reason).log();
    return Close{};
}

} // namespace

ModalResult open_inventory() {
    return std::make_unique<InventoryModal>();
}

ModalResult open_drop(World& world) {
    const auto* inv = world.get_registry().try_get<InventoryComponent>(world.get_player_entity());
    if (!inv || inv->slots.empty()) return refuse(world, "You have nothing to drop.");
    return std::make_unique<DropModal>();
}

ModalResult open_pickup(World& world) {
    const auto& registry = world.get_registry();
    const auto player = world.get_player_entity();
    const auto* pos = registry.try_get<Position>(player);
    if (!pos) return Close{};

    auto items = world.entities_at(pos->x, pos->y);
    std::erase_if(items, [&](entt::entity e) { return !registry.all_of<ItemComponent>(e); });

    if (items.empty()) return refuse(world, "There is nothing here to pick up.");
    if (items.size() == 1) return std::make_unique<PickupAction>(player, items.front());
    return std::make_unique<PickupModal>(std::move(items));
}

ModalResult open_equip(World& world) {
    const auto& registry = world.get_registry();
    const auto* inv = registry.try_get<InventoryComponent>(world.get_player_entity());
    const bool any = inv && std::ranges::any_of(inv->slots, [&](const InventorySlot& slot) {
        return equip_kind(registry, world.get_data().items, slot).has_value();
    });
    if (!any) return refuse(world, "You have nothing to equip.");
    return std::make_unique<EquipModal>();
}

ModalResult open_unequip(World& world) {
    if (live_unequip_entries(world).empty()) {
        return refuse(world, "You aren't wearing anything to take off.");
    }
    return std::make_unique<UnequipModal>();
}

} // namespace engine::ui
