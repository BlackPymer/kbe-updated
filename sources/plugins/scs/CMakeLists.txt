find_library(ANTLR3C_LIBRARY NAMES antlr3c
    PATHS ${CMAKE_PREFIX_PATH}
    PATH_SUFFIXES lib lib/x86_64-linux-gnu
)
find_path(ANTLR3C_INCLUDE_DIR NAMES antlr3.h
    PATHS ${CMAKE_PREFIX_PATH}
    PATH_SUFFIXES include
)

if (NOT ANTLR3C_INCLUDE_DIR)
    find_path(ANTLR3C_INCLUDE_DIR NAMES antlr3.h
        PATHS "${PROJECT_ROOT_DIR}/../depends/antlr3c" NO_DEFAULT_PATH)
endif()

find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Concurrent)

if (NOT ANTLR3C_LIBRARY)
    message(WARNING "libantlr3c not found — SCS editor plugin will be skipped. "
                    "Install libantlr3c-dev (or set ANTLR3C_LIBRARY) and re-run CMake.")
    return()
endif()

if (NOT ANTLR3C_INCLUDE_DIR)
    set(ANTLR3C_INCLUDE_DIR "${PROJECT_ROOT_DIR}/../depends/antlr3c")
endif()

file(GLOB_RECURSE SCS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.c"
)

file(GLOB_RECURSE SCS_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

add_library(scs SHARED
    ${SCS_SOURCES}
    ${SCS_HEADERS}
    scs.qrc
    scsplugin.json
)

target_include_directories(scs PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/scsparser
    ${CMAKE_CURRENT_SOURCE_DIR}/highlightingrules
    ${ANTLR3C_INCLUDE_DIR}
    ${KBE_SOURCE_DIR}
)

target_link_libraries(scs PRIVATE ${KBE_QT_LIBS} Qt${QT_VERSION_MAJOR}::Concurrent ${ANTLR3C_LIBRARY})

set_target_properties(scs PROPERTIES
    PREFIX ""
    OUTPUT_NAME "scs"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/plugins
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/plugins
)
