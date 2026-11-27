cmake_minimum_required(VERSION 3.16)

find_package(GTest CONFIG REQUIRED)
find_package(Boost CONFIG REQUIRED COMPONENTS thread)
find_package(spdlog CONFIG REQUIRED)

# maptracker.h is a private header of the DLL: the test has its own copy of the hook call
# context the header uses (the DLL does not export it) and its own trackers
get_target_property(USVFS_SOURCE_DIR usvfs_dll SOURCE_DIR)

add_executable(maptracker_test main.cpp ${USVFS_SOURCE_DIR}/hookcallcontext.cpp)
usvfs_set_test_properties(maptracker_test)
target_link_libraries(maptracker_test
    PRIVATE test_utils shared Boost::thread spdlog::spdlog_header_only
    GTest::gtest)
usvfs_target_link_usvfs(maptracker_test)
target_include_directories(maptracker_test PRIVATE ${USVFS_SOURCE_DIR})
