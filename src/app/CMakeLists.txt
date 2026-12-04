# mm2_app: application logic shared by the executable and its tests.
# Frontend screens live in frontend/*.cpp and are picked up automatically.
file(GLOB app_frontend_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/frontend/*.cpp")
add_library(mm2_app STATIC
    Settings.cpp
    GameData.cpp
    CommandLine.cpp
    Context.cpp
    Controls.cpp
    GameInput.cpp
    ForceFeedback.cpp
    App.cpp
    SetupScreen.cpp
    RaceScreen.cpp
    DrawTrace.cpp
    FrameTiming.cpp
    IntroScreen.cpp
    ${app_frontend_sources})
target_link_libraries(mm2_app
    PUBLIC OpenMM2::core OpenMM2::vfs OpenMM2::platform OpenMM2::render OpenMM2::audio OpenMM2::ui
           OpenMM2::game OpenMM2::video OpenMM2::imgui)
# RaceScreen.cpp is large enough to overflow the default object section limit in Debug (GNU as's for MinGW, about
# 32k sections, is lower than MSVC's; LLVM's COFF writer switches to big objects by itself).
if(MSVC)
    target_compile_options(mm2_app PRIVATE /bigobj)
elseif(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(mm2_app PRIVATE -Wa,-mbig-obj)
endif()
add_library(OpenMM2::app ALIAS mm2_app)

add_executable(openmm2 main.cpp)
target_link_libraries(openmm2 PRIVATE mm2_app SDL3::SDL3)
set_target_properties(openmm2 PROPERTIES WIN32_EXECUTABLE TRUE)
# OpenMM2 developer option, off by default so that a built game uses the per-user folders as an installed one does:
# put portable.txt next to the built executable, which keeps its settings, profiles, imported game data and logs in
# "user" there instead (src/core/Paths.h). No package takes this file: the portable ZIP adds its own
# (packaging/windows/CPackPortable.cmake) and the installers have none.
option(OPENMM2_PORTABLE_BUILD "Put portable.txt next to the built openmm2 executable" OFF)
if(OPENMM2_PORTABLE_BUILD)
    if(WIN32)
        set(OPENMM2_USER_FOLDERS "%APPDATA%\\OpenMM2 and %LOCALAPPDATA%\\OpenMM2")
    else()
        set(OPENMM2_USER_FOLDERS "~/.config/openmm2 and ~/.local/share/openmm2")
    endif()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/portable.txt" CONTENT
         "This file makes this build of OpenMM2 portable: settings, driver profiles, imported game data, replays
and logs are kept in the \"user\" folder next to the executable instead of @OPENMM2_USER_FOLDERS@.
The build puts it here because it was configured with -DOPENMM2_PORTABLE_BUILD=ON; configure with
-DOPENMM2_PORTABLE_BUILD=OFF to use the per-user folders.
" @ONLY)
    add_custom_command(TARGET openmm2 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/portable.txt"
                "$<TARGET_FILE_DIR:openmm2>/portable.txt"
        VERBATIM)
elseif(EXISTS "${CMAKE_CURRENT_BINARY_DIR}/portable.txt")
    # This build was configured with the option before: remove the portable.txt it put next to the executable, but
    # only that one (the same text as the copy it generated), not one the developer put there by hand.
    add_custom_command(TARGET openmm2 POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DGENERATED=${CMAKE_CURRENT_BINARY_DIR}/portable.txt"
                "-DINSTALLED=$<TARGET_FILE_DIR:openmm2>/portable.txt"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/RemoveBuildPortable.cmake"
        VERBATIM)
endif()

if(WIN32)
    set(OPENMM2_ICON "${PROJECT_SOURCE_DIR}/packaging/icons/openmm2.ico")
    configure_file(openmm2.rc.in "${CMAKE_CURRENT_BINARY_DIR}/openmm2.rc" @ONLY)
    target_sources(openmm2 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/openmm2.rc")
endif()
if(MINGW)
    # UNICODE is defined project-wide, so SDL3 provides wWinMain.
    target_link_options(openmm2 PRIVATE -municode)
endif()
