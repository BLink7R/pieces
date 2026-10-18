find_package(GTest CONFIG REQUIRED)

add_executable(random_test
    main.cpp
    randomtest.cpp
)
target_include_directories(random_test PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
    "${STDUUID_INCLUDE_DIR}"
)
target_link_libraries(random_test PRIVATE GTest::gtest pieces_core)

add_executable(unit_test
    main.cpp
    unittest.cpp
)
target_include_directories(unit_test PRIVATE
    "${PROJECT_SOURCE_DIR}/src"
    "${STDUUID_INCLUDE_DIR}"
)
target_link_libraries(unit_test PRIVATE GTest::gtest pieces_core)

enable_testing()
add_test(NAME random_test COMMAND random_test)
add_test(NAME unit_test COMMAND unit_test)
