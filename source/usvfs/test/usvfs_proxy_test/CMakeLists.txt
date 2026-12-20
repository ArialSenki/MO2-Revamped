cmake_minimum_required(VERSION 3.16)

find_package(GTest CONFIG REQUIRED)
find_package(Boost CONFIG REQUIRED COMPONENTS filesystem)

# starts usvfs_proxy itself; dialog.cpp also compiles its source in, for the message box
# it shows when it has no log, with the box recorded instead of shown
add_executable(usvfs_proxy_test main.cpp dialog.cpp)
usvfs_set_test_properties(usvfs_proxy_test)
target_link_libraries(usvfs_proxy_test
    PRIVATE test_utils shared usvfs_helper Boost::filesystem GTest::gtest)
usvfs_target_link_usvfs(usvfs_proxy_test)
get_target_property(USVFS_SOURCE_DIR usvfs_dll SOURCE_DIR)
target_include_directories(usvfs_proxy_test PRIVATE ${USVFS_SOURCE_DIR})
add_dependencies(usvfs_proxy_test usvfs_proxy)
