# SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
# (c) 2026 norxs Technology LLC. All rights reserved.
cmake_minimum_required(VERSION 3.20)
project(norxs-tsn-zonal-backbone
        VERSION 2.1.0
        DESCRIPTION "Configuration and supervision of a TSN switch in a zonal vehicle network"
        LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NORXS_BUILD_TESTS       "Build the unit tests" OFF)
option(NORXS_BUILD_EXAMPLES    "Build the example for the host" OFF)
option(NORXS_ENABLE_SANITIZERS "AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(NORXS_ENABLE_COVERAGE   "Instrumentation for gcov" OFF)
option(NORXS_STRICT_WARNINGS   "Treat warnings as errors" ON)

if(NORXS_ENABLE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()
if(NORXS_ENABLE_COVERAGE)
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()

add_library(norxs-tsn-backbone STATIC
    src/FrerManager.cpp
    src/GateControlManager.cpp
    src/PtpClockManager.cpp
    src/TsnOrchestrator.cpp)
target_include_directories(norxs-tsn-backbone PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_options(norxs-tsn-backbone PRIVATE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wold-style-cast
    -Wcast-qual -Wnon-virtual-dtor -Wundef
    -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections
    $<$<BOOL:${NORXS_STRICT_WARNINGS}>:-Werror>)

if(NORXS_BUILD_TESTS)
    enable_testing()
    find_package(GTest REQUIRED)
    include(GoogleTest)
    add_executable(norxs-tsn-tests
        tests/test_FrerManager.cpp
        tests/test_GateControlManager.cpp
        tests/test_PtpClockManager.cpp
        tests/test_TsnOrchestrator.cpp)
    target_link_libraries(norxs-tsn-tests PRIVATE norxs-tsn-backbone GTest::gtest GTest::gtest_main)
    target_compile_options(norxs-tsn-tests PRIVATE -Wall -Wextra)
    set_target_properties(norxs-tsn-tests PROPERTIES CXX_STANDARD 17) # For recent versions of GoogleTest
    gtest_discover_tests(norxs-tsn-tests)

    # The figures of the README have to agree with the results of the tests.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME readme_figures
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/plot_results.py
                    --run $<TARGET_FILE:norxs-tsn-tests>)
    endif()
endif()

if(NORXS_BUILD_EXAMPLES)
    add_executable(zonal-gateway-demo examples/zonal_gateway_demo.cpp)
    target_link_libraries(zonal-gateway-demo PRIVATE norxs-tsn-backbone)
    target_compile_options(zonal-gateway-demo PRIVATE -Wall -Wextra)
endif()

include(GNUInstallDirs)
install(TARGETS norxs-tsn-backbone EXPORT norxsTsnTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT norxsTsnTargets NAMESPACE norxs:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/norxs-tsn)
