cmake_minimum_required(VERSION 3.16)
project(finder VERSION --help LANGUAGES C)
include(GNUInstallDirs)

if(PROJECT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(FINDER_IS_ALONE ON)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release)
    endif()
endif()
option(FINDER_TESTS "Build the tests" ${FINDER_IS_ALONE})
option(FINDER_EXAMPLES "Build the example" ${FINDER_IS_ALONE})

# Only finder.c is compiled. The other files are parts of it.
add_library(finder Sources/CFinder/finder.c)
add_library(finder::finder ALIAS finder)
set_target_properties(finder PROPERTIES
    C_STANDARD 11 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON
    VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    PUBLIC_HEADER Sources/CFinder/include/finder.h)
target_include_directories(finder PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Sources/CFinder/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(APPLE)
    target_link_libraries(finder PUBLIC "-framework CoreServices")
else()
    find_package(Threads REQUIRED)
    target_link_libraries(finder PUBLIC Threads::Threads m)
endif()

install(TARGETS finder EXPORT finder
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT finder NAMESPACE finder:: FILE finder-targets.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/finder)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/finder-config.cmake
"include(CMakeFindDependencyMacro)
if(NOT APPLE)
    find_dependency(Threads)
endif()
include(\${CMAKE_CURRENT_LIST_DIR}/finder-targets.cmake)
")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/finder-config.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/finder)

if(FINDER_EXAMPLES)
    add_executable(find-files Examples/C/find-files.c)
    target_link_libraries(find-files PRIVATE finder)
endif()
if(FINDER_TESTS)
    enable_testing()
    add_test(NAME finder COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/Tests/CFinderTests/run.sh)
    set_tests_properties(finder PROPERTIES ENVIRONMENT "CC=${CMAKE_C_COMPILER}")
endif()
