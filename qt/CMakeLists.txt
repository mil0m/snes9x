cmake_minimum_required(VERSION 3.20)
project(snes9x-qt VERSION 1.63)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_GLOBAL_AUTOGEN_TARGET ON)

set(DEFINES SNES9X_QT)
include(../cmake/snes9x_core.cmake)
target_compile_definitions(snes9x-core PRIVATE ${DEFINES} ZLIB HAVE_STDINT_H HAVE_LIBPNG ALLOW_CPU_OVERCLOCK)

# SNES9X_SYSTEM_QT: on Windows, use the Qt that is installed (MSYS2's, with HttpServer and
# WebSockets for remote play) instead of upstream's prebuilt one. The fork's Windows build does.
option(SNES9X_SYSTEM_QT "Windows: use the installed Qt, not the prebuilt download" OFF)
if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows" AND NOT SNES9X_SYSTEM_QT)
    set(PREBUILT_QT "${PROJECT_SOURCE_DIR}/../external/qt6-mingw-clang-bin")
    if (EXISTS ${PREBUILT_QT})
        message("Using existing Qt6 build at ${PREBUILT_QT}")
        set(CMAKE_PREFIX_PATH ${PREBUILT_QT})
    else()
	    message("Getting Qt6 binaries...")
        include(FetchContent)
        FetchContent_Declare(qt6-mingw-clang-bin
	        GIT_REPOSITORY https://github.com/bearoso/qt6-mingw-clang-bin.git
	        GIT_TAG main)
        FetchContent_MakeAvailable(qt6-mingw-clang-bin)
        set(CMAKE_PREFIX_PATH ${qt6-mingw-clang-bin_SOURCE_DIR})
    endif()
endif()
find_package(Qt6 REQUIRED COMPONENTS Widgets Gui HttpServer WebSockets)
list(APPEND LIBS Qt6::Widgets Qt6::Gui Qt6::HttpServer Qt6::WebSockets)

find_package(PkgConfig REQUIRED)
pkg_check_modules(ZLIB REQUIRED zlib)
pkg_check_modules(PNG REQUIRED libpng)
target_include_directories(snes9x-core PRIVATE ${PNG_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS})
list(APPEND INCLUDES ${ZLIB_INCLUDE_DIRS})
list(APPEND FLAGS ${ZLIB_COMPILE_FLAGS})

if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
    if (SNES9X_SYSTEM_QT)
        # A shared Qt uses the shared C++ runtime; the exe must use the same one.
        list(APPEND LIBS ${PNG_LINK_LIBRARIES} ${ZLIB_LINK_LIBRARIES})
    else()
        if (${CMAKE_CXX_COMPILER_ID} STREQUAL "Clang")
            message("Clang compiler, using libc++.")
            list(APPEND LIBS libc++.a)
        elseif(${CMAKE_CXX_COMPILER_ID} STREQUAL "GNU")
            message("GNU compiler, using libstdc++.")
            list(APPEND LIBS libstdc++.a)
        endif()
        list(APPEND LIBS libz.a libpng.a)
    endif()

    list(APPEND LIBS opengl32 dwmapi gdi32 winmm imm32 ole32 oleaut32 version uuid advapi32 setupapi shell32 dinput8)
    list(APPEND PLATFORM_SOURCES
        ../common/video/opengl/wgl_context.cpp
        ../external/glad/src/wgl.c
        src/resources/snes9x_win32.rc)
elseif(APPLE)
    # macOS: only the Qt canvas is wired up, so no native GL/Vulkan window-system sources.
    list(APPEND INCLUDES ${PNG_INCLUDE_DIRS})
    list(APPEND LIBS ${PNG_LINK_LIBRARIES} ${ZLIB_LINK_LIBRARIES})
