cmake_minimum_required(VERSION 3.13)
project(bekkr VERSION 0.1.0 LANGUAGES C)

option(BEKKR_BUILD_TESTS    "Build the test suite"        ${PROJECT_IS_TOP_LEVEL})
option(BEKKR_BUILD_EXAMPLES "Build the examples and tools" ${PROJECT_IS_TOP_LEVEL})

file(GLOB BEKKR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c)

add_library(bekkr ${BEKKR_SOURCES})
add_library(bekkr::bekkr ALIAS bekkr)
target_include_directories(bekkr
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(bekkr PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(NOT MSVC)
    target_compile_options(bekkr PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(bekkr PUBLIC m)
endif()

install(TARGETS bekkr EXPORT bekkrTargets ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
install(DIRECTORY include/bekkr DESTINATION include)

if(BEKKR_BUILD_TESTS)
    enable_testing()
    file(GLOB BEKKR_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c)
    add_executable(bekkr_tests ${BEKKR_TEST_SOURCES})
    target_link_libraries(bekkr_tests PRIVATE bekkr)
    target_include_directories(bekkr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME bekkr_tests COMMAND bekkr_tests)
endif()

if(BEKKR_BUILD_EXAMPLES)
    add_executable(bekkr_docgen tools/docgen.c)
    target_link_libraries(bekkr_docgen PRIVATE bekkr)
    add_executable(render_demo examples/render_demo.c)
    target_link_libraries(render_demo PRIVATE bekkr)
    add_executable(chord_pad examples/chord_pad.c)
    target_link_libraries(chord_pad PRIVATE bekkr)
    add_executable(layers examples/layers.c)
    target_link_libraries(layers PRIVATE bekkr)
    add_executable(sampler examples/sampler.c)
    target_link_libraries(sampler PRIVATE bekkr)
    add_executable(mixdown examples/mixdown.c)
    target_link_libraries(mixdown PRIVATE bekkr)
    add_executable(generative examples/generative.c)
    target_link_libraries(generative PRIVATE bekkr)
endif()
