cmake_minimum_required(VERSION 3.25)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
project(resource-manager VERSION 1.0.0 LANGUAGES CXX DESCRIPTION "LEGO Universe client resource manager: database, game text and files")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

include(FetchContent)
FetchContent_Declare(tool_common
    GIT_REPOSITORY https://github.com/LU-Rebuilt/tool-common.git
    GIT_TAG main
)
FetchContent_MakeAvailable(tool_common)

FetchContent_Declare(lu_assets
    GIT_REPOSITORY https://github.com/LU-Rebuilt/lu-assets.git
    GIT_TAG main
)
FetchContent_MakeAvailable(lu_assets)

FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# The skill editor's sources, without its own build (SOURCE_SUBDIR names no folder with one)
FetchContent_Declare(skill_editor
    GIT_REPOSITORY https://github.com/LU-Rebuilt/skill-editor.git
    GIT_TAG main
    SOURCE_SUBDIR sources-only
)
FetchContent_MakeAvailable(skill_editor)
set(SKILL_EDITOR ${skill_editor_SOURCE_DIR}/src)

# The NIF viewer's drawing, likewise
FetchContent_Declare(model_tools
    GIT_REPOSITORY https://github.com/LU-Rebuilt/model-tools.git
    GIT_TAG main
    SOURCE_SUBDIR sources-only
)
FetchContent_MakeAvailable(model_tools)
set(NIF_VIEWER ${model_tools_SOURCE_DIR}/src/nif_viewer)

# The GFX editor's drawing of Flash movies: the prints of minifigs
FetchContent_Declare(gfx_editor
    GIT_REPOSITORY https://github.com/LU-Rebuilt/gfx-editor.git
    GIT_TAG main
    SOURCE_SUBDIR sources-only
)
FetchContent_MakeAvailable(gfx_editor)
set(GFX_EDITOR ${gfx_editor_SOURCE_DIR}/src)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql OpenGL OpenGLWidgets)

# lu_assets brings SQLite (the system's, or its own copy)
find_package(SQLite3 QUIET)
if(NOT TARGET ZLIB::ZLIB)  # likewise
    find_package(ZLIB REQUIRED)
endif()

# Embed behavior_schema.json as a C byte array
file(READ ${SKILL_EDITOR}/behavior_schema.json SCHEMA_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SCHEMA_BYTES "${SCHEMA_HEX}")
string(LENGTH "${SCHEMA_HEX}" SCHEMA_HEX_LEN)
math(EXPR SCHEMA_BYTE_LEN "${SCHEMA_HEX_LEN} / 2")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/embedded_schema.h
    "#pragma once\n"
    "#include <cstddef>\n"
    "// Auto-generated — do not edit.\n"
    "static const unsigned char EMBEDDED_BEHAVIOR_SCHEMA_DATA[] = {\n"
    "${SCHEMA_BYTES}\n"
    "};\n"
    "inline const char* const EMBEDDED_BEHAVIOR_SCHEMA = reinterpret_cast<const char*>(EMBEDDED_BEHAVIOR_SCHEMA_DATA);\n"
    "inline const size_t EMBEDDED_BEHAVIOR_SCHEMA_LEN = ${SCHEMA_BYTE_LEN};\n"
)