else()

    pkg_check_modules(WAYLAND REQUIRED wayland-client wayland-egl)
    include(FindX11)
    if(NOT X11_FOUND)
        error()
    endif()

    list(APPEND INCLUDES ${WAYLAND_INCLUDE_DIRS} ${X11_INCLUDE_DIRS})
    list(APPEND LIBS ${WAYLAND_LIBRARIES} ${PNG_LIBRARIES} ${X11_LIBRARIES} ${ZLIB_LIBRARIES})
    list(APPEND FLAGS ${WAYLAND_CFLAGS})

    pkg_check_modules(PULSEAUDIO libpulse)
    if(PULSEAUDIO_FOUND)
        list(APPEND LIBS ${PULSEAUDIO_LIBRARIES})
        list(APPEND INCLUDES ${PULSEAUDIO_INCLUDE_DIRS})
        list(APPEND DEFINES "USE_PULSEAUDIO")
        list(APPEND PLATFORM_SOURCES ../common/audio/s9x_sound_driver_pulse.cpp)
    endif()

    list(APPEND PLATFORM_SOURCES
    ../common/video/opengl/glx_context.cpp
    ../common/video/opengl/glx_context.hpp
    ../common/video/opengl/wayland_egl_context.cpp
    ../common/video/opengl/wayland_egl_context.hpp
    ../common/video/wayland/wayland_surface.cpp
    ../common/video/wayland/wayland_surface.hpp
    ../common/video/wayland/fractional-scale-v1.c
    ../common/video/wayland/fractional-scale-v1.h
    ../common/video/wayland/viewporter-client-protocol.c
    ../common/video/wayland/viewporter-client-protocol.h
    ../common/video/wayland/wayland-idle-inhibit-unstable-v1.c
    ../common/video/wayland/wayland-idle-inhibit-unstable-v1.h
    ../external/glad/src/glx.c
    ../external/glad/src/egl.c)
endif()

set(USE_SYSTEM_SDL3 CACHE BOOL OFF)

if (USE_SYSTEM_SDL3)
    find_package(SDL3 QUIET)
endif()

if (SDL3_FOUND)
    message("Using system SDL3.")
    list(APPEND LIBS SDL3::SDL3)
    list(APPEND INCLUDES ${SDL3_INCLUDE_DIRS})
else()
    include(FetchContent)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.8
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        EXCLUDE_FROM_ALL
    )
    message(STATUS "Using SDL3 via FetchContent")
    set(SDL_UNIX_CONSOLE_BUILD FORCE CACHE BOOL ON)
    set(SDL_GPU CACHE BOOL OFF)
    set(SDL_VIDEO CACHE BOOL OFF)
    set(SDL_RENDER CACHE BOOL OFF)
    set(SDL_SHARED BOOL FALSE)
    set(SDL_STATIC BOOL TRUE)
    FetchContent_MakeAvailable(SDL3)
    list(APPEND INCLUDES ${SDL3_SOURCE_DIR}/include)
    list(APPEND LIBS SDL3::SDL3-static)
endif()

list(APPEND DEFINES SDL_MAIN_HANDLED)

list(APPEND PLATFORM_SOURCES ../external/fmt/src/format.cc)
list(PREPEND INCLUDES ../external/fmt/include)

