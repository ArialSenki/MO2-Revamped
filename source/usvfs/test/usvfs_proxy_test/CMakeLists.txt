cmake_minimum_required(VERSION 3.16)

find_package(GTest CONFIG REQUIRED)
find_package(Boost CONFIG REQUIRED COMPONENTS filesystem)

# starts usvfs_proxy itself; proxymain.cpp also compiles its source in
add_executable(usvfs_proxy_test main.cpp proxymain.cpp)
usvfs_set_test_properties(usvfs_proxy_test)
target_link_libraries(usvfs_proxy_test
    PRIVATE test_utils shared usvfs_helper Boost::filesystem GTest::gtest)
usvfs_target_link_usvfs(usvfs_proxy_test)
get_target_property(USVFS_SOURCE_DIR usvfs_dll SOURCE_DIR)
target_include_directories(usvfs_proxy_test PRIVATE ${USVFS_SOURCE_DIR})
add_dependencies(usvfs_proxy_test usvfs_proxy)
