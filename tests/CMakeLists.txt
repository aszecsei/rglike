add_executable(engine_tests engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE engine project_options)
target_compile_definitions(engine_tests PRIVATE RGLIKE_DATA_DIR="${CMAKE_SOURCE_DIR}/data")

foreach(test_name equip_with_full_bag town_start_position item_references logger_has_no_console
        map_entities tile_occupancy create_item player_setup level_up_in_combat
        level_up_roll_order lua_stat_tables inventory_modals)
    add_test(NAME ${test_name} COMMAND engine_tests ${test_name})
endforeach()
