include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
)

# Configuration for external GoogleTest build
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

add_executable(unit_tests
    unit/test_types.cpp
    unit/test_order_book.cpp
    unit/test_matching_engine.cpp
)

target_link_libraries(unit_tests
    PRIVATE
        lme_core
        GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(unit_tests)
