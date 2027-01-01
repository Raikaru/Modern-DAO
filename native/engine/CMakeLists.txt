# Native x86-64 game. Keep its ABI compatibility definitions isolated from
# the Vulkan scene, the SDK serializer and all other independent libraries.
option(DAO_CAMPAIGN_BOX3D_AUDIT "Compare static campaign rays with Box3D without driving gameplay" OFF)
# Keep existing cache selections and reference-only configurations usable.
# The live observer specifically needs PhysX driving the original scene.
set(default_physics BOX3D)
if(DAO_CAMPAIGN_BOX3D_AUDIT OR (TARGET dao_nxu AND NOT TARGET dao_collision))
    set(default_physics PHYSX)
endif()
set(DAO_CAMPAIGN_PHYSICS "${default_physics}" CACHE STRING "Campaign physics provider (BOX3D or PHYSX)")
set_property(CACHE DAO_CAMPAIGN_PHYSICS PROPERTY STRINGS BOX3D PHYSX)
if(NOT DAO_WINDOW OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "DAO_ENGINE needs Clang and SDL2 (DAO_WINDOW) on x86-64 Linux or MinGW")
endif()
if(DAO_CAMPAIGN_PHYSICS STREQUAL "BOX3D")
    if(NOT TARGET dao_collision)
        message(FATAL_ERROR "The Box3D campaign requires DAO_BOX3D_ROOT")
    endif()
    set(campaign_physics dao_collision)
elseif(DAO_CAMPAIGN_PHYSICS STREQUAL "PHYSX")
    if(NOT TARGET dao_nxu)
        message(FATAL_ERROR "The PhysX reference requires DAO_PHYSX_ROOT")
    endif()
    set(campaign_physics dao_nxu)
else()
    message(FATAL_ERROR "Choose PHYSX or BOX3D for DAO_CAMPAIGN_PHYSICS")
endif()
message(STATUS "Campaign physics provider ${DAO_CAMPAIGN_PHYSICS}")

option(DAO_PUBLIC_EASTL "The SDK holds public EASTL 3.02.01, not the pinned kit" OFF)
set(DAO_ENGINE_SDK "" CACHE PATH "Local root with fmod, eastl and tinyxml from the port kit")
foreach(file fmod/fmod_event.hpp eastl/EASTL/vector.h tinyxml/tinyxml.h)
    if(NOT EXISTS "${DAO_ENGINE_SDK}/${file}")
        message(FATAL_ERROR "Missing ${file} in DAO_ENGINE_SDK")
    endif()
endforeach()
find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
find_package(JPEG REQUIRED)
if(DAO_ENGINE_VULKAN)
    set(game_graphics dao_game_vulkan)
    set(game_headers "${CMAKE_CURRENT_SOURCE_DIR}/vulkan/api" "${CMAKE_CURRENT_BINARY_DIR}/vulkan/declarations")
else()
    # A reconfigured build must use the requested DXVK installation for both
    # headers and runtime. Never pair a new prefix with a cached system library.
    if(DAO_DXVK_ROOT)
        unset(DXVK_HEADERS CACHE)
        unset(DXVK_D3D9 CACHE)
        set(DXVK_HEADERS "${DAO_DXVK_ROOT}/include/dxvk")
        set(DXVK_D3D9 "${DAO_DXVK_ROOT}/lib/libdxvk_d3d9.so")
        if(NOT EXISTS "${DXVK_HEADERS}/d3d9.h" OR NOT EXISTS "${DXVK_D3D9}")
            message(FATAL_ERROR "DAO_DXVK_ROOT must contain include/dxvk/d3d9.h and lib/libdxvk_d3d9.so")
        endif()
    else()
        find_path(DXVK_HEADERS d3d9.h PATH_SUFFIXES dxvk REQUIRED)
        find_library(DXVK_D3D9 dxvk_d3d9 REQUIRED)
    endif()
    set(game_headers "${DXVK_HEADERS}")
    set(game_graphics "${DXVK_D3D9}")
endif()
find_path(STB_HEADERS stb/stb_image_resize.h REQUIRED)
if(WIN32)
    # MSYS2 ships stb as headers only.
    set(STB_LIB "")
    set(DAO_STB_IMPLEMENTATION "${CMAKE_CURRENT_BINARY_DIR}/stb.c")
    file(WRITE "${DAO_STB_IMPLEMENTATION}"
        "#define STB_IMAGE_IMPLEMENTATION\n#define STB_IMAGE_WRITE_IMPLEMENTATION\n"
        "#define STB_IMAGE_RESIZE_IMPLEMENTATION\n#define STB_DXT_IMPLEMENTATION\n"
        "#include <stb/stb_image.h>\n#include <stb/stb_image_write.h>\n"
        "#include <stb/stb_image_resize.h>\n#include <stb/stb_dxt.h>\n")
    enable_language(C)
