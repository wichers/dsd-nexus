# =============================================================================
# libsacdsidecar - Reader for the tag edits next to a disc image (internal)
# =============================================================================
add_library(sacdsidecar OBJECT sacd_sidecar.c sacd_sidecar.h)
target_include_directories(sacdsidecar PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sacdsidecar PRIVATE sautil)
set_target_properties(sacdsidecar PROPERTIES C_VISIBILITY_PRESET hidden)
if(MSVC)
    target_compile_options(sacdsidecar PRIVATE /W4)
else()
    target_compile_options(sacdsidecar PRIVATE -Wall -Wextra)
endif()
