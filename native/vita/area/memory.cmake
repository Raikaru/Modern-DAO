# Add directly to each executable so ld can redirect references from the
# application's static libraries, including Box3D, to the counters.
function(dao_area_memory target)
    target_sources("${target}" PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/memory.cpp")
    target_compile_features("${target}" PRIVATE cxx_std_17)
    if(VITA OR CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi")
        target_link_libraries("${target}" PRIVATE SceSysmem_stub)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        # Shared libstdc++ calls malloc internally, outside the executable
        # link. Count calls to its scalar, array and aligned new operators.
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(arg m)
        else()
            set(arg j)
        endif()
        target_compile_definitions("${target}" PRIVATE DAO_HOST_SIZE_ARG="${arg}")
        foreach(kind IN ITEMS w a)
            target_link_options("${target}" PRIVATE
                "LINKER:--wrap=_Zn${kind}${arg}" "LINKER:--wrap=_Zn${kind}${arg}St11align_val_t")
        endforeach()
    else()
        return()
    endif()
    target_compile_definitions("${target}" PRIVATE DAO_COUNT_ALLOCATIONS)
    foreach(name IN ITEMS malloc calloc realloc aligned_alloc memalign)
        target_link_options("${target}" PRIVATE "LINKER:--wrap=${name}")
    endforeach()
endfunction()
