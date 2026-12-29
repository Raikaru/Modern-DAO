cmake_minimum_required(VERSION 3.22)
project(DAOVitaCompanion LANGUAGES C)
option(TRAIL_ARM_SHELL_TEST "Run the Vita startup code against ARM Linux test services" OFF)
option(TRAIL_USB "Use the VitaCompanion 1.13 USB serial provider instead of Wi-Fi" OFF)
set(TRAIL_PUBLISHER "" CACHE STRING "Public Ed25519 publisher key, 64 hex characters")
set(MONOCYPHER_ROOT "" CACHE PATH "Source directory of Monocypher 4.0.3, without /src")

function(check_source file digest)
    file(SHA256 "${MONOCYPHER_ROOT}/src/${file}" found)
    if(NOT found STREQUAL digest)
        message(FATAL_ERROR "Use unmodified Monocypher 4.0.3 (${file})")
    endif()
endfunction()
check_source(monocypher.h fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3)
check_source(monocypher.c f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123)
check_source(optional/monocypher-ed25519.c ce0d2f8e32ca8f66398ba5b3456cc74327c3eff14e7b950ce7d57be9025cc453)
check_source(optional/monocypher-ed25519.h 3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce)

string(LENGTH "${TRAIL_PUBLISHER}" size)
if(NOT size EQUAL 64 OR NOT TRAIL_PUBLISHER MATCHES "^[0-9a-f]+$" OR TRAIL_PUBLISHER MATCHES "^0+$")
    message(FATAL_ERROR "Pass only the pinned public verification key to TRAIL_PUBLISHER")
endif()
# Match the exact installed DAOQA0001 SFO, independently of the Windows checks.
set(sfo "0e07d237fe6d33d1c601d9daddad4843570116619b60ca440471139bdb69e52460001887126a08d2d7921fc96a2a7fdcd3c089349c80ce33648cc46c80895829")
string(REGEX REPLACE "([a-f0-9][a-f0-9])" "0x\\1," pub "${TRAIL_PUBLISHER}")
string(REGEX REPLACE "([a-f0-9][a-f0-9])" "0x\\1," sfo "${sfo}")
configure_file(pins.c.in pins.c @ONLY)
add_executable(trailcompanion
    channel.c service.c files.c "${CMAKE_CURRENT_BINARY_DIR}/pins.c"
    "${MONOCYPHER_ROOT}/src/monocypher.c"
    "${MONOCYPHER_ROOT}/src/optional/monocypher-ed25519.c")
target_include_directories(trailcompanion PRIVATE
    "${MONOCYPHER_ROOT}/src" "${MONOCYPHER_ROOT}/src/optional")
target_compile_features(trailcompanion PRIVATE c_std_11)
target_compile_options(trailcompanion PRIVATE
    -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-strict-aliasing)
target_link_options(trailcompanion PRIVATE -Wl,--gc-sections)
if(TRAIL_USB)
    target_compile_definitions(trailcompanion PRIVATE TRAIL_USB)
    target_sources(trailcompanion PRIVATE usb.c)
endif()
if(VITA OR CMAKE_C_COMPILER MATCHES "arm-vita-eabi")
    include("${VITASDK}/share/vita.cmake" REQUIRED)
    target_sources(trailcompanion PRIVATE module.c commands.c)
    target_compile_options(trailcompanion PRIVATE -Os -fno-builtin -fno-pic -fstack-usage)
    target_link_options(trailcompanion PRIVATE -nostdlib -Wl,-q -Wl,--defsym=__sce_headroom=0x1000
        -Wl,-u,module_start -Wl,-u,module_stop)
    if(TRAIL_USB)
        # Generate user-mode import stubs from the five public USB API
        # declarations. The separately installed provider is unmodified.
        set(cdc "${CMAKE_CURRENT_BINARY_DIR}/cdc")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS usb-imports.yml)
        execute_process(COMMAND "${VITASDK}/bin/vita-libs-gen" -c
            "${CMAKE_CURRENT_SOURCE_DIR}/usb-imports.yml" "${cdc}"
            COMMAND_ERROR_IS_FATAL ANY)
        add_subdirectory("${cdc}" "${cdc}-build" EXCLUDE_FROM_ALL)
        set(transport vitacompanion_kernel_stub)
    else()
        set(transport SceNet_stub_weak SceNetCtl_stub_weak)
    endif()
    target_link_libraries(trailcompanion PRIVATE gcc
        SceLibKernel_stub_weak ${transport}
        SceKernelThreadMgr_stub_weak SceIofilemgr_stub_weak
        SceAppMgr_stub SceProcessmgr_stub_weak ScePower_stub)
    # Keep the public publisher pin directly inspectable by the kit verifier.
    vita_create_self(trailcompanion.suprx trailcompanion UNCOMPRESSED
        CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/trailcompanion.yml")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TRAIL_ARM_SHELL_TEST)
    # Only Vita API declarations come from the SDK. In particular, never
    # mix newlib headers with the Linux test runtime.
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
        message(FATAL_ERROR "The simulated shell needs a 32-bit ARM Linux build")
    endif()
    set(headers "$ENV{VITASDK}/arm-vita-eabi/include")
    set(api "${CMAKE_CURRENT_BINARY_DIR}/sdk-headers")
    file(MAKE_DIRECTORY "${api}")
    foreach(sub psp2 psp2common vitasdk)
        if(NOT IS_DIRECTORY "${headers}/${sub}")
            message(FATAL_ERROR "Set VITASDK to an SDK with the Vita headers")
        endif()
        file(CREATE_LINK "${headers}/${sub}" "${api}/${sub}" SYMBOLIC)
    endforeach()
    target_include_directories(trailcompanion SYSTEM PRIVATE "${api}")
    target_sources(trailcompanion PRIVATE module.c commands.c tests/arm_shell.c)
    # Keep the freestanding program's fallback C functions from overriding
    # glibc in this test. No change to the Vita build or its imports.
    if(TRAIL_USB)
        target_sources(trailcompanion PRIVATE tests/arm_usb.c)
    endif()
    set_source_files_properties(module.c PROPERTIES COMPILE_DEFINITIONS
        "memset=module_memset;memcpy=module_memcpy;memcmp=module_memcmp;_start=module_entry")
    target_compile_options(trailcompanion PRIVATE -fno-builtin)
    target_link_libraries(trailcompanion PRIVATE pthread)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT TRAIL_USB)
    target_compile_definitions(trailcompanion PRIVATE TRAIL_LINUX_TEST)
    target_sources(trailcompanion PRIVATE tests/loopback.c)
else()
    message(FATAL_ERROR "Use VitaSDK or a Linux loopback test build")
endif()
