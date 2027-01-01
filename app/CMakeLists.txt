cmake_minimum_required(VERSION 3.19)
project(carfish C CXX) # C needed so CMAKE_C_COMPILER drives openh264's NEON asm

set(CMAKE_CXX_STANDARD 17) # protobuf >= 22 / abseil
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The RPM's %cmake names no build type, and without one NDEBUG is not defined:
# protobuf then compiles in a debug hook in thread-local storage, which crashes
# on some phones (see cmake/CheckNoTls.cmake). Release, not RelWithDebInfo: that
# one turns on QML debugging below, and %cmake passes -O2 -g by itself.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Keep the build machine's paths (and with them its user name) out of the
# binaries: __FILE__ in the generated protobuf code and in assertions would
# otherwise carry the absolute source and build directories.
add_compile_options(
    "-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=app/"
    "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/")

# DESKTOP_BUILD: build a headless binary on a regular Linux PC (no Silica,
# no sailfishapp) to test the protocol and media pipeline against a fake HU.
option(DESKTOP_BUILD "Headless host build for testing" OFF)

find_package(Qt5 COMPONENTS Core Network DBus Qml Gui Quick Sql REQUIRED)

include(FindPkgConfig)
set(DEP_MODULES
    gstreamer-1.0
    gstreamer-app-1.0
    gstreamer-video-1.0
)
if(DESKTOP_BUILD)
    add_compile_definitions(CARFISH_DESKTOP)
else()
    pkg_search_module(SAILFISH sailfishapp REQUIRED)
    # Qt on Sailfish is built against GLES2 and calls it directly.
    list(APPEND DEP_MODULES glesv2)
endif()
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET ${DEP_MODULES})

# Device-only telephony/contacts backends for the phone (dialer) pane:
#   Qt5Contacts    -> the address book (qtcontacts-sqlite)
#   commhistory-qt5 -> the recent-call log
# On the host build these are #ifdef'd out and replaced by a small mock.
if(NOT DESKTOP_BUILD)
    pkg_check_modules(PHONE REQUIRED IMPORTED_TARGET Qt5Contacts commhistory-qt5)
    set(PHONE_LINK PkgConfig::PHONE)
endif()

# carfish-lib: the Android Auto protocol and the USB / wireless transports,
# shared with other phone-side projects (https://github.com/IvanVojtko/carfish-lib).
# Found as a git submodule (external/carfish-lib), else as a checkout next to
# this repository (../carfish-lib), else as an installed CMake package.
set(CARFISH_LIB_DIR "" CACHE PATH "carfish-lib source checkout (empty = look for it)")
if(NOT CARFISH_LIB_DIR)
    foreach(dir ${CMAKE_SOURCE_DIR}/external/carfish-lib ${CMAKE_SOURCE_DIR}/../../carfish-lib)
        if(EXISTS ${dir}/CMakeLists.txt)
            get_filename_component(CARFISH_LIB_DIR ${dir} ABSOLUTE)
            break()
        endif()
    endforeach()
endif()
# The root-side part (USB gadget switch, connman WiFi) is for carfish-helper,
# which is built for the device only.
if(DESKTOP_BUILD)
    set(CARFISHLIB_SYSTEM OFF)
else()
    set(CARFISHLIB_SYSTEM ON)
endif()
if(CARFISH_LIB_DIR)
    message(STATUS "carfish-lib: ${CARFISH_LIB_DIR}")
    add_subdirectory(${CARFISH_LIB_DIR} ${CMAKE_BINARY_DIR}/carfish-lib EXCLUDE_FROM_ALL)
else()
    find_package(CarfishLib 0.1 REQUIRED)
endif()

# Bundled openh264 (Constrained Baseline H.264 encoder). We ship it inside the
# package so the app needs no system H.264 encoder on the device (a phone's
# hardware encoder is used where it works: src/media/hwencoder.cpp).
#   - Host (DESKTOP_BUILD): link the system openh264 shared library.
#   - Device target: cross/native-build the vendored source into a static lib
#     during %build and link it statically, so nothing extra ships or is Require'd.
# Either way the API headers come from the vendored tree for a single source.
set(OPENH264_SRC ${CMAKE_SOURCE_DIR}/thirdparty/openh264)
set(OPENH264_INCLUDE ${OPENH264_SRC}/codec/api)
if(DESKTOP_BUILD)
    pkg_check_modules(OPENH264 REQUIRED IMPORTED_TARGET openh264)
    set(OPENH264_LINK PkgConfig::OPENH264)
