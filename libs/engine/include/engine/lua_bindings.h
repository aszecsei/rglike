#pragma once

#include <sol/sol.hpp>
#include <spdlog/logger.h>
#include <memory>

namespace engine {

struct GameData;

class LuaBindings {
public:
    // Initialize Lua state with all bindings. Scripts register their
    // definitions in `data`, which must outlive the Lua state.
    static void initialize(sol::state& lua, GameData& data, const std::shared_ptr<spdlog::logger>& logger);

    // Generate Lua type definition file for editor support
    static void generate_type_definitions(const std::string& output_path);
};

} // namespace engine
