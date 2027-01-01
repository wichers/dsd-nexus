# Tests of Nexus Player, run without a screen and without a sound device
find_package(Qt6 QUIET COMPONENTS Core Gui Multimedia Quick Test)
if(NOT TARGET Qt6::Test)
    message(STATUS "Qt6 Test not found -- the tests of Nexus Player are not built")
    return()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(nexus-player-fixtures OBJECT
    fixtures.cpp
    ${CMAKE_SOURCE_DIR}/tests/iso_builder.c
)
target_include_directories(nexus-player-fixtures
    PUBLIC ${CMAKE_SOURCE_DIR}/tests
    PRIVATE ${LIBSACD_PRIVATE_DIR} ${SAUTIL_CONFIG_PATH}
)
target_link_libraries(nexus-player-fixtures PUBLIC nexus-player-objects Qt6::Test)

get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin_dir "${_qmake}" DIRECTORY)

function(add_player_test name)
    add_executable(${name} ${name}.cpp ${ARGN})
    # Objects are only passed on by the library that is linked directly
    target_link_libraries(${name} PRIVATE nexus-player-fixtures nexus-player-objects)
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    )
    add_test(NAME ${name} COMMAND ${name})
    set(_env QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software)
    if(ENABLE_ASAN)
        # See the tests of libdsdpipe. Qt and its libraries keep memory until the end.
        list(APPEND _env "ASAN_OPTIONS=detect_stack_use_after_return=0:detect_leaks=0")
    endif()
    set_tests_properties(${name} PROPERTIES TIMEOUT 120 ENVIRONMENT "${_env}")
    if(WIN32)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_qt_bin_dir};PATH=path_list_prepend:${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
    endif()
endfunction()

add_player_test(test_album)
add_player_test(test_audiooutput)
add_player_test(test_audioqueue)
add_player_test(test_dsdfeed)
add_player_test(test_player)
add_player_test(test_window ${CMAKE_SOURCE_DIR}/extras/nexus-player/qml.qrc)
if(WIN32)
    add_player_test(test_asio)
elseif(NOT APPLE)
    add_player_test(test_alsa)
endif()
