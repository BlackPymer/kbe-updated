cmake_minimum_required(VERSION 3.16)

project(KBE VERSION 0.5.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
#  KBE 2.0 — modern build (Qt 5.15 / Qt 6 ready)
#  The original project used qmake + Qt4.  This file replaces the legacy
#  build with a single, self-contained CMake build.
# ---------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/plugins)

set(PROJECT_ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(KBE_SOURCE_DIR  ${PROJECT_ROOT_DIR}/kbe)
set(PLUGINS_DIR     ${PROJECT_ROOT_DIR}/plugins)

option(KBE_BUILD_SCS "Build the SCS text editor plugin" ON)

# Allow a locally extracted Qt (no root install) to be discovered.
if (NOT DEFINED CMAKE_PREFIX_PATH)
    foreach(_local_qt "${CMAKE_CURRENT_SOURCE_DIR}/../.qt5/usr"
                      "${CMAKE_CURRENT_SOURCE_DIR}/../qt5root/usr")
        if (EXISTS "${_local_qt}")
            list(APPEND CMAKE_PREFIX_PATH "${_local_qt}")
        endif()
    endforeach()
endif()

# The legacy sources use a handful of Qt 5 APIs (QTextCodec, QRegExp,
# QMatrix).  Target Qt 5.15 deliberately; the CMake structure leaves room
# for a later Qt 6/Core5Compat port.
find_package(Qt5 5.12 REQUIRED COMPONENTS Core Gui Widgets Xml Network)
set(QT_VERSION_MAJOR 5)

set(KBE_QT_LIBS
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Gui
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Xml
    Qt${QT_VERSION_MAJOR}::Network
)

if (MSVC)
    add_compile_options(/W3 /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations)
endif()

# Allow a locally extracted Qt (no root install) to be discovered.
if (NOT DEFINED CMAKE_PREFIX_PATH AND EXISTS "${CMAKE_BINARY_DIR}/../qt5root/usr")
    list(APPEND CMAKE_PREFIX_PATH "${CMAKE_BINARY_DIR}/../qt5root/usr")
endif()

add_subdirectory(kbe)
add_subdirectory(plugins)

option(KBE_BUILD_TESTS "Build headless regression tests" ON)
if (KBE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