else()
    find_library(STB_LIB stb REQUIRED)
endif()
find_path(AV_HEADERS libavcodec/avcodec.h REQUIRED)
foreach(lib avcodec avformat avutil)
    find_library(${lib}_LIB ${lib} REQUIRED)
endforeach()

# The original TinyXML sources are supplied separately. Do not apply the
# engine PCH to them or use the engine allocator in shared libraries.
set(xml "${DAO_ENGINE_SDK}/tinyxml")
add_library(dao_tinyxml STATIC "${xml}/tinyxml.cpp" "${xml}/tinyxmlerror.cpp"
    "${xml}/tinyxmlparser.cpp" "${xml}/tinystr.cpp")
target_compile_features(dao_tinyxml PRIVATE cxx_std_17)

set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT EXISTS "${root}/source/.prepared")
    message(FATAL_ERROR "source/ is not prepared. Run: git submodule update --init && python scripts/prepare_source.py")
endif()
set(sdk "${DAO_ENGINE_SDK}/fmod")
# Built-in DLC archive passwords live in the original 32-bit DAOrigins.exe.
# Read them from the user's own copy at build time; never store them here.
set(DAO_ORIGINAL_EXE "" CACHE FILEPATH "Original 32-bit DAOrigins.exe used to extract built-in DLC archive passwords")
if(DAO_ORIGINAL_EXE)
    if(NOT EXISTS "${DAO_ORIGINAL_EXE}")
        message(FATAL_ERROR "DAO_ORIGINAL_EXE does not exist: ${DAO_ORIGINAL_EXE}")
    endif()
else()
    set(_dao_original_candidates)
    if(DAO_GAME_ROOT)
        list(APPEND _dao_original_candidates
            "${DAO_GAME_ROOT}/bin_ship/DAOrigins.original.exe"
            "${DAO_GAME_ROOT}/bin_ship/daorigins.exe"
            "${DAO_GAME_ROOT}/bin_ship/DAOrigins.exe")
    endif()
    if(DEFINED ENV{DAO_ORIGINAL_EXE} AND NOT "$ENV{DAO_ORIGINAL_EXE}" STREQUAL "")
        list(INSERT _dao_original_candidates 0 "$ENV{DAO_ORIGINAL_EXE}")
    endif()
    foreach(_candidate IN LISTS _dao_original_candidates)
        if(EXISTS "${_candidate}")
            set(DAO_ORIGINAL_EXE "${_candidate}")
            break()
        endif()
    endforeach()
endif()
set(dao_dlc_keys "${CMAKE_CURRENT_BINARY_DIR}/dlc_keys.cpp")
if(DAO_ORIGINAL_EXE)
    set(_dao_dlc_key_args --exe "${DAO_ORIGINAL_EXE}")
    set(_dao_dlc_key_deps "${DAO_ORIGINAL_EXE}")
else()
    set(_dao_dlc_key_args --zero)
    set(_dao_dlc_key_deps)
    message(WARNING "DAO_ORIGINAL_EXE is not set; encrypted DLC add-ins will stay locked")
endif()
add_custom_command(OUTPUT "${dao_dlc_keys}"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../tools/extract_dlc_keys.py"
            --source-root "${root}" ${_dao_dlc_key_args} "${dao_dlc_keys}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../tools/extract_dlc_keys.py"
            "${root}/source/src/Online/OnlineFeatures.cpp" ${_dao_dlc_key_deps} VERBATIM)
# The icon and version details also come from the user's own original exe.
set(dao_exe_resources "")
if(WIN32 AND DAO_ORIGINAL_EXE)
    find_program(DAO_WINDRES NAMES windres llvm-windres REQUIRED)
    set(dao_exe_resources "${CMAKE_CURRENT_BINARY_DIR}/original_resources.o")
    add_custom_command(OUTPUT "${dao_exe_resources}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../tools/extract_exe_resources.py"
                "${DAO_ORIGINAL_EXE}" "${CMAKE_CURRENT_BINARY_DIR}/original_resources.res"
        COMMAND "${DAO_WINDRES}" -J res -O coff
                "${CMAKE_CURRENT_BINARY_DIR}/original_resources.res" "${dao_exe_resources}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../tools/extract_exe_resources.py" "${DAO_ORIGINAL_EXE}" VERBATIM)
