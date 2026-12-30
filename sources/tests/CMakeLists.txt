add_executable(kbe_tests
    scene_tests.cpp
)

target_include_directories(kbe_tests PRIVATE
    ${PROJECT_ROOT_DIR}/plugins/scg
    ${PROJECT_ROOT_DIR}/plugins/scg/gwf
    ${PROJECT_ROOT_DIR}/plugins/scg/commands
    ${PROJECT_ROOT_DIR}/plugins/scg/modes
    ${PROJECT_ROOT_DIR}/kbe
)

target_link_libraries(kbe_tests PRIVATE scg ${KBE_QT_LIBS})

add_executable(collab_tests
    collab_tests.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabserver.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabclient.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabstate.cpp
)

target_include_directories(collab_tests PRIVATE ${PROJECT_ROOT_DIR}/kbe)
target_link_libraries(collab_tests PRIVATE ${KBE_QT_LIBS})

find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Test QUIET)

if (TARGET Qt${QT_VERSION_MAJOR}::Test)
    add_executable(ui_tests
        ui_tests.cpp
    )

    target_include_directories(ui_tests PRIVATE
        ${PROJECT_ROOT_DIR}/kbe
        ${PROJECT_ROOT_DIR}/plugins/scg
        ${PROJECT_ROOT_DIR}/plugins/scg/modes
    )
    target_link_libraries(ui_tests PRIVATE scg ${KBE_QT_LIBS} Qt${QT_VERSION_MAJOR}::Test)
    list(APPEND KBE_TEST_TARGETS ui_tests)
endif()

add_executable(live_tests
    live_tests.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabserver.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabclient.cpp
    ${PROJECT_ROOT_DIR}/kbe/collaboration/collabstate.cpp
)

target_include_directories(live_tests PRIVATE
    ${PROJECT_ROOT_DIR}/kbe
    ${PROJECT_ROOT_DIR}/plugins/scg
)
target_link_libraries(live_tests PRIVATE scg ${KBE_QT_LIBS})

foreach(_test kbe_tests collab_tests live_tests ${KBE_TEST_TARGETS})
    add_test(NAME ${_test} COMMAND ${_test})
    set_tests_properties(${_test} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    )
endforeach()

find_package(Python3 3.8 QUIET COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
    add_test(NAME tool_tests
        COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_ROOT_DIR}/../tests/test_tools.py")
endif()
