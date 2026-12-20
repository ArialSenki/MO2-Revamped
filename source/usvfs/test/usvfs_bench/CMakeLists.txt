cmake_minimum_required(VERSION 3.16)

# end-to-end timings on a generated mod list, run by hand (not a ctest test)
add_executable(usvfs_bench main.cpp)
usvfs_set_test_properties(usvfs_bench)
usvfs_target_link_usvfs(usvfs_bench)
target_link_libraries(usvfs_bench PRIVATE shared)
