cmake_minimum_required(VERSION 3.20)
project(PlumbobEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Unoptimised, the server cannot keep up with the game (an animation frame costs about 70 ms).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(PLUMBOB_WERROR "Treat warnings as errors" ON)
option(PLUMBOB_ENGLISH_ONLY "Leave out the text tables of other languages" OFF)
option(PLUMBOB_GL1 "Build the desktop OpenGL renderer (--gl1)" ON)
option(PLUMBOB_GLES1 "Build the GL1 renderer for OpenGL ES 1.1 (GLESv1_CM_LIBRARY)" OFF)
option(PLUMBOB_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

# C# integer arithmetic wraps on overflow; the port relies on the same.
# C# floating point is not contracted into fused multiply-adds either.
add_compile_options(-fwrapv -ffp-contract=off -Wall -Wextra -Wpedantic)
if(PLUMBOB_WERROR)
  add_compile_options(-Werror)
endif()
if(PLUMBOB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

add_library(plumbob_base STATIC
  Base/File.cpp
  Base/Number.cpp
    Base/Json.cpp
  Base/Sha1.cpp
  Base/Sha256.cpp
  Base/Base64.cpp
  Base/Zlib.cpp
  Base/SaveDelta.cpp
  Base/Path.cpp
  Base/StringPool.cpp
  Base/Text.cpp
  Base/TextTables.generated.cpp)
target_include_directories(plumbob_base PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(plumbob_base PUBLIC Threads::Threads ZLIB::ZLIB)
if(PLUMBOB_ENGLISH_ONLY)
  target_compile_definitions(plumbob_base PUBLIC SIMS_ENGLISH_ONLY)
endif()

# One .cpp per C# file, under the same folder.
file(GLOB_RECURSE SIMS_ENGINE_SOURCES CONFIGURE_DEPENDS SimsEngine/*.cpp)
add_library(sims_engine STATIC ${SIMS_ENGINE_SOURCES})
target_link_libraries(sims_engine PUBLIC plumbob_base)

file(GLOB_RECURSE SIMS_SIMULATION_SOURCES CONFIGURE_DEPENDS SimsSimulation/*.cpp)
list(REMOVE_ITEM SIMS_SIMULATION_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/SimsSimulation/Program.cpp)
add_library(sims_simulation STATIC ${SIMS_SIMULATION_SOURCES})
target_link_libraries(sims_simulation PUBLIC sims_engine)

# The parts of the client that read the game's art and text need no SDL, so they are tested without it.
set(SIMS_SDL_CONTENT_SOURCES
  SimsSDL/Core/BitmapAndFontDecoders.cpp
  SimsSDL/Core/InstalledGameLanguage.cpp
  SimsSDL/Core/OriginalUiLayouts.cpp
  SimsSDL/Core/OriginalMessageDialogLayout.cpp
  SimsSDL/Core/DialogAndPersonalityModels.cpp
  SimsSDL/Core/GameplayPanel.cpp
  SimsSDL/Core/PlacementTooltip.cpp
  SimsSDL/Core/OriginalGameplayLayout.cpp
  SimsSDL/Core/Packs.cpp
  SimsSDL/Core/NeighborhoodLogic.cpp
  SimsSDL/Core/HouseholdCreation.cpp
  SimsSDL/Core/LotScene.cpp
  SimsSDL/UI/OriginalUIStrings.cpp
  SimsSDL/UI/UITexture.cpp
  SimsSDL/UI/UIDraw.cpp
  SimsSDL/UI/UIOverlay.cpp
  SimsSDL/UI/SpeedControlOverlay.cpp
  SimsSDL/UI/OriginalGameplayOverlay.cpp
  SimsSDL/UI/OriginalGameplayOverlay.ClicksAndTooltips.cpp
  SimsSDL/UI/OriginalGameplayOverlay.LayoutAndParts.cpp
  SimsSDL/UI/OriginalDialogOverlay.cpp
  SimsSDL/UI/OriginalBuildOverlay.cpp
  SimsSDL/UI/RoofShapeIconArt.cpp
  SimsSDL/UI/OriginalBuyOverlay.cpp
  SimsSDL/UI/OriginalCatalogPopup.cpp
  SimsSDL/UI/OriginalHouseholdCreationOverlay.cpp
  SimsSDL/UI/OriginalOptionsPanelOverlay.cpp
  SimsSDL/UI/OriginalOutfitPickerOverlay.cpp
  SimsSDL/Core/CatalogAndPlacementModels.cpp
  SimsSDL/LiveUI.cpp
  SimsSDL/Client/SimulationBridge.cpp
  SimsSDL/Client/DirectState.cpp)
add_library(sims_sdl_content STATIC ${SIMS_SDL_CONTENT_SOURCES})
target_link_libraries(sims_sdl_content PUBLIC sims_simulation)

# The client needs SDL3; without it the server and tests still build.
find_package(SDL3 CONFIG QUIET)
if(SDL3_FOUND)
  file(GLOB_RECURSE SIMS_SDL_SOURCES CONFIGURE_DEPENDS SimsSDL/*.cpp)
  list(REMOVE_ITEM SIMS_SDL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/SimsSDL/Program.cpp)
  foreach(source ${SIMS_SDL_CONTENT_SOURCES})
    list(REMOVE_ITEM SIMS_SDL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/${source})
  endforeach()
  if(PLUMBOB_GL1 OR PLUMBOB_GLES1)
    list(REMOVE_ITEM SIMS_SDL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/SimsSDL/GL1Stub.cpp)
  else()
    list(REMOVE_ITEM SIMS_SDL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/SimsSDL/GL1.cpp)
  endif()
  target_link_libraries(sims_sdl_content PUBLIC SDL3::SDL3)
  add_library(sims_sdl STATIC ${SIMS_SDL_SOURCES})
  target_link_libraries(sims_sdl PUBLIC sims_sdl_content sims_simulation SDL3::SDL3)
  if(PLUMBOB_GLES1)
    target_link_libraries(sims_sdl PUBLIC ${GLESv1_CM_LIBRARY})
    target_compile_definitions(sims_sdl PUBLIC SIMS_HAS_GL1 SIMS_GLES1)
  elseif(PLUMBOB_GL1)
    find_package(OpenGL REQUIRED)
    target_link_libraries(sims_sdl PUBLIC OpenGL::GL)
    target_compile_definitions(sims_sdl PUBLIC SIMS_HAS_GL1)
  endif()
  target_compile_definitions(sims_sdl PRIVATE
    SIMS_SDL_SOURCE_SHADERS="${CMAKE_CURRENT_SOURCE_DIR}/plumbob-upstream/native/SimsSDL/Shaders")
  add_executable(SimsSDL SimsSDL/Program.cpp)
  target_link_libraries(SimsSDL PRIVATE sims_sdl)
  # The fixed-function ES build loads no shaders.
  if(NOT PLUMBOB_GLES1)
    # The shaders go beside the program, so that the two can be copied to another machine together.
    file(GLOB SIMS_SDL_SHADER_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/plumbob-upstream/native/SimsSDL/Shaders/*.spv)
    add_custom_target(sims_sdl_shaders
      COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:SimsSDL>/Shaders
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SIMS_SDL_SHADER_FILES} $<TARGET_FILE_DIR:SimsSDL>/Shaders
      VERBATIM)
    add_dependencies(SimsSDL sims_sdl_shaders)
  endif()
endif()

add_executable(SimsSimulation SimsSimulation/Program.cpp)
target_link_libraries(SimsSimulation PRIVATE sims_simulation)

# Loads a lot without a renderer and reports memory; ps2/build.sh builds the same program for the PS2.
# The indexes ps2/make_iso.py puts on the disc.
add_executable(sims_index tools/index/index.cpp tools/index/pictures.cpp tools/index/gsi.cpp tools/index/art.cpp)
target_link_libraries(sims_index PRIVATE sims_sdl_content sims_simulation)

add_executable(sims_bake tools/bake/bake.cpp)
target_link_libraries(sims_bake PRIVATE sims_simulation)

add_executable(sims_load ps2/main.cpp)
target_link_libraries(sims_load PRIVATE sims_simulation)

add_executable(sims_dump tools/oracle/sims_dump.cpp tools/oracle/world_dump.cpp
    tools/oracle/sound_dump.cpp tools/oracle/sim_dump.cpp tools/oracle/misc_dump.cpp tools/oracle/anim_dump.cpp tools/oracle/avatar_dump.cpp tools/oracle/catalog_art_dump.cpp tools/oracle/scene_dump.cpp tools/oracle/foundation_dump.cpp tools/oracle/roof_dump.cpp
    tools/oracle/cutaway_dump.cpp tools/oracle/sprite_parts_dump.cpp tools/oracle/voxel_dump.cpp tools/oracle/shelter_dump.cpp tools/oracle/lot_scene_dump.cpp tools/oracle/appearance_dump.cpp tools/oracle/catalog_pages_dump.cpp
    tools/oracle/panels_dump.cpp
    tools/oracle/audio_dump.cpp
    tools/oracle/profiles_dump.cpp
    tools/oracle/bootstrap_dump.cpp
    tools/oracle/neighborhood_dump.cpp)
target_link_libraries(sims_dump PRIVATE sims_simulation)
target_link_libraries(sims_dump PRIVATE sims_engine)

enable_testing()
file(GLOB_RECURSE SIMS_TEST_SOURCES CONFIGURE_DEPENDS SimsEngine.Tests/*.cpp)
add_executable(sims_tests ${SIMS_TEST_SOURCES})
target_link_libraries(sims_tests PRIVATE sims_sdl_content sims_simulation sims_engine)
target_include_directories(sims_tests SYSTEM PRIVATE third_party/doctest)
# The client's tests need its library.
if(SDL3_FOUND)
  target_link_libraries(sims_tests PRIVATE sims_sdl)
  target_compile_definitions(sims_tests PRIVATE SIMS_SDL_TESTS)
endif()
# doctest includes <ciso646>, which libstdc++ 16 flags in C++20.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(sims_tests PRIVATE "-Wno-error=#warnings")
endif()
add_test(NAME sims_tests COMMAND sims_tests)
