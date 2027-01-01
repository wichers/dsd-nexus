# =============================================================================
# CMocka Setup for Unit Testing
# =============================================================================
include(FetchContent)

# Files of an extracted archive get the time of extraction, so that a new version is built again
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# CMake tries the addresses in this order. Both must have the same archive, on different servers.
FetchContent_Declare(
    cmocka
    URL https://cmocka.org/files/2.0/cmocka-2.0.1.tar.xz
        https://sources.buildroot.net/cmocka/cmocka-2.0.1.tar.xz
    URL_HASH SHA256=3f3533382ba29ab3abf5c4f4b27b79d165f0df51ea587de749b11b68b4019180
    INACTIVITY_TIMEOUT 30
)

# Disable cmocka examples and tests
set(WITH_EXAMPLES OFF CACHE BOOL "" FORCE)
set(UNIT_TESTING OFF CACHE BOOL "" FORCE)

# Force cmocka to build as static (tests link statically)
set(_saved_BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
# cmocka's CPackConfig.cmake may include CPack; this is harmless because
# cmake/packaging.cmake re-includes CPack with our own configuration later.
FetchContent_MakeAvailable(cmocka)
set(BUILD_SHARED_LIBS ${_saved_BUILD_SHARED_LIBS})

# Disable warnings for cmocka (third-party library)
if(TARGET cmocka)
    if(MSVC)
        target_compile_options(cmocka PRIVATE /W0)
    else()
        target_compile_options(cmocka PRIVATE -w)
    endif()
endif()

# =============================================================================
# Library Private Include Directories (for testing internal functions)
# =============================================================================
set(LIBDSDIFF_PRIVATE_DIR ${CMAKE_SOURCE_DIR}/libs/libdsdiff/src)
set(LIBDSF_PRIVATE_DIR ${CMAKE_SOURCE_DIR}/libs/libdsf/src)
set(LIBSACD_PRIVATE_DIR ${CMAKE_SOURCE_DIR}/libs/libsacd/src)
set(LIBSACDVFS_PRIVATE_DIR ${CMAKE_SOURCE_DIR}/libs/libsacdvfs/src)
set(LIBDST_PRIVATE_DIR ${CMAKE_SOURCE_DIR}/libs/libdst/src)
set(LIBSAUTIL_DIR ${CMAKE_SOURCE_DIR}/libs/libsautil)

# =============================================================================
# Target helpers
# =============================================================================
set(TEST_PRIVATE_DIRS
    ${LIBDSDIFF_PRIVATE_DIR}
    ${LIBDSF_PRIVATE_DIR}
    ${LIBSACD_PRIVATE_DIR}
    ${LIBSACDVFS_PRIVATE_DIR}
    ${LIBDST_PRIVATE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/libdsdpipe/src
)

# Program that needs arguments or real discs: built, but not run by CTest
function(add_test_tool name)
    add_executable(${name} ${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE libdsd_static)
    target_include_directories(${name} PRIVATE ${TEST_PRIVATE_DIRS} ${SAUTIL_CONFIG_PATH})
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    )
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4)
    endif()
endfunction()

# CMocka test run by CTest in its own directory, so tests can run in parallel
function(add_unit_test name)
    add_test_tool(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE cmocka)
    target_include_directories(${name} PRIVATE ${cmocka_SOURCE_DIR}/include)
    set(_dir ${CMAKE_BINARY_DIR}/tests/${name}_work)
    file(MAKE_DIRECTORY ${_dir})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY ${_dir} TIMEOUT 300)
    if(WIN32)
        # Shared libraries that the tests need are next to the programs
        set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
    endif()
endfunction()

# Encoding takes most of the time of the tests that need DST audio
if(NOT MSVC)
    set_source_files_properties(dst_encoder.c PROPERTIES
        COMPILE_OPTIONS "-O2;-fno-sanitize=all")
endif()

