# Unpacks the images of tests/sacd-spec and lists their names, for tests/test_spec_images.c
#
#   cmake -DARCHIVE=<images.tar.xz> -DDESTINATION=<directory> -P unpack_test_images.cmake

file(REMOVE_RECURSE "${DESTINATION}")
file(ARCHIVE_EXTRACT INPUT "${ARCHIVE}" DESTINATION "${DESTINATION}")
file(GLOB _names RELATIVE "${DESTINATION}" "${DESTINATION}/*.iso")
list(JOIN _names "\n" _names)
file(WRITE "${DESTINATION}/names.txt" "${_names}\n")
