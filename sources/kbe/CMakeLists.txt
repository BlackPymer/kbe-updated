set(KBE_TARGET kbe)

set(KBE_SOURCES
    main.cpp
    mainwindow.cpp
    extendedtabwidget.cpp
    config.cpp
    pluginmanager.cpp
    guidedialog.cpp
    newfiledialog.cpp
    settingsdialog.cpp
    apptheme.cpp
    welcomewidget.cpp
    collaboration/collabserver.cpp
    collaboration/collabclient.cpp
    collaboration/collabdialog.cpp
)

set(KBE_HEADERS
    version.h
    platform.h
    mainwindow.h
    extendedtabwidget.h
    config.h
    pluginmanager.h
    guidedialog.h
    newfiledialog.h
    settingsdialog.h
    apptheme.h
    welcomewidget.h
    collaboration/collabserver.h
    collaboration/collabclient.h
    collaboration/collabdialog.h
    interfaces/plugininterface.h
    interfaces/editorinterface.h
)

add_executable(${KBE_TARGET}
    ${KBE_SOURCES}
    ${KBE_HEADERS}
    mainwindow.ui
    kbe.qrc
)

target_include_directories(${KBE_TARGET} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(${KBE_TARGET} PRIVATE ${KBE_QT_LIBS})

set_target_properties(${KBE_TARGET} PROPERTIES
    OUTPUT_NAME "kbe"
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
)

install(TARGETS ${KBE_TARGET} RUNTIME DESTINATION .)
