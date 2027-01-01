# Tests of Nexus Forge, run without a screen and without a sound device
find_package(Qt6 QUIET COMPONENTS Core Gui Widgets Svg Multimedia Test)
if(UNIX AND NOT APPLE)
    find_package(Qt6 QUIET COMPONENTS DBus)
    find_package(ALSA QUIET)
endif()
if(NOT TARGET Qt6::Test)
    message(STATUS "Qt6 Test not found -- the tests of Nexus Forge are not built")
    return()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(nexus-forge-fixtures OBJECT
    fakeoutput.cpp
    fixtures.cpp
    ${CMAKE_SOURCE_DIR}/tests/gated_input.c
    ${CMAKE_SOURCE_DIR}/tests/iso_builder.c
)
target_include_directories(nexus-forge-fixtures
    PUBLIC ${CMAKE_SOURCE_DIR}/tests
    PRIVATE ${LIBSACD_PRIVATE_DIR} ${SAUTIL_CONFIG_PATH}
)
target_link_libraries(nexus-forge-fixtures PUBLIC nexus-forge-objects Qt6::Test)

get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qt_bin_dir "${_qmake}" DIRECTORY)

function(add_forge_test name)
    add_executable(${name} ${name}.cpp ${CMAKE_SOURCE_DIR}/extras/nexus-forge/resources.qrc)
    # Objects are only passed on by the library that is linked directly
    target_link_libraries(${name} PRIVATE nexus-forge-fixtures nexus-forge-objects)
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    )
    add_test(NAME ${name} COMMAND ${name})
    set(_env QT_QPA_PLATFORM=offscreen QT_MEDIA_BACKEND=none)   # As main() does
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

add_forge_test(test_applog)
add_forge_test(test_discinfo)
add_forge_test(test_discsource)
add_forge_test(test_disclibrary)
add_forge_test(test_disccopier)
add_forge_test(test_discplayer)
add_forge_test(test_progressstats)
add_forge_test(test_conversionqueue)
add_forge_test(test_outputsettings)
add_forge_test(test_namefields)
add_forge_test(test_icons)
add_forge_test(test_fusionstyle)
add_forge_test(test_tones)
add_forge_test(test_sidebar)
add_forge_test(test_queuepage)
add_forge_test(test_mainwindow)
add_forge_test(test_audiooutput)
add_forge_test(test_audioqueue)
add_forge_test(test_dsdfeed)
add_forge_test(test_player)
add_forge_test(test_soundmenus)
if(WIN32)
    add_forge_test(test_asio)
elseif(NOT APPLE)
    add_forge_test(test_alsa)
endif()

# The original server, see tests/sacd_ripper
if(TARGET sacd_ripper_daemon)
    target_sources(test_discsource PRIVATE ${CMAKE_SOURCE_DIR}/tests/ripper_daemon.c)
    target_include_directories(test_discsource PRIVATE ${cmocka_SOURCE_DIR}/include)
    target_link_libraries(test_discsource PRIVATE cmocka)
    target_compile_definitions(test_discsource PRIVATE HAVE_RIPPER_DAEMON
        RIPPER_DAEMON_PATH="$<TARGET_FILE:sacd_ripper_daemon>")
    if(CMAKE_CROSSCOMPILING_EMULATOR)
        target_compile_definitions(test_discsource PRIVATE
            RIPPER_DAEMON_EMULATOR="${CMAKE_CROSSCOMPILING_EMULATOR}")
    endif()
    add_dependencies(test_discsource sacd_ripper_daemon)
endif()
