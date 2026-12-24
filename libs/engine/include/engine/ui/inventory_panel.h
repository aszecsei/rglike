#pragma once

#include <engine/ui/modal.h>
#include <engine/world.h>

namespace engine::ui {

// Each function starts one inventory command for the player. If the command is
// not possible, it logs the reason and returns Close.

// Show the bag and worn equipment.
[[nodiscard]] ModalResult open_inventory();

// Pick a bag item to drop.
[[nodiscard]] ModalResult open_drop(World& world);

// Pick an item from the player's tile. A lone item is picked up without asking.
[[nodiscard]] ModalResult open_pickup(World& world);

// Pick a bag item to equip. Asks which ring to replace if both slots are full.
[[nodiscard]] ModalResult open_equip(World& world);

// Pick a worn item to take off.
[[nodiscard]] ModalResult open_unequip(World& world);

} // namespace engine::ui