endif()
if(WIN32)
    # Real sound through the user's FMOD Ex 4.24 SDK: headers in fmod, the
    # x64 import libraries in fmod/lib. Its DLLs go next to the game.
    set(audio_sources "${CMAKE_CURRENT_BINARY_DIR}/live_audio.cpp")
    add_custom_command(OUTPUT "${audio_sources}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/live_audio.py" "${sdk}" "${audio_sources}"
        DEPENDS live_audio.py "${root}/backends/fmod_plan.py" "${root}/evidence/amd64-api.csv"
            "${sdk}/fmod.hpp" "${sdk}/fmod_event.hpp" VERBATIM)
    set(audio_libraries "${sdk}/lib/fmodex64_vc.lib" "${sdk}/lib/fmod_event64.lib")
else()
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/offline_audio.inl")
    add_custom_command(OUTPUT "${generated}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/offline_audio.py" "${sdk}" "${generated}"
        DEPENDS offline_audio.py "${root}/backends/fmod_plan.py" "${root}/evidence/amd64-api.csv"
            "${sdk}/fmod.hpp" "${sdk}/fmod_event.hpp" VERBATIM)
    set(audio_sources audio.cpp "${generated}")
endif()

# Omit standalone PCH creators, a translation unit included by FeslCore,
# Windows-only drivers, online transport, LCD support and the XML authoring tool.
file(GLOB_RECURSE game CONFIGURE_DEPENDS "${root}/source/src/*.cpp")
list(FILTER game EXCLUDE REGEX "(PCH|/FeslCore/IntrusiveList)[.]cpp$")
list(FILTER game EXCLUDE REGEX "/ThirdParty_(AMDMultiGPU|ATL|NVAPI|LogitechLCD)/")
list(FILTER game EXCLUDE REGEX "/App/(CKeyboardLCD|PlatformWin32|WinMain)[.]cpp$")
list(FILTER game EXCLUDE REGEX "/Physics/PHYToXMLBuilder[.]cpp$")
if(DAO_CAMPAIGN_PHYSICS STREQUAL "BOX3D")
    # Keep the game-side interfaces, .phy reader, prototypes, world tick
    # and trigger consumers. Replace only the provider implementations.
    list(FILTER game EXCLUDE REGEX "/ThirdParty_PhysX/")
    list(FILTER game EXCLUDE REGEX "/Physics/(Physics(Actor|Cloth|ContactReport|ControllerBox|Manager|Nx.*|ParticleActor|Scene|Trigger|UserRecord)|Memory(Read|Write)Stream|Joint)[.]cpp$")
endif()
list(FILTER game EXCLUDE REGEX "/ThirdParty_Scaleform/(GAtomic|GFxMovieRootKoreanIME|GThreadsWin32)[.]cpp$")
list(FILTER game EXCLUDE REGEX "/ThirdParty_DirtySDK/(DirtyLibWin|DirtyNet|DirtyNetWin|NetConn|NetConnLocalAddr|ProtoSSL|ProtoUpnp)[.]cpp$")
list(LENGTH game game_count)
message(STATUS "Building ${game_count} engine translation units for Linux")

add_executable(dao_game ${game} ${dao_dlc_keys} ${audio_sources} ${dao_exe_resources} linuxmain.cpp platform_shared.cpp
    threads.cpp delete.cpp offline.cpp visibility.cpp shader.cpp d3dx.cpp movie.cpp)
