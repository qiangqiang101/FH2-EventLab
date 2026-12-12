cmake_minimum_required(VERSION 3.20)
project(eventlab VERSION 1.1.0 LANGUAGES C CXX RC)
set(EVENTLAB_VERSION_TEXT "${PROJECT_VERSION}")   # what EventLab says it is (the release's tag)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_subdirectory(fh2-mod-platform)

add_library(eventlab SHARED src/eventlab.cpp src/game.cpp src/diag.cpp src/layout.cpp src/world.cpp src/hub.cpp src/editor.cpp src/route.cpp src/drivatars.cpp src/smoke.cpp src/ai.cpp src/gamerace.cpp src/evoptions.cpp
    src/offline.cpp src/worldmodels.cpp src/pictures.cpp src/keyboard.cpp src/canvas.cpp src/categories.cpp src/env.cpp src/art.cpp src/intro.cpp src/packs.cpp src/sounds.cpp src/community.cpp src/travel.cpp src/kbm.cpp src/art.rc)
target_include_directories(eventlab PRIVATE include)   # other mods' interfaces (NitroSystemControl.h, fh2anna.h)
target_link_libraries(eventlab PRIVATE fh2mod_api shlwapi windowscodecs ole32 winhttp)
target_compile_definitions(eventlab PRIVATE
    EVENTLAB_VERSION="${EVENTLAB_VERSION_TEXT}" UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
set_target_properties(eventlab PROPERTIES OUTPUT_NAME EventLab PREFIX "")
if(NOT MSVC)
    target_compile_options(eventlab PRIVATE -Wall -Wextra -fms-extensions)
    target_link_options(eventlab PRIVATE -static)
endif()
