cmake_minimum_required(VERSION 3.16)

find_package(GTest CONFIG REQUIRED)

# the lock behind HookContext::readAccess/writeAccess, built on its own so it can
# be tested without hooking a process
add_executable(benaphore_test
    main.cpp
    ${PROJECT_SOURCE_DIR}/src/usvfs_dll/semaphore.cpp
    ${PROJECT_SOURCE_DIR}/src/usvfs_dll/semaphore.h
)
usvfs_set_test_properties(benaphore_test)
target_include_directories(benaphore_test PRIVATE ${PROJECT_SOURCE_DIR}/src/usvfs_dll)
target_link_libraries(benaphore_test PRIVATE shared GTest::gtest)