else()
    # Build out of tree (objects under the CMake build dir) so the source tree
    # and the Source0 tarball stay clean. openh264's Makefile honours SRC_PATH
    # + vpath and creates its own object subdirs under the working directory.
    set(OPENH264_OBJDIR ${CMAKE_BINARY_DIR}/openh264-obj)
    set(OPENH264_LIB ${OPENH264_OBJDIR}/libopenh264.a)
    file(MAKE_DIRECTORY ${OPENH264_OBJDIR})
    # x86 (the emulator) assembles with nasm; without it, build the C code only.
    set(OPENH264_ASM)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "86")
        find_program(NASM_PROGRAM nasm)
        if(NOT NASM_PROGRAM)
            set(OPENH264_ASM USE_ASM=No)
        endif()
    endif()
    add_custom_command(
        OUTPUT ${OPENH264_LIB}
        COMMAND ${CMAKE_COMMAND} -E env make -f ${OPENH264_SRC}/Makefile
                SRC_PATH=${OPENH264_SRC}/ libopenh264.a
                CC=${CMAKE_C_COMPILER} CXX=${CMAKE_CXX_COMPILER}
                CCAS=${CMAKE_C_COMPILER} AR=${CMAKE_AR}
                BUILDTYPE=Release V=No ${OPENH264_ASM}
        WORKING_DIRECTORY ${OPENH264_OBJDIR}
        COMMENT "Building bundled openh264 static library"
        VERBATIM)
    add_custom_target(openh264_build DEPENDS ${OPENH264_LIB})
    set(OPENH264_LINK ${OPENH264_LIB})
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

add_executable(carfish
    src/main.cpp
    src/crashlog.cpp
    src/controller.cpp
    src/apps/appregistry.cpp
    src/apps/mpriscontroller.cpp
    src/apps/phonemanager.cpp
    src/apps/phonestatus.cpp
    src/apps/voiceassistant.cpp
    src/games/doomgame.cpp
    src/games/doomview.cpp
    src/media/videosource.cpp
    src/media/hwencoder.cpp
    src/media/hwencodertest.cpp
    src/media/carvideostream.cpp
    src/media/carscreenstream.cpp
    src/media/audiosource.cpp
    src/media/aacencoder.cpp
    src/media/mainvolume.cpp
    src/media/pulserouter.cpp
    src/media/callaudiolog.cpp
    src/media/micreceiver.cpp
    src/media/carscreen.cpp
    src/media/navbridge.cpp
    src/led/ledcontroller.cpp
    src/map/tilearea.cpp
    src/map/tileproviders.cpp
    src/map/tilestore.cpp
    src/map/vectortile.cpp
    src/map/vectorpainter.cpp
    src/map/osmscouttiles.cpp
)
target_compile_definitions(carfish PRIVATE
    $<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:QT_QML_DEBUG>
)
# The version shown in the app and written to carfish.log. The RPM build passes
# -DCARFISH_VERSION=%{version}-%{release}; anything else reads the spec. It goes
# into a generated header (rewritten only when it changes), so a new version
# rebuilds the few files that show it, not the whole app.
set(CARFISH_VERSION "" CACHE STRING "Version string shown in the app and the log (empty = from rpm/carfish.spec)")
if(CARFISH_VERSION)
    set(CARFISH_APP_VERSION "${CARFISH_VERSION}")
else()
    file(STRINGS ${CMAKE_SOURCE_DIR}/rpm/carfish.spec _spec_version REGEX "^Version:")
    string(REGEX REPLACE "^Version:[ \t]*" "" _spec_version "${_spec_version}")
    set(CARFISH_APP_VERSION "${_spec_version}-dev")
endif()
message(STATUS "Carfish version: ${CARFISH_APP_VERSION}")
configure_file(${CMAKE_SOURCE_DIR}/src/version.h.in ${CMAKE_BINARY_DIR}/generated/carfish_version.h @ONLY)
target_include_directories(carfish PRIVATE
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_SOURCE_DIR}/src
    ${OPENH264_INCLUDE}
    # gecko-camera's interface only (the hardware encoder): the library is
    # loaded at run time, see src/media/hwencoder.cpp.
    ${CMAKE_SOURCE_DIR}/thirdparty/gecko-camera
    ${SAILFISH_INCLUDE_DIRS}
)
if(NOT DESKTOP_BUILD)
    add_dependencies(carfish openh264_build)
