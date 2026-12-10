cmake_minimum_required(VERSION 3.22)
project(EvenBetter LANGUAGES CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "Even Better must be built with the Android NDK toolchain")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(PRELOADER_ROOT "/home/user/preloader" CACHE PATH "Path to the preloader SDK")
set(PRELOADER_LIBRARY "/home/user/levi-preloader-libs/libpreloader-1525.so" CACHE FILEPATH "Path to the compatible preloader library")
set(FMT_INCLUDE "/home/user/reference/deps/fmt/include" CACHE PATH "Path to fmt headers")
set(JSON_INCLUDE "/home/user/reference/deps/json/single_include" CACHE PATH "Path to nlohmann/json single-include headers")

if(NOT EXISTS "${PRELOADER_ROOT}/include/pl/ModMenu.hpp")
    message(FATAL_ERROR "Missing compatible preloader headers")
endif()
if(NOT EXISTS "${PRELOADER_LIBRARY}")
    message(FATAL_ERROR "Missing compatible preloader library")
endif()
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/src/Icons.hpp")
    message(FATAL_ERROR "Missing src/Icons.hpp")
endif()

add_library(evenbetter SHARED
    src/CrosshairModule.cpp
    src/SmoothHudModule.cpp
    src/VisibleBarriersModule.cpp
    src/PetOwnerModule.cpp
    src/Diagnostics.cpp
    src/EvenBetterMod.cpp
    src/FeatureSchemas.cpp
    src/NativeCounts.cpp
    src/NativeHotbarProbe.cpp
    src/Settings.cpp
    src/ModuleRuntime.cpp
    src/ExpandedFeatures.cpp
    src/BedrockToolsBridge.cpp
    src/FastXPModule.cpp
    src/QuickSwapModule.cpp
    src/SwordAxeSwapModule.cpp
    src/PetModule.cpp
    src/NotificationAudio.cpp
    src/NotificationAudio.hpp
    src/ItemRarity.hpp
    src/SmoothSwap.hpp
    src/CombatHitboxCore.cpp
    src/ChestplateSwapperCore.cpp
    src/particleinteractions/ParticleInteractionsHooks.cpp
    src/particleinteractions/BedrockRenderer.cpp
    src/particleinteractions/ExperimentalRuntime.cpp
    src/particleinteractions/ProbeLog.cpp
    src/particleinteractions/RendererSymbols.cpp
    src/particleinteractions/game_identity.cpp)

target_include_directories(evenbetter PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/src"
    "${PRELOADER_ROOT}/include"
    "${FMT_INCLUDE}"
    "${JSON_INCLUDE}"
    "${CMAKE_CURRENT_LIST_DIR}/include"
    "${CMAKE_CURRENT_LIST_DIR}/src/particleinteractions")

target_link_libraries(evenbetter PRIVATE
    "${PRELOADER_LIBRARY}"
    aaudio
    log
    dl
    z
    m)

target_compile_options(evenbetter PRIVATE
    -Wall -Wextra -Wpedantic
    -O3 -g0 -DNDEBUG
    -fno-math-errno -fno-trapping-math -fomit-frame-pointer
    -fvisibility=hidden -fvisibility-inlines-hidden
    -ffunction-sections -fdata-sections
    "-ffile-prefix-map=${CMAKE_CURRENT_LIST_DIR}=."
    "-ffile-prefix-map=/home/user=.")

target_link_options(evenbetter PRIVATE
    -Wl,--no-undefined
    -Wl,--gc-sections
    -Wl,--exclude-libs,ALL
    -Wl,-z,max-page-size=16384
    "-Wl,--version-script=${CMAKE_CURRENT_LIST_DIR}/export.map"
    -Wl,--strip-all)

set_target_properties(evenbetter PROPERTIES OUTPUT_NAME "evenbetter")
