# Build these only on request. Each executable has a separate recording,
# so no input data or absolute runtime paths enter the game.
if(NOT DAO_AREA_ORIGIN_COMBAT)
    message(FATAL_ERROR "Set DAO_AREA_ORIGIN_COMBAT to the matching campaign directory")
endif()
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
function(dao_survival_tests)
    set(survival_cases "")
    foreach(scenario IN ITEMS hero-down ally-down defeat paralyze)
        set(recording "${DAO_AREA_SURVIVAL_INPUTS}/${scenario}.inputs")
        if(NOT EXISTS "${recording}")
            continue()
        endif()
        list(APPEND survival_cases "${scenario}")
        set(target "dao_survival_${scenario}")
        set(work "${CMAKE_CURRENT_BINARY_DIR}/survival/${scenario}")
        set(header "${work}/survival_recording.h")
        set(encoder "${CMAKE_CURRENT_SOURCE_DIR}/encode_route.py")
        add_custom_command(OUTPUT "${header}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${work}"
            COMMAND "${Python3_EXECUTABLE}" "${encoder}" "${recording}" "${header}"
            DEPENDS "${encoder}" "${recording}" VERBATIM)
        add_executable(${target} survival_test.cpp "${header}")
        target_include_directories(${target} PRIVATE "${work}" ../../../source/include)
        target_link_libraries(${target} PRIVATE dao_adventure dao_area_simd)
        add_test(NAME "vita_survival_${scenario}" COMMAND ${target}
            "${DAO_AREA_ORIGIN_COMBAT}" "${work}/slots" "${scenario}")
    endforeach()
    if(NOT survival_cases)
        message(FATAL_ERROR "No hero-down, ally-down, defeat or paralyze .inputs in DAO_AREA_SURVIVAL_INPUTS")
    endif()
endfunction()
dao_survival_tests()