set_property(SOURCE "${dao_dlc_keys}" PROPERTY SKIP_PRECOMPILE_HEADERS ON)
target_compile_features(dao_game PRIVATE cxx_std_17)
if(DAO_CAMPAIGN_PHYSICS STREQUAL "BOX3D")
    target_compile_definitions(dao_game PRIVATE DAO_ENGINE_BOX3D)
    if(NOT WIN32)
        target_compile_definitions(dao_game PRIVATE LINUX=1)
    endif()
    target_include_directories(dao_game BEFORE PRIVATE box/api)
    target_sources(dao_game PRIVATE
        box/actors.cpp box/cloth.cpp box/constraints.cpp box/controllers.cpp box/emitters.cpp
        box/events.cpp box/geometry.cpp box/manager.cpp box/opf.cpp box/scene.cpp box/scene_queries.cpp)
    if(BUILD_TESTING)
        add_executable(dao_portable_opf ../tests/portable_opf.cpp box/opf.cpp)
        target_include_directories(dao_portable_opf PRIVATE . "${xml}")
        target_link_libraries(dao_portable_opf PRIVATE dao_collision dao_tinyxml)
        add_test(NAME portable_opf COMMAND dao_portable_opf)
        if(DAO_GAME_ROOT)
            add_test(NAME portable_opf_assets COMMAND "${Python3_EXECUTABLE}" -B
                "${root}/native/tests/opf_assets.py" "${DAO_GAME_ROOT}" "$<TARGET_FILE:dao_portable_opf>")
        endif()
    endif()
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/campaign-physics.txt" CONTENT "${DAO_CAMPAIGN_PHYSICS}\n")
option(DAO_CONTROLLER_RECORD "Enable opt-in capture of controller moves for offline replay" OFF)
if(DAO_CONTROLLER_RECORD)
    if(DAO_CAMPAIGN_PHYSICS STREQUAL "BOX3D")
        set(controller_sources box/controllers.cpp box/scene.cpp)
    else()
        set(controller_sources "${root}/source/src/Physics/PhysicsControllerBox.cpp"
            "${root}/source/src/Physics/PhysicsScene.cpp")
    endif()
    set_property(SOURCE ${controller_sources} APPEND PROPERTY COMPILE_DEFINITIONS DAO_CONTROLLER_RECORD)
endif()
option(DAO_PHYSICS_BINDING_TEST "Include a headless test of the selected campaign physics provider" OFF)
if(DAO_PHYSICS_BINDING_TEST)
    target_sources(dao_game PRIVATE ../tests/campaign_binding.cpp)
    set_property(SOURCE linuxmain.cpp APPEND PROPERTY COMPILE_DEFINITIONS DAO_PHYSICS_BINDING_TEST)
    if(BUILD_TESTING)
        add_test(NAME campaign_physics_binding COMMAND dao_game --physics-binding-check)
        if(DAO_CAMPAIGN_PHYSICS STREQUAL "PHYSX")
            set_tests_properties(campaign_physics_binding PROPERTIES ENVIRONMENT "HOME=${px_private}/profile")
        endif()
    endif()
