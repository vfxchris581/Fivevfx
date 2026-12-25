cmake_minimum_required(VERSION 3.22)
project(FiveClickMix VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------------------
# Core: framework-free C++17, shared by the standalone app, the plug-ins and the tests
# ---------------------------------------------------------------------------------------
file(GLOB FCM_CORE_SOURCES CONFIGURE_DEPENDS
    source/dsp/*.cpp source/engine/*.cpp source/analysis/*.cpp source/mixing/*.cpp)
add_library(fcm_core STATIC ${FCM_CORE_SOURCES})
target_include_directories(fcm_core PUBLIC source)
set_target_properties(fcm_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
find_package(Threads REQUIRED)
target_link_libraries(fcm_core PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(fcm_core PRIVATE /W4 /wd4100 /wd4127 /O2)
    target_compile_definitions(fcm_core PUBLIC _USE_MATH_DEFINES NOMINMAX)
else()
    target_compile_options(fcm_core PRIVATE -Wall -Wextra -Wshadow -O3)
endif()

option(FCM_BUILD_TESTS "Build the automated tests" ON)
if(FCM_BUILD_TESTS)
    enable_testing()
    add_executable(fcm_dsp_tests tests/DspTests.cpp)
    target_link_libraries(fcm_dsp_tests PRIVATE fcm_core)
    add_test(NAME dsp COMMAND fcm_dsp_tests)
endif()
