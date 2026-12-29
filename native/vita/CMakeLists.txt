cmake_minimum_required(VERSION 3.22)
project(DAOPhysicsSmoke VERSION 1.0 LANGUAGES C CXX)

if(NOT DAO_BOX3D_ROOT)
    message(FATAL_ERROR "Set DAO_BOX3D_ROOT to a local Box3D checkout")
endif()
if(DAO_PHYSX_ROOT)
    message(FATAL_ERROR "Use a clean, Box3D-only build directory for the offline smoke test")
endif()

# Enter the native project in CPU-only mode. Its collision.cmake owns all
# solver sources, options and include paths for both platforms.
set(DAO_PHYSICS_ONLY ON)
set(BUILD_TESTING OFF)
set(BUILD_SHARED_LIBS OFF)
option(BOX3D_DISABLE_SIMD "Use the same scalar Box3D kernels as ARMv7" ON)
add_subdirectory(.. native-cpu EXCLUDE_FROM_ALL)
get_directory_property(box_revision DIRECTORY .. DEFINITION box_revision)

add_executable(dao_physics_smoke main.cpp)
target_link_libraries(dao_physics_smoke PRIVATE dao_collision)
target_compile_definitions(dao_physics_smoke PRIVATE
    DAO_BOX_REVISION="${box_revision}" DAO_BOX_SCALAR=$<BOOL:${BOX3D_DISABLE_SIMD}>)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(dao_physics_smoke PRIVATE -Wall -Wextra -Wpedantic -ffp-contract=off)
endif()

if(VITA OR CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi")
    include("${VITASDK}/share/vita.cmake")
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    target_compile_definitions(dao_physics_smoke PRIVATE DAO_VITA)
    target_sources(dao_physics_smoke PRIVATE vita.cpp)
    target_link_libraries(dao_physics_smoke PRIVATE
        SceCtrl_stub SceDisplay_stub SceIofilemgr_stub SceSysmem_stub SceProcessmgr_stub m)
    set(art "${CMAKE_CURRENT_BINARY_DIR}")
    add_custom_command(OUTPUT "${art}/icon0.png" "${art}/bg.png" "${art}/startup.png"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/livearea.py" "${art}"
        DEPENDS livearea.py VERBATIM)
    set(notices "${DAO_BOX3D_ROOT}/LICENSE" licenses/box3d.txt)
    foreach(name IN ITEMS SOURCES box3d-components gcc-gpl gcc-exception newlib libgloss vita-headers)
        list(APPEND notices licenses/${name}.txt licenses/${name}.txt)
    endforeach()
    vita_create_self(eboot.bin dao_physics_smoke)
    vita_create_vpk(dao-physics.vpk DAOP60001 eboot.bin VERSION 01.00 NAME "DAO Physics"
        FILE "${art}/icon0.png" sce_sys/icon0.png
        FILE "${art}/bg.png" sce_sys/livearea/contents/bg.png
        FILE "${art}/startup.png" sce_sys/livearea/contents/startup.png
        FILE template.xml sce_sys/livearea/contents/template.xml
        FILE ${notices})
else()
    enable_testing()
    add_test(NAME physics_smoke COMMAND dao_physics_smoke "${CMAKE_CURRENT_BINARY_DIR}/results.csv")
    set_tests_properties(physics_smoke PROPERTIES TIMEOUT 60)
    find_package(Python3 3.8 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME physics_smoke_csv COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/test_csv.py" "$<TARGET_FILE:dao_physics_smoke>"
            "${box_revision}" "$<BOOL:${BOX3D_DISABLE_SIMD}>")
        set_tests_properties(physics_smoke_csv PROPERTIES TIMEOUT 120)
    endif()
endif()
