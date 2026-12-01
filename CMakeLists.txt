cmake_minimum_required(VERSION 3.20)
project(GFRMod)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(GFR_VERSION_FILE "${CMAKE_SOURCE_DIR}/VERSION")
set(_GFR_VERSION_DEFAULT "v0.0.0-dev")
if(EXISTS "${GFR_VERSION_FILE}")
    file(STRINGS "${GFR_VERSION_FILE}" _GFR_VERSION_LINES LIMIT_COUNT 1)
    if(_GFR_VERSION_LINES)
        string(STRIP "${_GFR_VERSION_LINES}" _GFR_VERSION_DEFAULT)
    endif()
endif()
set(GFR_MOD_VERSION "${_GFR_VERSION_DEFAULT}" CACHE STRING "Bundled DLL version tag used by injector updater" FORCE)
set(GFR_GITHUB_OWNER "needitem" CACHE STRING "GitHub owner/user/org for auto-update" FORCE)
set(GFR_GITHUB_REPO "gunfire-reborn-internal-mod" CACHE STRING "GitHub repo name for auto-update" FORCE)
set(GFR_GITHUB_ASSET "InternalAimbot.dll" CACHE STRING "Release asset filename to download")

# MinHook
add_subdirectory(minhook)

# Injector (no console window)
add_executable(Injector WIN32 src/injector.cpp)
target_compile_definitions(Injector PRIVATE
    GFR_MOD_VERSION="${GFR_MOD_VERSION}"
    GFR_GITHUB_OWNER="${GFR_GITHUB_OWNER}"
    GFR_GITHUB_REPO="${GFR_GITHUB_REPO}"
    GFR_GITHUB_ASSET="${GFR_GITHUB_ASSET}"
)
target_link_libraries(Injector PRIVATE user32 winhttp urlmon)

# ImGui sources
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/imgui)
set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
)

# Mod source files (modular structure)
set(MOD_SOURCES
    src/dllmain.cpp
    src/core/log.cpp
    src/il2cpp/il2cpp.cpp
    src/game/game.cpp
    src/features/settings.cpp
    src/features/aimbot.cpp
    src/features/godmode.cpp
    src/features/ammo.cpp
    src/features/autofire.cpp
    src/features/jump.cpp
    src/features/norecoil.cpp
    src/features/esp.cpp
    src/features/logicmods.cpp
    src/features/weaklock.cpp
    src/features/hitreport.cpp
    src/features/pickup.cpp
    src/logic/pymem.cpp
    src/logic/pycall.cpp
    src/hooks/hooks.cpp
    src/render/dx11.cpp
    src/render/menu.cpp
)

# Internal Mod DLL (inject into game)
add_library(InternalAimbot SHARED 
    ${MOD_SOURCES}
    ${IMGUI_SOURCES}
)
target_include_directories(InternalAimbot PRIVATE 
    minhook/include
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    src
)
# Whole-program optimization and removal of unreferenced code for the release DLL.
set_property(TARGET InternalAimbot PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
target_compile_options(InternalAimbot PRIVATE $<$<CONFIG:Release>:/Gy /Gw>)
target_link_options(InternalAimbot PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)
# Sources hold Korean scroll and talent names as UTF-8.
target_compile_options(InternalAimbot PRIVATE /utf-8)
target_link_libraries(InternalAimbot PRIVATE user32 minhook d3d11 dxgi)