# =============================================================================
# Tests
# =============================================================================
add_unit_test(test_dsdiff_markers)
add_unit_test(test_dsdiff_io)
add_unit_test(test_dsdiff_file)
add_unit_test(test_dsdiff_read)
add_unit_test(test_dsdiff_modify)
add_unit_test(test_dsdiff_write)
add_unit_test(test_dsdiff_malformed)
add_unit_test(test_dst_write)
add_unit_test(test_dst_decoder dst_encoder.c)
add_unit_test(test_dst_lanes dst_encoder.c)
add_unit_test(test_dsf_file)
add_unit_test(test_dsf_errors)
add_unit_test(test_sacd_reader iso_builder.c)
add_unit_test(test_sacd_drive iso_builder.c)
add_unit_test(test_sacd_copy gated_input.c iso_builder.c)
add_unit_test(test_sacd_vfs iso_builder.c dst_encoder.c dsf_expected.c)
add_unit_test(test_overlay iso_builder.c)
add_unit_test(test_dsdpcm)
add_unit_test(test_dsdpipe dsdpipe_fixtures.c iso_builder.c dst_encoder.c dsf_expected.c)
add_unit_test(test_names dsdpipe_fixtures.c)
add_unit_test(test_play dsdpipe_fixtures.c iso_builder.c)
add_unit_test(test_pcm_output dsdpipe_fixtures.c)
add_unit_test(test_replaygain dsdpipe_fixtures.c)
if(DSDPIPE_WAVPACK_INCLUDE_DIR)
    add_unit_test(test_wavpack dsdpipe_fixtures.c)
    target_include_directories(test_wavpack PRIVATE ${DSDPIPE_WAVPACK_INCLUDE_DIR})
endif()
add_unit_test(test_dsdpipe_errors dsdpipe_fixtures.c)
add_unit_test(test_dsdpipe_copy
    dsdpipe_fixtures.c dsf_expected.c dst_encoder.c gated_input.c iso_builder.c)
add_unit_test(test_disc_log dsdpipe_fixtures.c iso_builder.c)
add_unit_test(test_sacd_tags dsdpipe_fixtures.c gated_input.c iso_builder.c)
add_unit_test(test_sautil)

set(DSDCTL_DIR ${CMAKE_SOURCE_DIR}/extras/dsdctl)
add_unit_test(test_dsdctl dsdpipe_fixtures.c iso_builder.c dst_encoder.c dsf_expected.c
    ${DSDCTL_DIR}/cli_common.c ${DSDCTL_DIR}/cli_copy.c ${DSDCTL_DIR}/cmd_convert.c)
target_include_directories(test_dsdctl PRIVATE ${DSDCTL_DIR} ${CMAKE_BINARY_DIR}/include)

# The images take a lot of space, so they are only there while the test runs
set(SPEC_IMAGES_DIR ${CMAKE_BINARY_DIR}/tests/sacd-spec)
add_unit_test(test_spec_images spec_images.c sha256.c virtual_files.c dsdpipe_fixtures.c iso_builder.c
    ${DSDCTL_DIR}/cli_common.c ${DSDCTL_DIR}/cli_copy.c ${DSDCTL_DIR}/cmd_convert.c
    ${DSDCTL_DIR}/cmd_info.c)
target_include_directories(test_spec_images PRIVATE ${DSDCTL_DIR} ${CMAKE_BINARY_DIR}/include)
target_compile_definitions(test_spec_images PRIVATE SPEC_IMAGES_DIR="${SPEC_IMAGES_DIR}")
add_test(NAME unpack_spec_images COMMAND ${CMAKE_COMMAND}
    -DARCHIVE=${CMAKE_CURRENT_SOURCE_DIR}/sacd-spec/images.tar.xz -DDESTINATION=${SPEC_IMAGES_DIR}
    -P ${CMAKE_SOURCE_DIR}/cmake/unpack_test_images.cmake)
add_test(NAME remove_spec_images COMMAND ${CMAKE_COMMAND} -E rm -rf ${SPEC_IMAGES_DIR})
set_tests_properties(unpack_spec_images PROPERTIES FIXTURES_SETUP spec_images)
set_tests_properties(remove_spec_images PROPERTIES FIXTURES_CLEANUP spec_images)
set_tests_properties(test_spec_images PROPERTIES FIXTURES_REQUIRED spec_images)

