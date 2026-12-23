# Seed the config file, never overwrite it.
#
# copy_if_different would clobber the installed INI on every build, which is
# exactly wrong for a file whose entire purpose is to be hand-edited: toggling
# a setting and rebuilding would silently revert the toggle.
if(NOT EXISTS "${DST}")
    configure_file("${SRC}" "${DST}" COPYONLY)
    message(STATUS "Seeded config: ${DST}")
endif()
