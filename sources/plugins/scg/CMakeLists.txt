file(GLOB_RECURSE SCG_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)

file(GLOB_RECURSE SCG_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

# The legacy Phonon-based video viewer was never part of the qmake build and
# depends on Qt4 Phonon.  Keep the source in the tree, but do not compile it.
list(FILTER SCG_SOURCES EXCLUDE REGEX "/scgcontentvideo\\.cpp$")
list(FILTER SCG_HEADERS EXCLUDE REGEX "/scgcontentvideo\\.h$")

add_library(scg SHARED
    ${SCG_SOURCES}
    ${SCG_HEADERS}
    scg.qrc
    scgplugin.json
)

target_include_directories(scg PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/gwf
    ${CMAKE_CURRENT_SOURCE_DIR}/commands
    ${CMAKE_CURRENT_SOURCE_DIR}/modes
    ${CMAKE_CURRENT_SOURCE_DIR}/arrangers
    ${CMAKE_CURRENT_SOURCE_DIR}/select
    ${KBE_SOURCE_DIR}
)

target_link_libraries(scg PRIVATE ${KBE_QT_LIBS})

set_target_properties(scg PROPERTIES
    PREFIX ""
    OUTPUT_NAME "scg"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/plugins
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/plugins
)

if (WIN32)
    # ELF shared libraries export every symbol; PE DLLs do not.  The Windows
    # regression tests link against scg, so export its API explicitly.
    if (MINGW)
        target_link_options(scg PRIVATE -Wl,--export-all-symbols)
    else()
        set_target_properties(scg PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    endif()
endif()

# Keep the plugin metadata next to the binary for debugging/inspection.
add_custom_command(TARGET scg POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scgplugin.json"
        "$<TARGET_FILE_DIR:scg>/scgplugin.json"
)
