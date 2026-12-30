cmake_minimum_required(VERSION 3.18)
project(DAOVitaConvert LANGUAGES CXX)

# A host tool. The portable scene readers need no graphics device, Vulkan
# SDK, Vita SDK or installed campaign physics provider.
find_package(glm CONFIG REQUIRED)
find_package(EXPAT REQUIRED)
find_package(ZLIB REQUIRED)
set(native "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_library(vita_scene STATIC
    "${native}/data/resources.cpp" "${native}/data/dds.cpp" "${native}/data/save.cpp"
    "${native}/data/tree_channel.cpp" "${native}/../speedtree/bridge.cpp"
    "${native}/physics/area.cpp"
    "${native}/scene/models.cpp" "${native}/scene/world.cpp" "${native}/scene/trees.cpp")
target_include_directories(vita_scene PUBLIC "${native}" "${native}/../source/include"
    PRIVATE "${native}/../speedtree")
target_compile_features(vita_scene PUBLIC cxx_std_17)
target_compile_definitions(vita_scene PRIVATE DAO_TREE_CACHE DAO_SPEEDTREE_BATCH)
target_link_libraries(vita_scene PUBLIC glm::glm EXPAT::EXPAT ZLIB::ZLIB)

add_library(vita_pack STATIC pack.cpp textures.cpp blocks.cpp character.cpp companion.cpp preset.cpp simplify.cpp
    material_culling.cpp ../area/collision_pack.cpp)
target_link_libraries(vita_pack PUBLIC vita_scene)
add_executable(dao_vita_convert main.cpp area_actors.cpp placeables.cpp avatars.cpp)
target_link_libraries(dao_vita_convert PRIVATE vita_pack)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(vita_pack PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(dao_vita_convert PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
add_subdirectory(../world world)
add_library(vita_world_converter STATIC world.cpp)
target_link_libraries(vita_world_converter PUBLIC dao_area_world vita_scene)
target_link_libraries(dao_vita_convert PRIVATE vita_world_converter)
add_executable(dao_world_collect world_main.cpp)
target_link_libraries(dao_world_collect PRIVATE vita_world_converter vita_pack)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(vita_world_converter PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(dao_world_collect PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(BUILD_TESTING)
    add_executable(dao_vita_convert_test test.cpp)
    target_link_libraries(dao_vita_convert_test PRIVATE vita_pack)
    add_test(NAME vita_converter COMMAND dao_vita_convert_test)
endif()