add_executable(resource_manager
    src/main.cpp
    src/main_window.cpp                         src/main_window.h
    # Core: database infrastructure
    src/core/db_manager.cpp                     src/core/db_manager.h
    src/core/schema_patcher.cpp                 src/core/schema_patcher.h
    src/core/sysdiagrams_decoder.cpp            src/core/sysdiagrams_decoder.h
    src/core/table_model.cpp                    src/core/table_model.h
    src/core/editor.cpp                         src/core/editor.h
    src/core/relations.cpp                      src/core/relations.h
    src/core/columns.cpp                        src/core/columns.h
    src/core/fdb_files.cpp                      src/core/fdb_files.h
    src/core/compare.cpp                        src/core/compare.h
    src/core/locale_file.cpp                    src/core/locale_file.h
    src/core/lists.cpp                          src/core/lists.h
    src/core/checks.cpp                         src/core/checks.h
    src/core/publish_check.cpp                  src/core/publish_check.h
    src/core/npc.cpp                            src/core/npc.h
    src/core/goods.cpp                          src/core/goods.h
    src/core/minifig.cpp                        src/core/minifig.h
    src/core/item_sources.cpp                   src/core/item_sources.h
    src/core/loot_run.cpp                       src/core/loot_run.h
    src/core/bulk.cpp                           src/core/bulk.h
    src/panels/bulk_dialog.cpp                  src/panels/bulk_dialog.h
    src/core/mission_graph.cpp                  src/core/mission_graph.h
    src/core/zone_files.cpp                     src/core/zone_files.h
    src/core/zone_edit.cpp                      src/core/zone_edit.h
    src/core/own_zone.cpp                       src/core/own_zone.h
    src/panels/animations_view.cpp              src/panels/animations_view.h
    src/panels/place_dialog.cpp                 src/panels/place_dialog.h
    src/core/merge.cpp                          src/core/merge.h
    src/core/numbers.cpp                        src/core/numbers.h
    src/core/number_files.cpp                   src/core/number_files.h
    src/core/uses.cpp                           src/core/uses.h
    src/panels/uses_view.cpp                    src/panels/uses_view.h
    src/core/lua_code.cpp                       src/core/lua_code.h
    src/core/scripts.cpp                        src/core/scripts.h
    src/panels/script_edit.cpp                  src/panels/script_edit.h
    src/panels/scripts_panel.cpp                src/panels/scripts_panel.h
    src/core/package.cpp                        src/core/package.h
    src/core/db_mods.cpp                        src/core/db_mods.h
    src/core/zip_file.cpp                       src/core/zip_file.h
    src/core/client_mods.cpp                    src/core/client_mods.h
    src/core/server_migration.cpp               src/core/server_migration.h
    src/panels/merge_panel.cpp                  src/panels/merge_panel.h
    src/panels/resolve_dialog.cpp               src/panels/resolve_dialog.h
    src/panels/mods_panel.cpp                   src/panels/mods_panel.h
    src/panels/zone_view.cpp                    src/panels/zone_view.h
    # Panels: top-level tab widgets
    src/panels/table_view_panel.cpp             src/panels/table_view_panel.h
    src/panels/patch_log_panel.cpp              src/panels/patch_log_panel.h
    src/panels/picker.cpp                       src/panels/picker.h
    src/panels/form_panel.cpp                   src/panels/form_panel.h
    src/panels/outline_view.cpp                 src/panels/outline_view.h
    src/panels/record_panel.cpp                 src/panels/record_panel.h
    src/panels/review_panel.cpp                 src/panels/review_panel.h
    src/panels/schema_diagram_panel.cpp         src/panels/schema_diagram_panel.h
    src/panels/lists_panel.cpp                  src/panels/lists_panel.h
    src/panels/levels_panel.cpp                 src/panels/levels_panel.h
    src/panels/sources_view.cpp                 src/panels/sources_view.h
    src/panels/chain_view.cpp                   src/panels/chain_view.h
    src/panels/npc_dialog.cpp                   src/panels/npc_dialog.h
    src/core/client_files.cpp                   src/core/client_files.h
    src/core/client_unpack.cpp                  src/core/client_unpack.h
    src/panels/preview_view.cpp                 src/panels/preview_view.h
    # Pictures
    src/core/dds_encoder.cpp                    src/core/dds_encoder.h
    src/core/pictures.cpp                       src/core/pictures.h
    src/panels/picture_dialog.cpp               src/panels/picture_dialog.h
    src/panels/textures_view.cpp                src/panels/textures_view.h
    # The NIF viewer's drawing
    ${NIF_VIEWER}/nif_gl_widget.cpp         ${NIF_VIEWER}/nif_gl_widget.h
    ${NIF_VIEWER}/model_animations.cpp      ${NIF_VIEWER}/model_animations.h
    ${GFX_EDITOR}/movie_view.cpp            ${GFX_EDITOR}/movie_view.h
    ${GFX_EDITOR}/document.cpp              ${GFX_EDITOR}/document.h
    # Loot & Vendors
    src/loot/loot_panel.cpp                     src/loot/loot_panel.h
    src/loot/vendor_panel.cpp                   src/loot/vendor_panel.h
    src/loot/object_loot_panel.cpp              src/loot/object_loot_panel.h
    src/loot/loot_manager_panel.cpp             src/loot/loot_manager_panel.h
    src/loot/simulator_panel.cpp                src/loot/simulator_panel.h
    # Skill editor
    src/skill_editor/skill_editor_panel.cpp     src/skill_editor/skill_editor_panel.h
    ${SKILL_EDITOR}/main_window.cpp            ${SKILL_EDITOR}/main_window.h
    ${SKILL_EDITOR}/behavior_model.cpp         ${SKILL_EDITOR}/behavior_model.h
    ${SKILL_EDITOR}/db_source.cpp              ${SKILL_EDITOR}/db_source.h
    ${SKILL_EDITOR}/node_editor.cpp            ${SKILL_EDITOR}/node_editor.h
    ${SKILL_EDITOR}/object_skills_panel.cpp    ${SKILL_EDITOR}/object_skills_panel.h
    ${SKILL_EDITOR}/param_delegate.cpp         ${SKILL_EDITOR}/param_delegate.h
    ${SKILL_EDITOR}/tree_scene.cpp             ${SKILL_EDITOR}/tree_scene.h
    ${SKILL_EDITOR}/undo_commands.cpp          ${SKILL_EDITOR}/undo_commands.h
    ${SKILL_EDITOR}/zoomable_view.h
)
qt_add_resources(resource_manager "columns" PREFIX "/" BASE src/core FILES src/core/columns.json)
target_compile_definitions(resource_manager PRIVATE RESOURCE_MANAGER_VERSION="${PROJECT_VERSION}-beta.4")
target_link_libraries(resource_manager PRIVATE
    qt_common
    gl_viewport
    lu_assets
    ZLIB::ZLIB
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::Sql
    SQLite::SQLite3
    nlohmann_json::nlohmann_json
)
target_include_directories(resource_manager PRIVATE
    src               # for main_window.h and cross-subdir includes
    src/core
    src/panels
    src/loot
    src/skill_editor
    ${SKILL_EDITOR}
    ${NIF_VIEWER}
    ${GFX_EDITOR}
    ${skill_editor_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}   # for embedded_schema.h
)

