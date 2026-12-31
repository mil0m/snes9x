# Headless tests for the corruption engine (corrupt/). No emulator, no Qt:
# the engine talks to memory through MemoryAccess, which the tests fake.
cmake_minimum_required(VERSION 3.20)
project(corrupt-tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Everything in corrupt/ except the glue to emulator globals.
file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS ../corrupt/*.cpp)
list(FILTER ENGINE_SOURCES EXCLUDE REGEX "(core_memory|core_access|core_picture|core_sound|hook)\\.cpp$")
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS corrupt/*.cpp)

add_executable(corrupt-tests ${ENGINE_SOURCES} ${TEST_SOURCES})
target_include_directories(corrupt-tests PRIVATE .. ../external)
# Kept moments (#47) are packed with zlib, as in the app.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(ENGINE_ZLIB QUIET zlib)
endif()
if(ENGINE_ZLIB_FOUND)
    target_compile_definitions(corrupt-tests PRIVATE ZLIB)
    target_include_directories(corrupt-tests PRIVATE ${ENGINE_ZLIB_INCLUDE_DIRS})
    target_link_libraries(corrupt-tests PRIVATE ${ENGINE_ZLIB_LINK_LIBRARIES})
endif()
target_compile_definitions(corrupt-tests PRIVATE CORRUPT_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../docs/corruption/examples")
if(NOT MSVC)
    target_compile_options(corrupt-tests PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_test(NAME corrupt-tests COMMAND corrupt-tests)

# Viewers (#54): a folder that needs nothing of ours, so its tests are a program of their own.
file(GLOB CROWD_SOURCES CONFIGURE_DEPENDS ../crowd/*.cpp)
file(GLOB CROWD_TESTS CONFIGURE_DEPENDS crowd/*.cpp)
add_executable(crowd-tests ${CROWD_SOURCES} ${CROWD_TESTS} corrupt/main.cpp)
target_include_directories(crowd-tests PRIVATE .. ../external)
if(NOT MSVC)
    target_compile_options(crowd-tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME crowd-tests COMMAND crowd-tests)

# Headless tests against the real emulator core (needs zlib + libpng).
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(ZLIB QUIET zlib)
    pkg_check_modules(PNG QUIET libpng)
endif()

if(ZLIB_FOUND AND PNG_FOUND)
    include(../cmake/snes9x_core.cmake)
    target_compile_definitions(snes9x-core PRIVATE ZLIB HAVE_STDINT_H HAVE_LIBPNG ALLOW_CPU_OVERCLOCK)
    target_include_directories(snes9x-core PRIVATE ${PNG_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS})

    add_library(snes9x-headless STATIC headless/headless_core.cpp headless/headless_platform.cpp headless/png_out.cpp headless/state_diag.cpp)
    target_include_directories(snes9x-headless PUBLIC .. ../external headless ${PNG_INCLUDE_DIRS})
    target_compile_definitions(snes9x-headless PUBLIC ZLIB HAVE_STDINT_H HAVE_LIBPNG ALLOW_CPU_OVERCLOCK)
    target_link_libraries(snes9x-headless PUBLIC snes9x-core ${PNG_LINK_LIBRARIES} ${ZLIB_LINK_LIBRARIES})

    add_executable(corrupt-smoke headless/corrupt_smoke.cpp)
    target_link_libraries(corrupt-smoke PRIVATE snes9x-headless)

    add_executable(snes9x-explore headless/snes9x_explore.cpp)
    target_link_libraries(snes9x-explore PRIVATE snes9x-headless)

    add_executable(game-dossier headless/game_dossier.cpp)
    target_link_libraries(game-dossier PRIVATE snes9x-headless)

    add_executable(explore-ratings headless/explore_ratings.cpp)
    target_link_libraries(explore-ratings PRIVATE snes9x-headless)

    add_executable(corrupt-headless-tests headless/guard_integration_test.cpp headless/test_rom.cpp)
    target_link_libraries(corrupt-headless-tests PRIVATE snes9x-headless)
    add_test(NAME corrupt-headless-tests COMMAND corrupt-headless-tests)
else()
    message(STATUS "zlib/libpng not found: skipping the headless core tests")
endif()

# Qt widget tests for the corruption panel, run offscreen (needs Qt 6).
find_package(Qt6 QUIET COMPONENTS Widgets HttpServer WebSockets)
if(Qt6_FOUND)
    add_executable(corrupt-qt-tests qt/main.cpp qt/rule_editor_test.cpp qt/intensity_slider_test.cpp qt/memory_view_test.cpp qt/memory_viewer_test.cpp qt/pixel_view_test.cpp qt/tile_view_test.cpp qt/quit_signals_test.cpp qt/area_image_test.cpp qt/survivors_panel_test.cpp qt/functions_page_test.cpp qt/function_editor_test.cpp qt/writers_window_test.cpp qt/stand_in_window_test.cpp qt/what_if_window_test.cpp qt/knobs_window_test.cpp qt/ui_kit_test.cpp qt/remote_server_test.cpp qt/buttons_bar_test.cpp qt/cockpit_test.cpp qt/workshop_test.cpp qt/find_page_test.cpp qt/frame_gate_test.cpp qt/lists_moving_test.cpp qt/sound_page_test.cpp qt/triggers_page_test.cpp qt/script_page_test.cpp qt/cast_page_test.cpp qt/finds_window_test.cpp qt/show_window_test.cpp qt/viewers_test.cpp ../qt/src/crowd/CrowdLine.cpp ../qt/src/crowd/CrowdGame.cpp ../qt/src/crowd/CrowdHub.cpp ../qt/src/crowd/ViewersPage.cpp ../qt/src/ButtonsBar.cpp ../qt/src/Cockpit.cpp ../qt/src/RecipeActions.cpp ../qt/src/Starters.cpp ../qt/src/resources/corruption_examples.qrc ../qt/src/Workshop.cpp ../qt/src/WorkshopPages.cpp ../qt/src/FindPage.cpp ../qt/src/SoundPage.cpp ../qt/src/TriggersPage.cpp ../qt/src/TriggerChoices.cpp ../qt/src/ScriptPage.cpp ../qt/src/CastPage.cpp ../qt/src/CastStage.cpp ../qt/src/FindsWindow.cpp ../qt/src/ShowWindow.cpp ../qt/src/EffectView.cpp ../qt/src/ExploreRunner.cpp ../qt/src/CauseRunner.cpp ../qt/src/GifRunner.cpp ../qt/src/MomentPictures.cpp ../qt/src/ExploreCharts.cpp ../qt/src/RemoteServer.cpp ../qt/src/resources/remote.qrc ../qt/src/UiKit.cpp ../qt/src/resources/corruption_icons.qrc ../qt/src/RuleEditor.cpp ../qt/src/SurvivorsPanel.cpp ../qt/src/FunctionsPage.cpp ../qt/src/FunctionEditor.cpp ../qt/src/WritersWindow.cpp ../qt/src/StandInWindow.cpp ../qt/src/WhatIfWindow.cpp ../qt/src/KnobRunner.cpp ../qt/src/KnobsWindow.cpp ../qt/src/IntensitySlider.cpp ../qt/src/MemoryView.cpp ../qt/src/MemoryViewer.cpp ../qt/src/PixelView.cpp ../qt/src/TileView.cpp ../qt/src/QuitSignals.cpp ../qt/src/AreaImage.cpp ../qt/src/AreasList.cpp ../qt/src/StrengthMapDialog.cpp ${ENGINE_SOURCES} ${CROWD_SOURCES})
    set_target_properties(corrupt-qt-tests PROPERTIES AUTOMOC ON AUTORCC ON)
    target_include_directories(corrupt-qt-tests PRIVATE .. ../external ../qt/src)
    target_link_libraries(corrupt-qt-tests PRIVATE Qt6::Widgets Qt6::HttpServer Qt6::WebSockets)
    if(ENGINE_ZLIB_FOUND)
        target_compile_definitions(corrupt-qt-tests PRIVATE ZLIB)
        target_include_directories(corrupt-qt-tests PRIVATE ${ENGINE_ZLIB_INCLUDE_DIRS})
        target_link_libraries(corrupt-qt-tests PRIVATE ${ENGINE_ZLIB_LINK_LIBRARIES})
    endif()
    add_test(NAME corrupt-qt-tests COMMAND corrupt-qt-tests)
else()
    message(STATUS "Qt 6 not found: skipping the panel widget tests")
endif()
