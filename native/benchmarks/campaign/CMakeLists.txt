# This layer is local to the benchmark build directory. Do not install a
# system-wide Vulkan layer or change the libraries linked by the game.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The campaign benchmark requires 64-bit Linux")
endif()
find_package(Threads REQUIRED)
function(campaign_layer target directory)
    add_library(${target} MODULE offscreen.cpp)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_include_directories(${target} PRIVATE ${Vulkan_INCLUDE_DIRS})
    target_link_libraries(${target} PRIVATE Threads::Threads)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME bench
        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
        target_link_options(${target} PRIVATE "-Wl,-Bsymbolic")
    endif()
    set_target_properties(${target} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${directory}")
    configure_file(VkLayer_DAO_benchmark.json "${directory}/VkLayer_DAO_benchmark.json" COPYONLY)
endfunction()

campaign_layer(dao_campaign_layer "${CMAKE_CURRENT_BINARY_DIR}")
option(DAO_CAMPAIGN_COUNTERS "Build a separate layer for untimed Vulkan call counts" OFF)
if(DAO_CAMPAIGN_COUNTERS)
    campaign_layer(dao_campaign_calls "${CMAKE_CURRENT_BINARY_DIR}/calls")
    target_compile_definitions(dao_campaign_calls PRIVATE DAO_COUNT_CALLS)
endif()

if(BUILD_TESTING)
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    add_test(NAME campaign_statistics COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/test_report.py")
    if(TARGET dao_present AND DAO_TEST_PRESENT)
        add_test(NAME campaign_offscreen COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/test_layer.py" "$<TARGET_FILE:dao_present>"
            "${CMAKE_CURRENT_BINARY_DIR}")
        if(DAO_CAMPAIGN_COUNTERS)
            add_test(NAME campaign_calls COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/test_layer.py" "$<TARGET_FILE:dao_present>"
                "${CMAKE_CURRENT_BINARY_DIR}/calls" counts)
            set_tests_properties(campaign_calls PROPERTIES TIMEOUT 90
                FAIL_REGULAR_EXPRESSION "Validation Error|VUID-|SYNC-HAZARD")
        endif()
        set_tests_properties(campaign_offscreen PROPERTIES TIMEOUT 90
            FAIL_REGULAR_EXPRESSION "Validation Error|VUID-|SYNC-HAZARD")
    endif()
endif()