endif()
if(BUILD_TESTING AND CMAKE_GENERATOR STREQUAL "Ninja")
    add_test(NAME campaign_physics_dependencies COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/../tools/physics_audit.py" --build "${CMAKE_BINARY_DIR}")
endif()
if(DAO_CAMPAIGN_BOX3D_AUDIT)
    if(NOT DAO_CAMPAIGN_PHYSICS STREQUAL "PHYSX")
        message(FATAL_ERROR "The Box3D observer requires the PhysX reference")
    endif()
    if(NOT TARGET dao_collision)
        message(FATAL_ERROR "DAO_CAMPAIGN_BOX3D_AUDIT needs DAO_BOX3D_ROOT")
    endif()
    target_sources(dao_game PRIVATE box3d_audit.cpp)
    set_property(SOURCE "${root}/source/src/Physics/PhysicsScene.cpp" APPEND
        PROPERTY COMPILE_DEFINITIONS DAO_CAMPAIGN_BOX3D_AUDIT)
    target_link_libraries(dao_game PRIVATE dao_collision)
endif()
option(DAO_CAMPAIGN_SCENARIOS "Enable the opt-in Denerim benchmark in the Linux game" OFF)
option(DAO_CAMPAIGN_TRACE "Enable unscored game-thread timings for Denerim" OFF)
if(DAO_CAMPAIGN_TRACE)
    if(NOT DAO_CAMPAIGN_SCENARIOS)
        message(FATAL_ERROR "DAO_CAMPAIGN_TRACE requires DAO_CAMPAIGN_SCENARIOS")
    endif()
    # Isolate the probes so toggling them only rebuilds these translation units.
    foreach(unit App/EclipseGame_Main Rendering/LodManager Rendering/IGraphicsInternal
                 Physics/PhysicsScene Animation/AnimModelLods World/EclipseUmbraScene
                 Rendering/ThreadedGraphicsDriver Rendering/RenderCommandProcessorTask)
        set_property(SOURCE "${root}/source/src/${unit}.cpp" APPEND PROPERTY
            COMPILE_DEFINITIONS DAO_CAMPAIGN_TRACE)
    endforeach()
    if(DAO_CAMPAIGN_PHYSICS STREQUAL "BOX3D")
        set_property(SOURCE box/scene.cpp APPEND PROPERTY COMPILE_DEFINITIONS DAO_CAMPAIGN_TRACE)
        set_property(SOURCE ../physics/world.cpp TARGET_DIRECTORY dao_collision
            APPEND PROPERTY COMPILE_DEFINITIONS DAO_BOX3D_STEP_TRACE)
    endif()
endif()
if(DAO_CAMPAIGN_SCENARIOS)
    target_sources(dao_game PRIVATE ../benchmarks/campaign/scenario.cpp)
    target_compile_definitions(dao_game PRIVATE DAO_CAMPAIGN_SCENARIOS)
endif()
if(DAO_ENGINE_VULKAN)
    target_compile_definitions(dao_game PRIVATE DAO_ENGINE_VULKAN)
endif()
target_compile_definitions(dao_game PRIVATE DAO_LINUX_ENGINE _M_X64=100 _WIN64=1)
target_include_directories(dao_game PRIVATE compat . "${CMAKE_CURRENT_BINARY_DIR}" "${root}/source/include")
target_include_directories(dao_game SYSTEM PRIVATE ${game_headers} "${sdk}" "${xml}"
    "${DAO_ENGINE_SDK}/eastl" "${STB_HEADERS}" "${AV_HEADERS}")
target_precompile_headers(dao_game PRIVATE compat/prefix.h)
target_compile_options(dao_game PRIVATE -fms-extensions -fdeclspec -ffp-contract=off
    -fno-strict-aliasing -ffunction-sections -fdata-sections
    -Wno-address-of-temporary -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack
    -Wno-deprecated-declarations -Wno-inconsistent-missing-override -Wno-unknown-pragmas)
target_link_libraries(dao_game PRIVATE dao_trees ${campaign_physics} dao_tinyxml
    SDL2::SDL2 glm::glm "${game_graphics}" EXPAT::EXPAT JPEG::JPEG ZLIB::ZLIB "${STB_LIB}"
    "${avformat_LIB}" "${avcodec_LIB}" "${avutil_LIB}")
if(WIN32)
    target_sources(dao_game PRIVATE "${DAO_STB_IMPLEMENTATION}")
    set_property(SOURCE "${DAO_STB_IMPLEMENTATION}" PROPERTY SKIP_PRECOMPILE_HEADERS ON)
    target_compile_definitions(dao_game PRIVATE NOMINMAX)
    if(DAO_PUBLIC_EASTL)
        target_compile_definitions(dao_game PRIVATE DAO_PUBLIC_EASTL)
    endif()
    target_link_libraries(dao_game PRIVATE ws2_32 winmm ${audio_libraries})
    # lld, not GNU ld: the latter left references to unused template code.
    # No console window, as with the original.
    target_link_options(dao_game PRIVATE -fuse-ld=lld -mwindows "LINKER:--gc-sections" "LINKER:--stack,8388608")
else()
    # The game overrides operator new/delete. Keep these local to the executable.
    set(exports "${CMAKE_CURRENT_SOURCE_DIR}/local.exports")
    target_link_options(dao_game PRIVATE "LINKER:--gc-sections" "LINKER:--version-script=${exports}")
    set_property(TARGET dao_game APPEND PROPERTY LINK_DEPENDS "${exports}")
endif()

# The checks below build against the Linux host.
if(BUILD_TESTING AND NOT WIN32)
    target_sources(dao_game PRIVATE ../tests/material_ranges.cpp ../tests/campaign_lookups.cpp)
    set_property(SOURCE linuxmain.cpp APPEND PROPERTY COMPILE_DEFINITIONS DAO_CAMPAIGN_CPU_TESTS)
    add_test(NAME campaign_material_ranges COMMAND dao_game --material-range-check)
    foreach(objects 0 1)
        foreach(archives 0 1)
            set(lookup_test campaign_lookups_${objects}_${archives})
            add_test(NAME ${lookup_test} COMMAND dao_game --campaign-lookup-check)
            set_tests_properties(${lookup_test} PROPERTIES
                ENVIRONMENT "DAO_OBJECT_LOOKUP=${objects};DAO_ARCHIVE_SWEEP=${archives};DAO_MATERIAL_PLAN=1")
        endforeach()
    endforeach()

    if(DAO_CAMPAIGN_SCENARIOS)
        add_test(NAME campaign_denerim COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/../benchmarks/campaign/test_denerim.py")
        add_test(NAME campaign_box3d_report COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/../benchmarks/campaign/test_box3d.py")
        add_test(NAME campaign_physics_report COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/../benchmarks/campaign/test_physics_report.py")
    endif()
    add_test(NAME engine_launcher COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/game_launcher.py")

    # Build the adapters with the game's ABI. The fixtures do not require an
    # SDL window, Vulkan device, running game, or any Windows helper.
    function(host_check name)
        add_executable(${name} ${ARGN})
        target_compile_features(${name} PRIVATE cxx_std_17)
        target_compile_definitions(${name} PRIVATE DAO_LINUX_ENGINE _M_X64=100 _WIN64=1 LINUX=1)
        if(DAO_CAMPAIGN_PHYSICS STREQUAL "PHYSX")
            target_compile_definitions(${name} PRIVATE NX64=1)
        endif()
        target_include_directories(${name} PRIVATE compat . "${root}/source/include")
        target_include_directories(${name} SYSTEM PRIVATE ${game_headers} "${AV_HEADERS}")
        target_compile_options(${name} PRIVATE -fms-extensions -fdeclspec -Wno-ignored-attributes
            -include "${CMAKE_CURRENT_SOURCE_DIR}/compat/prefix.h")
    endfunction()
    set(core "${root}/source/src/Core")
    host_check(engine_queue "${root}/tests/phase5/engine_core.cpp"
        "${core}/AtomicInt.cpp" "${core}/Event.cpp" "${core}/Mutex.cpp" "${core}/Semaphore.cpp")
    add_test(NAME engine_queue COMMAND engine_queue)
    host_check(engine_pool ../tests/game_pool.cpp
        "${core}/Pool.cpp" "${core}/ScopedLock.cpp" "${core}/Mutex.cpp")
    add_test(NAME engine_pool COMMAND engine_pool)
    set_tests_properties(engine_queue engine_pool PROPERTIES TIMEOUT 30)
    host_check(engine_scene_updates ../tests/scene_updates.cpp)
    add_test(NAME engine_scene_updates COMMAND engine_scene_updates)
    set_tests_properties(engine_scene_updates PROPERTIES TIMEOUT 30)
    host_check(engine_asset_lookup ../tests/asset_lookup.cpp)
    add_test(NAME engine_asset_lookup COMMAND engine_asset_lookup)
    host_check(engine_material_bindings ../tests/material_bindings.cpp)
    add_test(NAME engine_material_bindings COMMAND engine_material_bindings)
    host_check(engine_poses ../tests/game_poses.cpp)
    target_compile_options(engine_poses PRIVATE -ffp-contract=off)
    add_test(NAME engine_poses COMMAND engine_poses)
    host_check(engine_formats ../tests/game_formats.cpp shader.cpp)
    add_test(NAME engine_formats COMMAND engine_formats)
    host_check(engine_visibility_planes ../tests/visibility_planes.cpp)
    target_link_libraries(engine_visibility_planes PRIVATE glm::glm)
    target_compile_options(engine_visibility_planes PRIVATE -ffp-contract=off)
    add_test(NAME engine_visibility_planes COMMAND engine_visibility_planes)
    host_check(engine_visibility ../../backends/test_visibility.cpp visibility.cpp)
    target_link_libraries(engine_visibility PRIVATE glm::glm)
    add_test(NAME engine_visibility COMMAND engine_visibility "${CMAKE_CURRENT_BINARY_DIR}/visibility.csv")
    add_test(NAME engine_visibility_options
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tests/visibility_options.py"
                $<TARGET_FILE:engine_visibility>)

    host_check(engine_movie ../tests/game_movie.cpp movie.cpp)
    target_link_libraries(engine_movie PRIVATE SDL2::SDL2 "${avformat_LIB}" "${avcodec_LIB}" "${avutil_LIB}")
    set(DAO_GAME_ROOT "" CACHE PATH "Root containing the PC game's modules and packages")
    if(DAO_GAME_ROOT)
        foreach(dir "packages/core" "modules/single player")
            file(GLOB movies CONFIGURE_DEPENDS "${DAO_GAME_ROOT}/${dir}/data/movies/*.bik")
            foreach(path IN LISTS movies)
                get_filename_component(clip "${path}" NAME_WE)
                if(clip MATCHES "^(dragon_age_ea_logo|dragon_age_main|game_intro_head2?|dalish_elf_intro|hn_intro_pt01|bhmcs_intro)$")
                    add_test(NAME "engine_movie_${clip}" COMMAND engine_movie "${path}")
                    set_tests_properties("engine_movie_${clip}" PROPERTIES TIMEOUT 180)
                endif()
            endforeach()
        endforeach()
    endif()
endif()