endif()
target_link_libraries(carfish
    carfish::lib
    Qt5::Quick
    Qt5::Network
    Qt5::DBus
    PkgConfig::DEPS
    ${PHONE_LINK}
    ${OPENH264_LINK}
    ${CMAKE_DL_LIBS}
    ${SAILFISH_LDFLAGS}
)
if(NOT DESKTOP_BUILD)
    add_custom_command(TARGET carfish POST_BUILD
        COMMAND ${CMAKE_COMMAND} -DREADELF=${CMAKE_READELF} -DBINARY=$<TARGET_FILE:carfish>
                -P ${CMAKE_SOURCE_DIR}/cmake/CheckNoTls.cmake
        COMMENT "Checking that carfish has no thread-local storage"
        VERBATIM)
endif()

# Desktop-only: an interactive preview of the projected car UI on a computer.
if(DESKTOP_BUILD)
    add_executable(carfish-preview
        tools/preview/preview.cpp
        src/apps/phonemanager.cpp)
    target_compile_definitions(carfish-preview PRIVATE
        CARMAIN_QML="${CMAKE_SOURCE_DIR}/carqml/CarMain.qml"
        PREVIEW_QML="${CMAKE_SOURCE_DIR}/tools/preview/preview.qml")
    target_include_directories(carfish-preview PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(carfish-preview Qt5::Quick Qt5::Gui Qt5::DBus)
endif()

# Automatic start: a user service that starts Android Auto when a car connects
# (Bluetooth or USB). Built for the host too, for testing on a private bus.
add_executable(carfish-autostartd daemon/autostartd.cpp)
target_include_directories(carfish-autostartd PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(carfish-autostartd carfish::headers Qt5::Core Qt5::DBus)
install(TARGETS carfish-autostartd RUNTIME DESTINATION bin)

# Device-only: the privileged system helper. It runs as root (via systemd) and
# drives connman, so the unprivileged app can join the car's WiFi and keep the
# internet on cellular on a stock Sailfish OS.
if(NOT DESKTOP_BUILD)
    add_executable(carfish-helper
        helper/helpermain.cpp
        helper/callercheck.cpp
        helper/contactshelper.cpp)
    target_link_libraries(carfish-helper carfish::system Qt5::Core Qt5::DBus Qt5::Sql)
    install(TARGETS carfish-helper RUNTIME DESTINATION bin)
endif()

# carfish-doom: id Software's DOOM (thirdparty/doom, GPL-2.0) with a platform
# layer for Carfish (doom/), for the car's Entertainment pane. A separate
# process: the app drives it over pipes (doom/cf_platform.h), so the engine's
# exit()-on-error and global state can't touch the app. Plain C, no deps:
# libpulse-simple is loaded at run time for the sound.
file(GLOB DOOM_ENGINE_SOURCES ${CMAKE_SOURCE_DIR}/thirdparty/doom/*.c)
add_executable(carfish-doom
    ${DOOM_ENGINE_SOURCES}
    doom/cf_main.c
    doom/cf_video.c
    doom/cf_sound.c
    doom/cf_input.c)
target_include_directories(carfish-doom PRIVATE thirdparty/doom doom)
target_compile_definitions(carfish-doom PRIVATE NORMALUNIX LINUX)
# The 1990s code needs signed char (ARM's is unsigned), tolerates no strict
# aliasing, and defines some globals in more than one file.
target_compile_options(carfish-doom PRIVATE -fsigned-char -fno-strict-aliasing -fcommon)
# Keep the build quiet about the engine's old-style C; our files keep warnings.
set_source_files_properties(${DOOM_ENGINE_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
find_package(Threads REQUIRED)
target_link_libraries(carfish-doom m Threads::Threads ${CMAKE_DL_LIBS})
install(TARGETS carfish-doom RUNTIME DESTINATION bin)

install(TARGETS carfish RUNTIME DESTINATION bin)
install(DIRECTORY qml DESTINATION share/carfish)
install(DIRECTORY carqml DESTINATION share/carfish)
install(DIRECTORY config DESTINATION share/carfish USE_SOURCE_PERMISSIONS)
install(FILES carfish.desktop carfish-open-url.desktop DESTINATION share/applications)
foreach(size 86x86 108x108 128x128 172x172)
    install(FILES icons/${size}/carfish.png DESTINATION share/icons/hicolor/${size}/apps)
endforeach()

add_custom_target(distfiles
    SOURCES
        carfish.desktop
        carfish-open-url.desktop
        rpm/carfish.spec
)

file(WRITE "${CMAKE_BINARY_DIR}/QtCreatorDeployment.txt"
    "${CMAKE_INSTALL_PREFIX}\n${CMAKE_BINARY_DIR}/carfish:bin\n")
