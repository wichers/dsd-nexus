# =============================================================================
# CMocka Setup for Unit Testing
# =============================================================================
include(FetchContent)

FetchContent_Declare(
    cmocka
    GIT_REPOSITORY https://git.cryptomilk.org/projects/cmocka.git
    GIT_TAG cmocka-2.0.1
    GIT_SHALLOW TRUE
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
add_unit_test(test_pcm_output dsdpipe_fixtures.c)
add_unit_test(test_replaygain dsdpipe_fixtures.c)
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

# The simulated drive replaces the POSIX pass-through functions only
if(BUILD_PS3DRIVE AND NOT WIN32)
    add_unit_test(test_ps3drive)
    target_include_directories(test_ps3drive PRIVATE ${CMAKE_SOURCE_DIR}/libs/libps3drive/src)

    # Built with its own copy of the client, which does not wait long for a silent daemon
    add_unit_test(test_network_input iso_builder.c ${LIBSACD_PRIVATE_DIR}/sacd_input_network.c)
    target_compile_definitions(test_network_input PRIVATE
        REPLY_TIMEOUT_MS=300 CLOSE_TIMEOUT_MS=300)
    target_include_directories(test_network_input PRIVATE ${CMAKE_SOURCE_DIR}/libs/libsacd/proto)
    target_link_libraries(test_network_input PRIVATE nanopb tinycsocket)
endif()

if(TARGET nexus-forge)
    add_subdirectory(${CMAKE_SOURCE_DIR}/extras/nexus-forge/tests nexus-forge)
endif()

add_test_tool(test_dst_reader)
add_test_tool(bench_overlay)