add_custom_command(TARGET resource_manager POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${SKILL_EDITOR}/behavior_schema.json
        $<TARGET_FILE_DIR:resource_manager>/behavior_schema.json
)

# Tests (off where this is a dependency)
if(PROJECT_IS_TOP_LEVEL)
    enable_testing()
    add_executable(resource_manager_tests
        tests/resource_manager_tests.cpp
        src/core/db_manager.cpp
        src/core/schema_patcher.cpp
        src/core/sysdiagrams_decoder.cpp
        src/core/table_model.cpp                    src/core/table_model.h
        src/core/editor.cpp                         src/core/editor.h
        src/core/relations.cpp
        src/core/columns.cpp
        src/core/fdb_files.cpp
        src/core/compare.cpp
        src/core/locale_file.cpp
        src/core/lists.cpp
        src/core/checks.cpp
        src/core/publish_check.cpp
        src/core/client_files.cpp
        src/core/client_unpack.cpp
        src/panels/preview_view.cpp                 src/panels/preview_view.h
        src/core/dds_encoder.cpp
        src/core/pictures.cpp
        src/panels/picture_dialog.cpp               src/panels/picture_dialog.h
        src/panels/textures_view.cpp                src/panels/textures_view.h
        ${NIF_VIEWER}/nif_gl_widget.cpp         ${NIF_VIEWER}/nif_gl_widget.h
        ${NIF_VIEWER}/model_animations.cpp      ${NIF_VIEWER}/model_animations.h
        ${GFX_EDITOR}/movie_view.cpp            ${GFX_EDITOR}/movie_view.h
        ${GFX_EDITOR}/document.cpp              ${GFX_EDITOR}/document.h
        src/core/npc.cpp
        src/core/goods.cpp
        src/core/minifig.cpp
        src/panels/npc_dialog.cpp                   src/panels/npc_dialog.h
        src/core/item_sources.cpp
        src/core/loot_run.cpp
        src/core/bulk.cpp
        src/panels/bulk_dialog.cpp                  src/panels/bulk_dialog.h
        src/core/mission_graph.cpp
        src/core/zone_files.cpp
        src/core/zone_edit.cpp
        src/core/own_zone.cpp
        src/panels/animations_view.cpp              src/panels/animations_view.h
        src/panels/place_dialog.cpp                 src/panels/place_dialog.h
        src/core/merge.cpp
        src/core/numbers.cpp
        src/core/number_files.cpp
        src/core/uses.cpp
        src/panels/uses_view.cpp                    src/panels/uses_view.h
        src/core/lua_code.cpp
        src/core/scripts.cpp
        src/panels/script_edit.cpp                  src/panels/script_edit.h
        src/panels/scripts_panel.cpp                src/panels/scripts_panel.h
        src/core/package.cpp
        src/core/db_mods.cpp
        src/core/zip_file.cpp
        src/core/client_mods.cpp
        src/core/server_migration.cpp
        src/panels/merge_panel.cpp                  src/panels/merge_panel.h
    src/panels/resolve_dialog.cpp               src/panels/resolve_dialog.h
        src/panels/mods_panel.cpp                   src/panels/mods_panel.h
        src/panels/zone_view.cpp                    src/panels/zone_view.h
        src/panels/sources_view.cpp                 src/panels/sources_view.h
        src/panels/chain_view.cpp                   src/panels/chain_view.h
        src/panels/lists_panel.cpp                  src/panels/lists_panel.h
    src/panels/levels_panel.cpp                 src/panels/levels_panel.h
        src/panels/table_view_panel.cpp             src/panels/table_view_panel.h
        src/panels/picker.cpp
        src/panels/form_panel.cpp                   src/panels/form_panel.h
    src/panels/outline_view.cpp                 src/panels/outline_view.h
        src/panels/record_panel.cpp                 src/panels/record_panel.h
        src/panels/review_panel.cpp                 src/panels/review_panel.h
        src/loot/loot_panel.cpp                     src/loot/loot_panel.h
        src/loot/object_loot_panel.cpp              src/loot/object_loot_panel.h
        src/loot/vendor_panel.cpp                   src/loot/vendor_panel.h
        src/loot/simulator_panel.cpp                src/loot/simulator_panel.h
    )
    qt_add_resources(resource_manager_tests "columns" PREFIX "/" BASE src/core FILES src/core/columns.json)
    target_include_directories(resource_manager_tests PRIVATE src src/core ${NIF_VIEWER} ${GFX_EDITOR})
    target_link_libraries(resource_manager_tests PRIVATE ZLIB::ZLIB gl_viewport lu_assets Qt6::Widgets Qt6::OpenGL SQLite::SQLite3)
    add_test(NAME resource_manager_tests COMMAND resource_manager_tests)
endif()
