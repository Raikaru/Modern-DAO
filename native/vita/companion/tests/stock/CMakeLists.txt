cmake_minimum_required(VERSION 3.20)
project(stock_protocol_fixture C)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Use a 32-bit ARM Linux toolchain. This fixture cannot target a Vita.")
endif()

# Keep third-party code out of the source tree and verify each input.
# The real USB handler is linked to a fake OS and anonymous pipes.
set(upstream "${CMAKE_CURRENT_BINARY_DIR}/source")
file(MAKE_DIRECTORY "${upstream}")

function(copy_reference filename expected)
    set(path "${TRAIL_STOCK_TREE}/${filename}")
    file(SHA256 "${path}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Use the unmodified VitaCompanion 1.13 release tree for ${filename}")
    endif()
    get_filename_component(name "${path}" NAME)
    configure_file("${path}" "${upstream}/${name}" COPYONLY)
endfunction()

copy_reference(src/usb.c 23a4cfa9d2f14633f12306a4eb459f7b2e1c2cede70edb435ebc8bf274a0ca75)
copy_reference(src/usb.h d0e899ab2efe814f5a49de5a19a6fc3690c6964c085cc5916e83b0724fc294be)
copy_reference(src/cmd.h be6bd07f087c7d8fd99d48bf2c421764b68ac56fe2c3bd08d73a10fbd995f10e)
copy_reference(include/vitacompanion_kernel.h 66e2c55ff667255699162dbd3ab6546e4eccdcf200e3f3e55d2ce65fb9033e07)
copy_reference(tools/vcusb.py 2f3e6a19ff0c3887f6b1d845c78790e6f05bd018a62393be114c207f390b1337)
copy_reference(src/cmd_definitions.h 4d9f1887ac62846b517876b477abd0d921abb055b161f8ba24bc28be7bd6c6fa)
copy_reference(src/command_limits.h d12e487d552b7f1d604944d18d4eb4072f1e15dd6ffcd1034d96923d8adc08b3)
copy_reference(src/parser.h 7c5a55832c9ca3f16b6f77e3e1452b5d05d930464470723ba824eb2a4bafb168)
copy_reference(src/parser.c fa650b2e3cd24b14630d48a9ba78ca06cfc4a9d56d90cc99c5857e061d79d4b4)
copy_reference(src/cmd_dispatch.c 4e2f8a5baef31c38961cd571031068f5ff2f0029366ed867dd45cba5b1fcc03f)
copy_reference(src/version.h a60ceccf358321d43740eeb063663bc8c7c351b728cb352f6aa6de0904b0efa3)
copy_reference(src/version.c 526ecf0e4c14f5bb3501cb1d8cbe8b6dfcbd762683b7506ac1325fd1bc366632)

# Borrow declarations from the SDK and link with glibc on Linux.
set(api "${CMAKE_CURRENT_BINARY_DIR}/sdk")
file(MAKE_DIRECTORY "${api}")
foreach(name psp2 psp2common vitasdk)
    set(headers "$ENV{VITASDK}/arm-vita-eabi/include/${name}")
    if(NOT IS_DIRECTORY "${headers}")
        message(FATAL_ERROR "Set VITASDK to a local SDK with headers")
    endif()
    file(CREATE_LINK "${headers}" "${api}/${name}" SYMBOLIC)
endforeach()

add_executable(reference reference.c "${upstream}/cmd_dispatch.c"
    "${upstream}/parser.c" "${upstream}/version.c")
target_include_directories(reference PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${upstream}")
target_include_directories(reference SYSTEM PRIVATE "${api}")
target_compile_features(reference PRIVATE c_std_11)
target_compile_options(reference PRIVATE -ffunction-sections -fdata-sections)
target_link_options(reference PRIVATE -Wl,--gc-sections)
