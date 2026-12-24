add_executable(rglike
    main.cpp
    main_menu_scene.cpp
    gameplay_scene.cpp
    character_builder_scene.cpp
    game_over_scene.cpp
)

# Link engine library
target_link_libraries(rglike PRIVATE engine project_options CLI11::CLI11)

# The game looks for data/ and writes logs/ in its working directory.
set_target_properties(rglike PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:rglike>"
)

# A separate target rather than a POST_BUILD step, so that data edits are
# copied even when the executable doesn't need relinking.
add_custom_target(rglike_data
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        ${CMAKE_SOURCE_DIR}/data $<TARGET_FILE_DIR:rglike>/data
    COMMENT "Copying data files to build directory"
    VERBATIM
)
add_dependencies(rglike rglike_data)
