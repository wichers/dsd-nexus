# =============================================================================
# libdsdid3 - Text frames for the ID3v2 tags that the libraries write (internal)
# =============================================================================
add_library(dsdid3 OBJECT dsd_id3.c dsd_id3.h)
target_include_directories(dsdid3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dsdid3 PUBLIC id3v2lib PRIVATE sautil)
set_target_properties(dsdid3 PROPERTIES C_VISIBILITY_PRESET hidden)
if(MSVC)
    target_compile_options(dsdid3 PRIVATE /W4)
else()
    target_compile_options(dsdid3 PRIVATE -Wall -Wextra)
endif()