# Viewers (#54): a folder of its own that needs nothing of ours; src/crowd connects it.
file(GLOB CROWD_SOURCES CONFIGURE_DEPENDS ../crowd/*.cpp)
list(APPEND QT_GUI_SOURCES ${CROWD_SOURCES}
    src/main.cpp
    src/EmuApplication.cpp
    src/EmuMainWindow.cpp
    src/Snes9xController.cpp
    src/EmuSettingsWindow.cpp
    src/EmuConfig.cpp
    src/EmuBinding.cpp
    src/EmuCanvas.cpp
    src/BindingPanel.cpp
    src/ControllerPanel.cpp
    src/DisplayPanel.cpp
    src/SoundPanel.cpp
    src/EmulationPanel.cpp
    src/ShortcutsPanel.cpp
    src/GeneralPanel.cpp
    src/FoldersPanel.cpp
    src/SDLInputManager.cpp
    src/ShaderParametersDialog.cpp
    src/CheatsDialog.cpp
    src/CorruptionSession.cpp
    src/CorruptionDock.cpp
    src/RemoteServer.cpp
    src/RemoteControl.cpp
    src/crowd/CrowdLine.cpp
    src/crowd/CrowdGame.cpp
    src/crowd/CrowdHub.cpp
    src/crowd/ViewersPage.cpp
    src/Starters.cpp
    src/RuleEditor.cpp
    src/IntensitySlider.cpp
    src/MemoryView.cpp
    src/MemoryViewer.cpp
    src/SurvivorsPanel.cpp
    src/FunctionsPage.cpp
    src/FunctionEditor.cpp
    src/WritersWindow.cpp
    src/StandInWindow.cpp
    src/WhatIfWindow.cpp
    src/KnobRunner.cpp
    src/KnobsWindow.cpp
    src/ButtonsBar.cpp
    src/Cockpit.cpp
    src/StrengthMapDialog.cpp
    src/RecipeActions.cpp
    src/SessionControl.cpp
    src/Workshop.cpp
    src/FindPage.cpp
    src/SoundPage.cpp
    src/ScriptPage.cpp
    src/TriggerChoices.cpp
    src/TriggersPage.cpp
    src/CastPage.cpp
    src/CastStage.cpp
    src/FindsWindow.cpp
    src/ShowWindow.cpp
    src/EffectView.cpp
    src/WorkshopPages.cpp
    src/ExploreRunner.cpp
    src/CauseRunner.cpp src/GifRunner.cpp src/MomentPictures.cpp
    src/ExploreCharts.cpp
    src/ExploreCharts.hpp
    src/ExploreRunner.hpp
    src/CauseRunner.hpp src/GifRunner.hpp src/MomentPictures.hpp
    src/GuideWindow.cpp
    src/UiKit.cpp
    src/PixelView.cpp
    src/AreaImage.cpp
    src/AreasList.cpp
    src/TileView.cpp
    src/QuitSignals.cpp
    src/SoftwareScalers.cpp
    src/EmuCanvasQt.cpp
    src/EmuCanvasOpenGL.cpp
    src/EmuCanvasVulkan.cpp
    ../external/glad/src/gl.c
    ../common/audio/s9x_sound_driver_sdl3.cpp
    ../common/audio/s9x_sound_driver_sdl3.hpp
    ../common/audio/s9x_sound_driver_cubeb.cpp
    ../common/audio/s9x_sound_driver_cubeb.hpp
    ../filter/2xsai.cpp
    ../filter/2xsai.h
    ../filter/epx.cpp
    ../filter/epx.h
    ../filter/snes_ntsc_config.h
    ../filter/snes_ntsc.h
    ../filter/snes_ntsc_impl.h
    ../filter/snes_ntsc.c)

set(QT_UI_FILES
    src/GeneralPanel.ui
    src/ControllerPanel.ui
    src/EmuSettingsWindow.ui
    src/DisplayPanel.ui
    src/SoundPanel.ui
    src/EmulationPanel.ui
    src/ShortcutsPanel.ui
    src/FoldersPanel.ui)

set(USE_SANITIZERS CACHE BOOL OFF)
set(BUILD_TESTS CACHE BOOL OFF)
set(BUILD_TOOLS CACHE BOOL OFF)
set(BUNDLE_SPEEX FORCE BOOL ON)
add_subdirectory("../external/cubeb" "cubeb" EXCLUDE_FROM_ALL)
list(APPEND LIBS cubeb)
list(APPEND INCLUDES "../external/cubeb/include")

set(BUILD_TESTING CACHE BOOL OFF)
set(ENABLE_OPT 0)
add_subdirectory("../external/glslang" "glslang" EXCLUDE_FROM_ALL)
list(APPEND LIBS
    glslang
    OSDependent
    SPIRV
    glslang-default-resource-limits)
list(APPEND INCLUDES "../external/glslang")

set(SPIRV_CROSS_EXCEPTIONS_TO_ASSERTIONS CACHE BOOL ON)
add_subdirectory("../external/SPIRV-Cross" "SPIRV-Cross" EXCLUDE_FROM_ALL)
list(APPEND LIBS
    spirv-cross-core
    spirv-cross-glsl
    spirv-cross-reflect
    spirv-cross-cpp)

if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
    list(APPEND DEFINES "VK_USE_PLATFORM_WIN32_KHR")
elseif(NOT APPLE)
    list(APPEND DEFINES
        "VK_USE_PLATFORM_XLIB_KHR"
        "VK_USE_PLATFORM_WAYLAND_KHR")
endif()

list(APPEND DEFINES
    "VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1"
    "VULKAN_HPP_NO_NODISCARD_WARNINGS=1"
    "VULKAN_HPP_NO_EXCEPTIONS=1"
    "VMA_DYNAMIC_VULKAN_FUNCTIONS=1"
    "VMA_STATIC_VULKAN_FUNCTIONS=0"
    "USE_SLANG")
list(APPEND INCLUDES
    ../external/vulkan-headers/include
    ../external/VulkanMemoryAllocator-Hpp/include
    ../external/stb
    "../external/glad/include")
list(APPEND SOURCES
    ../common/video/vulkan/slang_shader.cpp
    ../common/video/vulkan/slang_shader.hpp
    ../common/video/vulkan/slang_preset.cpp
    ../common/video/vulkan/slang_preset.hpp
    ../common/video/vulkan/vulkan_hpp_storage.cpp
    ../common/video/vulkan/vk_mem_alloc_implementation.cpp
    ../common/video/vulkan/vulkan_context.cpp
    ../common/video/vulkan/vulkan_context.hpp
    ../common/video/vulkan/vulkan_common.cpp
    ../common/video/vulkan/vulkan_common.hpp
    ../common/video/vulkan/vulkan_texture.cpp
    ../common/video/vulkan/vulkan_texture.hpp
    ../common/video/vulkan/vulkan_swapchain.cpp
    ../common/video/vulkan/vulkan_swapchain.hpp
    ../common/video/vulkan/vulkan_slang_pipeline.cpp
    ../common/video/vulkan/vulkan_slang_pipeline.hpp
    ../common/video/vulkan/vulkan_pipeline_image.cpp
    ../common/video/vulkan/vulkan_pipeline_image.hpp
    ../common/video/vulkan/vulkan_shader_chain.cpp
    ../common/video/vulkan/vulkan_shader_chain.hpp
    ../common/video/vulkan/vulkan_simple_output.hpp
    ../common/video/vulkan/vulkan_simple_output.cpp
    ../common/video/std_chrono_throttle.cpp
    ../common/video/std_chrono_throttle.hpp
    ../common/video/vulkan/slang_helpers.cpp
    ../common/video/vulkan/slang_helpers.hpp
    ../common/video/vulkan/slang_preset_ini.cpp
    ../common/video/vulkan/slang_preset_ini.hpp
    ../external/stb/stb_image_implementation.cpp
    ../common/video/opengl/shaders/glsl.cpp
    ../common/video/opengl/shaders/slang.cpp
    ../common/video/opengl/shaders/shader_helpers.cpp)

list(APPEND DEFINES "IMGUI_IMPL_VULKAN_NO_PROTOTYPES")
list(APPEND SOURCES ../external/imgui/imgui.cpp
    ../external/imgui/imgui_demo.cpp
    ../external/imgui/imgui_draw.cpp
    ../external/imgui/imgui_tables.cpp
    ../external/imgui/imgui_widgets.cpp
    ../external/imgui/imgui_impl_opengl3.cpp
    ../external/imgui/imgui_impl_vulkan.cpp
    ../external/imgui/snes9x_imgui.cpp)
list(APPEND INCLUDES ../external/imgui)

add_executable(snes9x-qt ${QT_GUI_SOURCES} ${SOURCES} ${PLATFORM_SOURCES} src/resources/snes9x.qrc src/resources/corruption_examples.qrc src/resources/corruption_icons.qrc src/resources/remote.qrc)

if(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
    set_target_properties(snes9x-qt PROPERTIES WIN32_EXECUTABLE True)
endif()
target_link_libraries(snes9x-qt PRIVATE snes9x-core ${LIBS})
target_compile_definitions(snes9x-qt PRIVATE ${DEFINES})
target_compile_options(snes9x-qt PRIVATE ${FLAGS})
target_include_directories(snes9x-qt PRIVATE "../" "src" "../external" ${INCLUDES})

install(TARGETS snes9x-qt)
install(FILES ../data/cheats.bml DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/snes9x)