# Discs that authoring software made of our Edit Masters
set(SADIE_IMAGES_DIR ${CMAKE_BINARY_DIR}/tests/sadie)
add_unit_test(test_sadie_images virtual_files.c dsdpipe_fixtures.c dsf_expected.c dst_encoder.c)
target_compile_definitions(test_sadie_images PRIVATE SADIE_IMAGES_DIR="${SADIE_IMAGES_DIR}")
add_test(NAME unpack_sadie_images COMMAND ${CMAKE_COMMAND}
    -DARCHIVE=${CMAKE_CURRENT_SOURCE_DIR}/sadie/images.tar.xz -DDESTINATION=${SADIE_IMAGES_DIR}
    -P ${CMAKE_SOURCE_DIR}/cmake/unpack_test_images.cmake)
add_test(NAME remove_sadie_images COMMAND ${CMAKE_COMMAND} -E rm -rf ${SADIE_IMAGES_DIR})
set_tests_properties(unpack_sadie_images PROPERTIES FIXTURES_SETUP sadie_images)
set_tests_properties(remove_sadie_images PROPERTIES FIXTURES_CLEANUP sadie_images)
set_tests_properties(test_sadie_images PROPERTIES FIXTURES_REQUIRED sadie_images)

# The simulated drive replaces the POSIX pass-through functions only
if(BUILD_PS3DRIVE AND NOT WIN32)
    add_unit_test(test_ps3drive)
    target_include_directories(test_ps3drive PRIVATE ${CMAKE_SOURCE_DIR}/libs/libps3drive/src)

    # Built with its own copy of the client, which does not wait long for a silent daemon
    # The original daemon: a program of its own, because of its licence
    set(RIPPER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/sacd_ripper)
    file(GLOB _ripper_sources ${RIPPER_DIR}/upstream/libs/*/*.c)
    find_package(Threads REQUIRED)
    add_executable(sacd_ripper_daemon ${RIPPER_DIR}/daemon.c ${_ripper_sources})
    target_include_directories(sacd_ripper_daemon PRIVATE ${RIPPER_DIR}/ps3
        ${RIPPER_DIR}/upstream/libs/libcommon ${RIPPER_DIR}/upstream/libs/libsacd)
    target_compile_options(sacd_ripper_daemon PRIVATE -std=gnu11 -w -fno-sanitize=all)
    target_link_libraries(sacd_ripper_daemon PRIVATE Threads::Threads)
    set_target_properties(sacd_ripper_daemon PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)

    add_unit_test(test_network_input
        fake_daemon.c iso_builder.c ripper_daemon.c ${LIBSACD_PRIVATE_DIR}/sacd_input_network.c)
    target_compile_definitions(test_network_input PRIVATE
        REPLY_TIMEOUT_MS=300 CLOSE_TIMEOUT_MS=300)
    target_include_directories(test_network_input PRIVATE ${CMAKE_SOURCE_DIR}/libs/libsacd/proto)
    target_link_libraries(test_network_input PRIVATE nanopb tinycsocket)

    foreach(_test test_sadie_images test_spec_images)
        target_sources(${_test} PRIVATE ripper_daemon.c)
        target_compile_definitions(${_test} PRIVATE HAVE_RIPPER_DAEMON)
    endforeach()
    foreach(_test test_network_input test_sadie_images test_spec_images)
        target_compile_definitions(${_test} PRIVATE
            RIPPER_DAEMON_PATH="$<TARGET_FILE:sacd_ripper_daemon>")
        add_dependencies(${_test} sacd_ripper_daemon)
        if(CMAKE_CROSSCOMPILING_EMULATOR)
            target_compile_definitions(${_test} PRIVATE
                RIPPER_DAEMON_EMULATOR="${CMAKE_CROSSCOMPILING_EMULATOR}")
        endif()
    endforeach()
endif()

if(TARGET nexus-forge)
    add_subdirectory(${CMAKE_SOURCE_DIR}/extras/nexus-forge/tests nexus-forge)
endif()

add_test_tool(test_dst_reader)
add_test_tool(bench_overlay)
