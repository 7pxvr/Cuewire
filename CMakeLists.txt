cmake_minimum_required(VERSION 3.10)
project(cuewire VERSION 0.3.5 DESCRIPTION "A Linux soundboard and audio router")

set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
set(FULL_VERSION_STRING "0.3.5" CACHE STRING "Full Cuewire version string")
find_package(Git QUIET)
if (Git_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --tags --abbrev=0
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        OUTPUT_VARIABLE GIT_LATEST_TAG
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE GIT_TAG_RESULT
    )
    if (GIT_TAG_RESULT EQUAL 0 AND NOT "${GIT_LATEST_TAG}" STREQUAL "")
        set(FULL_VERSION_STRING "${GIT_LATEST_TAG}")
    endif()
endif()
option(USE_FLATPAK "Allows the program to run under flatpak" OFF)

set(src
    src/main.cpp
    src/core/config/config.cpp
    src/core/hotkeys/hotkeys.cpp
    src/core/objects/data.cpp
    src/helper/audio/audio.cpp
    src/helper/icons/forward.cpp
    src/helper/icons/icons.cpp
    src/helper/misc/misc.cpp
    src/helper/queue/queue.cpp
    src/helper/systeminfo/systeminfo.cpp
    src/helper/version/check.cpp
    src/helper/ytdl/youtube-dl.cpp
    src/ui/ui.cpp
)

if (UNIX)
    list(APPEND src
        src/core/hotkeys/linux/x11.cpp
        src/helper/audio/linux/backend.cpp
        src/helper/audio/linux/pipewire/forward.cpp
        src/helper/audio/linux/pipewire/pipewire.cpp
        src/helper/audio/linux/pipewire/pipewire_routing.cpp
        src/helper/audio/linux/pulseaudio/forward.cpp
        src/helper/audio/linux/pulseaudio/pulseaudio.cpp
        src/helper/systeminfo/linux/linux-info.cpp
        src/ui/impl/qt/ui_helpers.cpp
        src/ui/impl/qt/dialogs.hpp
        src/ui/impl/qt/dialogs.cpp
        src/ui/impl/qt/settings_dialog.cpp
        src/ui/impl/qt/soundpad_dialogs.hpp
        src/ui/impl/qt/trim_dialog.cpp
        src/ui/impl/qt/hotkey_overview_dialog.cpp
        src/ui/impl/qt/recorder_dialog.cpp
        src/ui/impl/qt/qt_window.cpp
        src/ui/impl/qt/qt_window_views.cpp
        src/ui/impl/qt/qt_window_mixer.cpp
        src/ui/impl/qt/resources.qrc
    )
elseif (WIN32)
    list(APPEND src
        src/core/hotkeys/windows/windows.cpp
        src/helper/audio/windows/winsound.cpp
        src/helper/systeminfo/windows/windows-info.cpp
    )
endif()

if (WIN32)
    add_executable(soundux WIN32 ${src} "assets/icon.rc")

    set(CompilerFlags
        CMAKE_CXX_FLAGS
        CMAKE_CXX_FLAGS_DEBUG
        CMAKE_CXX_FLAGS_RELEASE
        CMAKE_CXX_FLAGS_MINSIZEREL
        CMAKE_CXX_FLAGS_RELWITHDEBINFO
        CMAKE_C_FLAGS
        CMAKE_C_FLAGS_DEBUG
        CMAKE_C_FLAGS_RELEASE
        CMAKE_C_FLAGS_MINSIZEREL
        CMAKE_C_FLAGS_RELWITHDEBINFO
    )

    foreach(CompilerFlag ${CompilerFlags})
        string(REPLACE "/MD" "/MT" ${CompilerFlag} "${${CompilerFlag}}")
        set(${CompilerFlag} "${${CompilerFlag}}" CACHE STRING "msvc compiler flags" FORCE)
        message("MSVC flags: ${CompilerFlag}:${${CompilerFlag}}")
    endforeach()

    target_compile_definitions(soundux PRIVATE WIN32_LEAN_AND_MEAN=1)
    target_compile_options(soundux PRIVATE /W4)
else()
    add_executable(soundux ${src})

    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        message(STATUS "Enabling warning and error flags for debug build")
        target_compile_options(soundux PRIVATE -Wall -Werror -Wextra -pedantic -Wno-unused-lambda-capture -Wno-gnu)
    endif()
endif()

target_compile_definitions(soundux PRIVATE SOUNDUX_VERSION="${FULL_VERSION_STRING}")
target_include_directories(soundux SYSTEM PRIVATE "src")
target_include_directories(soundux SYSTEM PRIVATE "lib/miniaudio")
target_include_directories(soundux SYSTEM PRIVATE "lib/semver/include")
target_include_directories(soundux SYSTEM PRIVATE "lib/fancypp/include")
target_include_directories(soundux SYSTEM PRIVATE "lib/json/single_include" "lib/json/single_include/nlohmann")

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
target_link_libraries(soundux PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

if (UNIX)
    list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR})
    find_package(PipeWire REQUIRED)
    find_package(Qt6 COMPONENTS Core Gui Widgets Network DBus REQUIRED)

    find_package(PulseAudio)
    find_package(X11 REQUIRED)
    target_include_directories(soundux SYSTEM PRIVATE ${X11_INCLUDE_DIR} ${PULSEAUDIO_INCLUDE_DIR} ${PipeWire_INCLUDE_DIRS} ${Spa_INCLUDE_DIRS})

    target_link_libraries(soundux PRIVATE
        ${X11_LIBRARIES}
        ${X11_Xinput_LIB}
        ${X11_XTest_LIB}
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        Qt6::DBus
    )
    set_target_properties(soundux PROPERTIES AUTOMOC ON AUTORCC ON)
    target_compile_definitions(soundux PRIVATE SOUNDUX_UI_QT=1)
endif()
if (WIN32)
    target_compile_definitions(soundux PRIVATE _CRT_SECURE_NO_WARNINGS=1 _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS=1 _UNICODE=1)
endif()

add_subdirectory(lib/backward-cpp EXCLUDE_FROM_ALL)
add_subdirectory(lib/lockpp)

add_backward(soundux)

target_link_libraries(soundux PRIVATE lockpp)

target_compile_features(soundux PRIVATE cxx_std_17)
set_target_properties(soundux PROPERTIES
                      CXX_STANDARD 17
                      CXX_EXTENSIONS OFF
                      CXX_STANDARD_REQUIRED ON)

set_target_properties(soundux PROPERTIES VERSION ${PROJECT_VERSION})
set_target_properties(soundux PROPERTIES PROJECT_NAME ${PROJECT_NAME})
set_target_properties(soundux PROPERTIES OUTPUT_NAME "cuewire")

if(USE_FLATPAK)
    target_compile_definitions(soundux PRIVATE USE_FLATPAK)
    target_link_libraries(soundux PRIVATE ${PULSEAUDIO_LIBRARY})
    install(TARGETS soundux DESTINATION bin)
else()
    set(CMAKE_INSTALL_PREFIX "/opt/cuewire" CACHE PATH "Install path prefix, prepended onto install directories." FORCE)
    install(TARGETS soundux DESTINATION .)
    install(FILES "${CMAKE_SOURCE_DIR}/deployment/cuewire.desktop" DESTINATION /usr/share/applications)
    install(FILES "${CMAKE_SOURCE_DIR}/deployment/appstream/io.github.Soundux.metainfo.xml" DESTINATION /usr/share/metainfo)
    install(FILES "${CMAKE_SOURCE_DIR}/assets/soundux.png" DESTINATION /usr/share/pixmaps RENAME cuewire.png)
endif()
