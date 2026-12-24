#pragma once

#include "character_data.h"
#include "faction.h"
#include "growth_pattern.h"
#include "item.h"
#include "mob.h"
#include "prop.h"
#include "terrain.h"

namespace engine {

// Every template loaded from the Lua data files. Engine owns the instance and
// only its Lua bindings can write to it; everything else reads it as const.
struct GameData {
    TerrainRegistry terrain;
    MobRegistry mobs;
    PropRegistry props;
    ItemRegistry items;
    FactionRegistry factions;
    GrowthPatternRegistry growth;
    RaceRegistry races;
    CharacterClassRegistry classes;
};

} // namespace engine
