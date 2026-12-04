# Run by the openmm2 target's POST_BUILD step when OPENMM2_PORTABLE_BUILD is OFF (cmake -P, with GENERATED and
# INSTALLED set): removes the portable.txt next to the built executable (INSTALLED) only when it is the one a build
# configured with the option ON put there, the same text as the copy that build generated (GENERATED). A
# portable.txt the developer put there by hand, to make a build portable, stays.
if(NOT EXISTS "${GENERATED}" OR NOT EXISTS "${INSTALLED}")
    return()
endif()
file(READ "${GENERATED}" generated_text)
file(READ "${INSTALLED}" installed_text)
if(generated_text STREQUAL installed_text)
    file(REMOVE "${INSTALLED}")
    message(STATUS "Removed ${INSTALLED}: OPENMM2_PORTABLE_BUILD is OFF")
endif()
