# Optional SDK integration. No package installation, machine configuration
# changes or downloads are performed. The original SDK tree is read-only.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    message(FATAL_ERROR "These PhysX binaries require Linux x86-64")
endif()

find_package(Threads REQUIRED)
set(px_prefix "${DAO_PHYSX_ROOT}/usr")
set(px_headers "${px_prefix}/include/PhysX/v2.8.3")
set(px_lib "${px_prefix}/lib/PhysX/v2.8.3")
set(nxustream "${px_headers}/Tools/NxuStream2")
set(px_private "${CMAKE_CURRENT_BINARY_DIR}/physics")
set(px_runtime "${px_private}/v2.8.3")
file(MAKE_DIRECTORY "${px_runtime}" "${px_private}/profile")
function(px_library source dest)
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "Missing Linux PhysX library ${source}")
    endif()
    file(CREATE_LINK "${source}" "${px_runtime}/${dest}" SYMBOLIC)
endfunction()
px_library("${px_prefix}/lib/libPhysXLoader.so.1" libPhysXLoader.so.1)
px_library("${px_lib}/libNxCharacter.so" libNxCharacter.so.1)
foreach(lib PhysXCore NxCooking)
    px_library("${px_lib}/lib${lib}.so.1" "lib${lib}.so.1")
    px_library("${px_lib}/lib${lib}.so.1" "lib${lib}.so")
endforeach()
# The 2010 loader resolves plug-ins using $HOME/.PhysX.conf.
file(WRITE "${px_private}/profile/.PhysX.conf"
    "<?xml version=\"1.0\" ?>\n<PhysXConfig>\n<PhysXCorePath>${px_private}</PhysXCorePath>\n"
    "<PhysXIncludePath>${px_prefix}/include/PhysX</PhysXIncludePath>\n</PhysXConfig>\n")

add_library(dao_physx INTERFACE)
target_compile_features(dao_physx INTERFACE cxx_std_17)
target_compile_definitions(dao_physx INTERFACE LINUX=1 NX64=1)
foreach(sdk Foundation Physics PhysXLoader NxCharacter Cooking)
    target_include_directories(dao_physx SYSTEM INTERFACE "${px_headers}/SDKs/${sdk}/include")
endforeach()
target_include_directories(dao_physx SYSTEM INTERFACE "${nxustream}")
target_link_libraries(dao_physx INTERFACE
    "${px_runtime}/libNxCharacter.so.1"
    "${px_runtime}/libNxCooking.so.1"
    "${px_runtime}/libPhysXLoader.so.1"
    ${CMAKE_DL_LIBS} Threads::Threads)

# NXU is the SDK's binary scene serializer. Compile the supplied Linux sources.
file(GLOB nxu_files CONFIGURE_DEPENDS "${nxustream}/NXU_*.cpp")
if(NOT EXISTS "${nxustream}/NXU_helper.cpp")
    message(FATAL_ERROR "Missing NxuStream2 sources in the Linux PhysX development kit")
endif()
add_library(dao_nxu STATIC ${nxu_files})
target_link_libraries(dao_nxu PUBLIC dao_physx)
target_compile_options(dao_nxu PRIVATE -fno-strict-aliasing -ffp-contract=off)
set_target_properties(dao_nxu PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../source")
set(probes "${CMAKE_CURRENT_SOURCE_DIR}/../probes")
add_library(dao_streams STATIC
    "${engine_root}/src/Physics/MemoryStream.cpp"
    "${engine_root}/src/Physics/MemoryReadStream.cpp"
    "${engine_root}/src/Physics/MemoryWriteStream.cpp")
target_include_directories(dao_streams PUBLIC "${engine_root}/include")
target_compile_definitions(dao_streams PRIVATE DAO_PHYSICS_STREAMS_ONLY)
target_link_libraries(dao_streams PUBLIC dao_physx)

if(BUILD_TESTING)
    find_package(Python3 3.9 COMPONENTS Interpreter REQUIRED)
    add_custom_command(OUTPUT "${px_private}/cloth_output.inl"
        COMMAND "${Python3_EXECUTABLE}" -B -c
            "import game_units, pathlib, sys; game_units.cloth_output(pathlib.Path(sys.argv[1]))" "${px_private}"
        WORKING_DIRECTORY "${probes}"
        DEPENDS "${engine_root}/src/Physics/PhysicsNxConversions.cpp" "${probes}/game_units.py"
        VERBATIM)

    foreach(test areas meshes game_meshes cloth)
        if(test STREQUAL game_meshes)
            add_executable(dao_${test} "${probes}/meshes.cpp")
            target_compile_definitions(dao_${test} PRIVATE DAO_GAME_STREAMS)
        else()
            add_executable(dao_${test} "${probes}/${test}.cpp")
        endif()
        target_include_directories(dao_${test} PRIVATE "${px_private}")
        target_link_libraries(dao_${test} PRIVATE dao_streams dao_nxu)
        target_compile_options(dao_${test} PRIVATE -ffp-contract=off -fno-strict-aliasing)
    endforeach()
    target_sources(dao_cloth PRIVATE "${px_private}/cloth_output.inl")
    if(DAO_PHYSICS_INPUTS)
        set(DAO_PHYSICS_CONTROL "" CACHE PATH "Optional Windows x64 comparison CSV directory")
        function(px_check name target)
            add_test(NAME "${name}" COMMAND "dao_${target}" ${ARGN})
            set_tests_properties("${name}" PROPERTIES TIMEOUT 180
                ENVIRONMENT "HOME=${px_private}/profile" WORKING_DIRECTORY "${px_private}")
        endfunction()
        file(GLOB layouts CONFIGURE_DEPENDS "${DAO_PHYSICS_INPUTS}/area*.bin")
        if(NOT layouts OR NOT EXISTS "${DAO_PHYSICS_INPUTS}/meshes.bin")
            message(FATAL_ERROR "Expected areas and meshes from probes/game_data.py")
        endif()
        set(area_tests)
        foreach(layout IN LISTS layouts)
            get_filename_component(name "${layout}" NAME_WE)
            list(APPEND area_tests "${name}")
            set(reference)
            if(DAO_PHYSICS_CONTROL)
                set(reference "${DAO_PHYSICS_CONTROL}/${name}.csv")
            endif()
            px_check("${name}" areas "${layout}" "${name}.csv" ${reference})
        endforeach()
        foreach(name meshes game_meshes cloth)
            px_check(${name} ${name} "${DAO_PHYSICS_INPUTS}/meshes.bin" "${name}.csv")
        endforeach()
        add_test(NAME stream_equivalence COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${px_private}/meshes.csv" "${px_private}/game_meshes.csv")
        set_tests_properties(stream_equivalence PROPERTIES DEPENDS "meshes;game_meshes")
        if(DAO_PHYSICS_CONTROL)
            add_test(NAME compare_physics COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_physics.py"
                "${DAO_PHYSICS_INPUTS}" "${DAO_PHYSICS_CONTROL}" "${px_private}")
            set_tests_properties(compare_physics PROPERTIES DEPENDS "${area_tests};meshes;cloth")
        endif()
    endif()
endif()
