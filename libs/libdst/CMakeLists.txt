# =============================================================================
# libdst - DST decoder library (FFmpeg-based implementation)
# =============================================================================

# Source files (in src/)
set(LIBDST_SOURCES
    src/decoder.c
    src/decoder_batch.c
    src/dst_error.c
    src/dst_group.c
    src/dst_lanes.c
    src/dst_lanes_avx.c
    src/dst_lanes_avx2.c
    src/dst_lanes_neon.c
    src/dst_lanes_sse2.c
    src/dst_lanes_sse41.c
    src/frame_header.c
)

# SIMD variants, selected at run time; sources for other CPUs are empty
if(APPLE)
    # Universal builds compile each source for several architectures
    set(LIBDST_X86_PREFIX "-Xarch_x86_64;")
elseif(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64|x64|i[3-6]86")
    set(LIBDST_NOT_X86 TRUE)
endif()
if(MSVC)
    if(NOT LIBDST_NOT_X86)
        set_source_files_properties(src/dst_lanes_avx.c PROPERTIES COMPILE_OPTIONS "/arch:AVX")
        set_source_files_properties(src/dst_lanes_avx2.c PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    endif()
elseif(NOT LIBDST_NOT_X86)
    # 32-bit toolchains commonly target CPUs without SSE2
    set_source_files_properties(src/dst_lanes_sse2.c PROPERTIES COMPILE_OPTIONS "${LIBDST_X86_PREFIX}-msse2")
    set_source_files_properties(src/dst_lanes_sse41.c PROPERTIES COMPILE_OPTIONS "${LIBDST_X86_PREFIX}-msse4.1")
    set_source_files_properties(src/dst_lanes_avx.c PROPERTIES COMPILE_OPTIONS "${LIBDST_X86_PREFIX}-mavx")
    set_source_files_properties(src/dst_lanes_avx2.c PROPERTIES COMPILE_OPTIONS "${LIBDST_X86_PREFIX}-mavx2")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    # 32-bit toolchains commonly target CPUs without NEON
    include(CheckCSourceCompiles)
    check_c_source_compiles("
        #ifndef __ARM_NEON
        #error
        #endif
        int main(void) { return 0; }" LIBDST_NEON_BY_DEFAULT)
    if(NOT LIBDST_NEON_BY_DEFAULT)
        set_source_files_properties(src/dst_lanes_neon.c PROPERTIES COMPILE_OPTIONS "-march=armv7-a;-mfpu=neon")
    endif()
endif()

# Public headers (in include/libdst/)
set(LIBDST_PUBLIC_HEADERS
    include/libdst/decoder.h
    include/libdst/decoder_batch.h
    include/libdst/dst_error.h
    include/libdst/dst_export.h
)

# Create OBJECT library (combined into umbrella libdsd)
add_library(libdst OBJECT
    ${LIBDST_SOURCES}
    ${LIBDST_PUBLIC_HEADERS}
)

# Set include directories for this library
target_include_directories(libdst
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

# Output directories handled by umbrella library (libdsd)

# Link libraries (PUBLIC so consumers of libdst also link against sautil)
target_link_libraries(libdst PUBLIC sautil)


# Export macros and installation handled by umbrella library (libdsd)


# Export macro control (for dst_export.h)
# Note: USING_DLL is set on the umbrella library's INTERFACE, not here.
if(BUILD_SHARED_LIBS)
    target_compile_definitions(libdst PRIVATE DST_BUILDING_DLL)
endif()
