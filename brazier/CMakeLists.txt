# SPDX-License-Identifier: LGPL-3.0-or-later
cmake_minimum_required(VERSION 3.14)
project(brazier-core VERSION 0.2.2 LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    set(CMAKE_THREAD_PREFER_PTHREAD OFF)
    set(THREADS_PREFER_PTHREAD_FLAG OFF)
    set(CMAKE_USE_WIN32_THREADS_INIT ON)
    set(CMAKE_THREAD_LIBS_INIT "")
    set(CMAKE_HAVE_THREADS_LIBRARY 1)
    set(CMAKE_USE_PTHREADS_INIT 0)
    add_compile_definitions(_WIN32_WINNT=0x0601)
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

if(MSVC)
    add_compile_options(/utf-8 /bigobj)

    if(NOT BUILD_SHARED_LIBS)
        set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /Zi /GL")
        set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} /LTCG /DEBUG /OPT:REF /OPT:ICF")
    else()
        set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /Zi")
        set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} /DEBUG /OPT:REF /OPT:ICF")
    endif()
endif()

find_package(Boost CONFIG REQUIRED COMPONENTS beast asio system thread filesystem)
find_package(fmt CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(hiredis CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(brazier-logger CONFIG REQUIRED)

include(CMakePackageConfigHelpers)

set(LIBRARIES
    Boost::beast
    Boost::asio
    Boost::system
    Boost::thread
    Boost::filesystem
    fmt::fmt
    nlohmann_json::nlohmann_json
    hiredis::hiredis
    ZLIB::ZLIB
    OpenSSL::SSL
    OpenSSL::Crypto
    brazier::logger 
)

if(WIN32)
    set(BRAZIER_PLATFORM_DIR "Windows")
elseif(APPLE)
    set(BRAZIER_PLATFORM_DIR "MacOS")
else()
    set(BRAZIER_PLATFORM_DIR "Linux")
endif()

message(STATUS "brazier: platform = ${BRAZIER_PLATFORM_DIR}")

file(GLOB_RECURSE PROJECT_SOURCES CONFIGURE_DEPENDS "src/*.cpp")

list(FILTER PROJECT_SOURCES EXCLUDE REGEX "^src/Platform/")

file(GLOB_RECURSE BRAZIER_PLATFORM_SOURCES CONFIGURE_DEPENDS
    "src/Platform/${BRAZIER_PLATFORM_DIR}/*.cpp")

if(NOT BRAZIER_PLATFORM_SOURCES)
    message(FATAL_ERROR
        "No platform sources found in src/Platform/${BRAZIER_PLATFORM_DIR}/")
endif()

list(APPEND PROJECT_SOURCES ${BRAZIER_PLATFORM_SOURCES})

list(FILTER PROJECT_SOURCES EXCLUDE REGEX "app/Main\\.cpp$")

function(brazier_hide_platform platform)
    if(platform STREQUAL BRAZIER_PLATFORM_DIR)
        return()
    endif()
    file(GLOB_RECURSE OTHER "src/Platform/${platform}/*.cpp")
    if(OTHER)
        set_source_files_properties(${OTHER}
            PROPERTIES HEADER_FILE_ONLY TRUE)
    endif()
endfunction()

brazier_hide_platform(Linux)
brazier_hide_platform(MacOS)
brazier_hide_platform(Windows)

add_library(brazier_core_objects OBJECT ${PROJECT_SOURCES})

target_link_libraries(brazier_core_objects PUBLIC ${LIBRARIES})

target_include_directories(brazier_core_objects PUBLIC
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_include_directories(brazier_core_objects PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/Database
    ${CMAKE_SOURCE_DIR}/Router
    ${CMAKE_SOURCE_DIR}/App
    ${CMAKE_SOURCE_DIR}/Storage
)

target_compile_features(brazier_core_objects PUBLIC cxx_std_20)
target_compile_definitions(brazier_core_objects PUBLIC
    BOOST_ASIO_HAS_CO_AWAIT
    BOOST_ASIO_HAS_STD_COROUTINE
)

if(NOT (BUILD_SHARED_LIBS AND MSVC))
    target_precompile_headers(brazier_core_objects PRIVATE
        <boost/asio.hpp>
        <boost/beast.hpp>
        <fmt/format.h>
        <nlohmann/json.hpp>
        <openssl/ssl.h>
        <coroutine>
        <string>
        <vector>
        <memory>
    )
endif()

add_library(brazier_core $<TARGET_OBJECTS:brazier_core_objects>)

set_target_properties(brazier_core PROPERTIES EXPORT_NAME core)
add_library(brazier::core ALIAS brazier_core)

if(BUILD_SHARED_LIBS)
    if(MSVC)
        set_target_properties(brazier_core PROPERTIES
            WINDOWS_EXPORT_ALL_SYMBOLS ON
        )
    endif()
    target_compile_definitions(brazier_core PRIVATE brazier_EXPORTS)
    target_compile_definitions(brazier_core PUBLIC brazier_SHARED)
endif()

target_link_libraries(brazier_core PUBLIC ${LIBRARIES})

export(TARGETS brazier_core
    NAMESPACE brazier::
    FILE "${CMAKE_CURRENT_BINARY_DIR}/brazierTargets.cmake"
)

option(BUILD_APP "Build brazier demo app" ON)

if(BUILD_APP)
    add_executable(brazier_app app/Main.cpp)

    target_include_directories(brazier_app PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/vendor
        ${CMAKE_SOURCE_DIR}/Database
        ${CMAKE_SOURCE_DIR}/Router
        ${CMAKE_SOURCE_DIR}/App
        ${CMAKE_SOURCE_DIR}/Storage
    )

    target_compile_features(brazier_app PRIVATE cxx_std_20)

    target_compile_definitions(brazier_app PRIVATE
        BOOST_ASIO_HAS_CO_AWAIT
        BOOST_ASIO_HAS_STD_COROUTINE
    )

    target_link_libraries(brazier_app PRIVATE
        brazier_core
        ${LIBRARIES}
    )
endif()

install(TARGETS brazier_core
    EXPORT brazierTargets
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin
)

install(DIRECTORY include/ DESTINATION include)

install(EXPORT brazierTargets
    NAMESPACE brazier::
    DESTINATION share/brazier-core
    FILE brazierTargets.cmake
)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/brazier-coreConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/brazier-coreConfig.cmake"
    INSTALL_DESTINATION share/brazier-core
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/brazier-coreConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(
    FILES
        "${CMAKE_CURRENT_BINARY_DIR}/brazier-coreConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/brazier-coreConfigVersion.cmake"
    DESTINATION share/brazier-core
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/config.json")
    configure_file(config.json config.json COPYONLY)
endif()

option(BUILD_TESTS "Build tests" ON)

if(BUILD_TESTS)
    message(STATUS "Building tests")

    configure_file(config_test.json config_test.json COPYONLY)

    find_package(GTest CONFIG REQUIRED)

    get_target_property(GTEST_INCLUDE_DIRS GTest::gtest INTERFACE_INCLUDE_DIRECTORIES)

    file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS
        "tests/*.cpp"
    )

    add_executable(brazier_tests ${TEST_SOURCES})

    target_include_directories(brazier_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/tests
        ${fmt_INCLUDE_DIRS}
        ${nlohmann_json_INCLUDE_DIRS}
        ${hiredis_INCLUDE_DIRS}
        ${ZLIB_INCLUDE_DIRS}
        ${OPENSSL_INCLUDE_DIR}
        ${GTEST_INCLUDE_DIRS}
    )

    target_compile_definitions(brazier_tests PRIVATE
        BOOST_ASIO_HAS_CO_AWAIT
        BOOST_ASIO_HAS_STD_COROUTINE
    )

    target_compile_features(brazier_tests PRIVATE cxx_std_20)

    target_link_libraries(brazier_tests PRIVATE
        brazier_core
        GTest::gtest
        GTest::gtest_main
        GTest::gmock
        GTest::gmock_main
        ${LIBRARIES}
    )

    add_custom_target(check
        COMMAND $<TARGET_FILE:brazier_tests>
        DEPENDS brazier_tests
        COMMENT "Running tests..."
    )

    message(STATUS "Tests configured. Run 'cmake --build . --target check' to run tests")
endif()