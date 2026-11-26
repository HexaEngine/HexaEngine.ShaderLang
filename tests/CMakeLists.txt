cmake_minimum_required(VERSION 3.12)

project(HXSLCompiler VERSION 1.0 LANGUAGES CXX)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/googletest")
    message(STATUS "GoogleTest submodule is not initialized, initializing now...")
    execute_process(COMMAND git submodule update --init --recursive)
endif()

add_subdirectory(${CMAKE_SOURCE_DIR}/external/googletest ${CMAKE_BINARY_DIR}/external/googletest)

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_executable(unit_tests ${TEST_SOURCES})

target_link_libraries(unit_tests
    PRIVATE
        gtest
        CompilerStatic
)

set_target_properties(unit_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
)

include(GoogleTest)
target_compile_definitions(unit_tests PRIVATE HXSL_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
gtest_discover_tests(unit_tests)

add_test(NAME interpreter_smoke
    COMMAND ${CMAKE_COMMAND}
        -DCOMPILER=$<TARGET_FILE:HXSLCompiler>
        -DINTERPRETER=$<TARGET_FILE:HXSLInterpreter>
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/interpreter_smoke
        -P ${CMAKE_CURRENT_SOURCE_DIR}/interpreter_smoke.cmake
)
