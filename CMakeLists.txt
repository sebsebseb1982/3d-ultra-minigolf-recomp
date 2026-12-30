cmake_minimum_required(VERSION 3.21)
project(minigolf-reconstruction VERSION 0.0.0 LANGUAGES C CXX)

option(MINIGOLF_BUILD_SDL "Build the game, which needs SDL2" ON)
option(MINIGOLF_BUILD_TESTS "Build host-side tests" ON)
set(MINIGOLF_VERSION "" CACHE STRING "Version reported by minigolf --version (default: project version)")
set(MINIGOLF_SDL2_STUB_LIB "" CACHE FILEPATH "AArch64 SDL2 link-only stub (PortMaster)")
set(MINIGOLF_SDL2_HEADERS "" CACHE PATH "SDL2 headers for the PortMaster stub")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(minigolf_core STATIC
    src/core/archive.cpp
    src/core/bmx.cpp
    src/core/json.cpp
    src/core/lzo.cpp
    src/core/palette.cpp
    src/core/pe_resource.cpp
    src/core/rbx.cpp
    src/core/release.cpp
    src/core/self_update.cpp
    src/core/sha256.cpp
    src/core/translation.cpp
    src/core/update_checker.cpp
    src/core/win_resources.cpp
    src/core/data_locator.cpp
)
target_include_directories(minigolf_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
find_package(Threads REQUIRED)
target_link_libraries(minigolf_core PUBLIC Threads::Threads)

add_library(minigolf_engine STATIC
    src/engine/cd_music.cpp
    src/engine/course.cpp
    src/engine/font.cpp
    src/engine/midi.cpp
    src/engine/resource.cpp
    src/engine/scene.cpp
    src/engine/screen.cpp
    src/engine/truetype.cpp
    src/engine/video.cpp
    src/engine/wax.cpp
)
target_link_libraries(minigolf_engine PUBLIC minigolf_core)

add_library(minigolf_game STATIC
    src/game/ball.cpp
    src/game/collision.cpp
    src/game/computer_player.cpp
    src/game/configuration.cpp
    src/game/course_data.cpp
    src/game/course_map.cpp
    src/game/course_renderer.cpp
    src/game/course_state.cpp
    src/game/course_view.cpp
    src/game/enhancements.cpp
    src/game/extra_courses.cpp
    src/game/geometry.cpp
    src/game/input.cpp
    src/game/known_course_maps.cpp
    src/game/leaderboard.cpp
    src/game/match.cpp
    src/game/putter.cpp
    src/game/records.cpp
    src/game/rehearsal.cpp
    src/game/script.cpp
    src/game/session.cpp
    src/game/simulation.cpp
    src/game/vector.cpp
)
target_link_libraries(minigolf_game PUBLIC minigolf_engine)

add_library(minigolf_network STATIC
    src/network/frame.cpp
    src/network/online_game.cpp
    src/network/room.cpp
    src/network/socket.cpp
)
target_link_libraries(minigolf_network PUBLIC minigolf_game)
if(WIN32)
    target_link_libraries(minigolf_network PUBLIC ws2_32)
endif()

add_library(minigolf_ui STATIC
    src/ui/about.cpp
    src/ui/assets.cpp
    src/ui/canvas.cpp
    src/ui/dialog.cpp
    src/ui/edition.cpp
    src/ui/menu_bar.cpp
    src/ui/menus.cpp
    src/ui/network_menus.cpp
    src/ui/port_menus.cpp
    src/ui/scorecard.cpp
    src/ui/signs.cpp
)
target_link_libraries(minigolf_ui PUBLIC minigolf_network)

add_executable(minigolf-data
    tools/native/computer_check.cpp
    tools/native/minigolf_data.cpp
    tools/native/network_check.cpp
    tools/native/play_check.cpp
)
target_link_libraries(minigolf-data PRIVATE minigolf_network)

if(NOT MSVC)
    # Merged multiplications and additions, usual on ARM, round differently:
    # the balls would not follow the same paths everywhere.
    foreach(library minigolf_core minigolf_engine minigolf_game minigolf_network minigolf_ui)
        target_compile_options(${library} PUBLIC -ffp-contract=off)
    endforeach()
endif()
if(MSVC)
    target_compile_options(minigolf_core PRIVATE /W4 /permissive-)
    target_compile_options(minigolf_engine PRIVATE /W4 /permissive-)
    target_compile_options(minigolf_game PRIVATE /W4 /permissive-)
    target_compile_options(minigolf_network PRIVATE /W4 /permissive-)
    target_compile_options(minigolf_ui PRIVATE /W4 /permissive-)
    target_compile_options(minigolf-data PRIVATE /W4 /permissive-)
else()
    target_compile_options(minigolf_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(minigolf_engine PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(minigolf_game PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(minigolf_network PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(minigolf_ui PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(minigolf-data PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MINIGOLF_BUILD_SDL)
    if(MINIGOLF_SDL2_STUB_LIB)
        if(NOT MINIGOLF_SDL2_HEADERS)
            message(FATAL_ERROR "MINIGOLF_SDL2_HEADERS is required with the SDL2 stub")
        endif()
        add_library(minigolf_sdl2 SHARED IMPORTED GLOBAL)
        set_target_properties(minigolf_sdl2 PROPERTIES
            IMPORTED_LOCATION "${MINIGOLF_SDL2_STUB_LIB}"
            IMPORTED_SONAME "libSDL2-2.0.so.0"
            INTERFACE_INCLUDE_DIRECTORIES "${MINIGOLF_SDL2_HEADERS}"
        )
        set(MINIGOLF_SDL2_TARGET minigolf_sdl2)
    else()
        find_package(SDL2 CONFIG QUIET)
        if(TARGET SDL2::SDL2)
            set(MINIGOLF_SDL2_TARGET SDL2::SDL2)
        elseif(TARGET SDL2::SDL2-static)
            set(MINIGOLF_SDL2_TARGET SDL2::SDL2-static)
        else()
            include(FetchContent)
            set(SDL_SHARED OFF CACHE BOOL "" FORCE)
            set(SDL_STATIC ON CACHE BOOL "" FORCE)
            set(SDL_TEST OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(SDL2
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
                    https://www.libsdl.org/release/SDL2-2.32.10.tar.gz
                URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
            )
            FetchContent_MakeAvailable(SDL2)
            if(TARGET SDL2::SDL2-static)
                set(MINIGOLF_SDL2_TARGET SDL2::SDL2-static)
            else()
                set(MINIGOLF_SDL2_TARGET SDL2::SDL2)
            endif()
        endif()
    endif()

    add_executable(minigolf
        src/main.cpp
        src/platform/application.cpp
        src/platform/course_viewer.cpp
        src/platform/game_window.cpp
        src/platform/http_get.cpp
        src/platform/music.cpp
        src/platform/process.cpp
        src/platform/sdl_audio.cpp
        src/platform/sdl_display.cpp
        src/platform/sdl_platform.cpp
    )
    target_link_libraries(minigolf PRIVATE minigolf_ui ${MINIGOLF_SDL2_TARGET})
    if(WIN32)
        target_link_libraries(minigolf PRIVATE winmm winhttp)
    endif()
    # Next to the program, where it looks for them.
    add_custom_command(TARGET minigolf POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/languages" "$<TARGET_FILE_DIR:minigolf>/languages")
    if(MINIGOLF_VERSION)
        set(minigolf_reported_version "${MINIGOLF_VERSION}")
    else()
        set(minigolf_reported_version "${PROJECT_VERSION}")
    endif()
    target_compile_definitions(minigolf PRIVATE MINIGOLF_VERSION="${minigolf_reported_version}")
    if(TARGET SDL2::SDL2main)
        target_link_libraries(minigolf PRIVATE SDL2::SDL2main)
    endif()
    if(MSVC)
        target_compile_options(minigolf PRIVATE /W4 /permissive-)
    else()
        target_compile_options(minigolf PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

foreach(target minigolf-data minigolf)
    if(TARGET ${target})
        set_target_properties(${target} PROPERTIES
            SKIP_BUILD_RPATH TRUE
            BUILD_WITH_INSTALL_RPATH TRUE
            INSTALL_RPATH ""
        )
    endif()
endforeach()

if(WIN32)
    # Drawn by tools/make_icon.py: the icon of the original game stays out.
    foreach(target minigolf-data minigolf)
        if(TARGET ${target})
            target_sources(${target} PRIVATE src/platform/icon.rc)
        endif()
    endforeach()
    set_source_files_properties(src/platform/icon.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/icon.ico")
endif()

include(GNUInstallDirs)
install(TARGETS minigolf-data RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(TARGET minigolf)
    install(TARGETS minigolf RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY languages DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(MINIGOLF_BUILD_TESTS)
    enable_testing()
    add_executable(minigolf-core-tests tests/core_tests.cpp)
    target_link_libraries(minigolf-core-tests PRIVATE minigolf_core)
    add_test(NAME core COMMAND minigolf-core-tests)

    add_executable(minigolf-bmx-tests tests/bmx_tests.cpp)
    target_link_libraries(minigolf-bmx-tests PRIVATE minigolf_core)
    add_test(NAME bmx COMMAND minigolf-bmx-tests)

    add_executable(minigolf-resource-tests tests/resource_tests.cpp)
    target_link_libraries(minigolf-resource-tests PRIVATE minigolf_engine)
    add_test(NAME resource COMMAND minigolf-resource-tests)

    add_executable(minigolf-scene-tests tests/scene_tests.cpp)
    target_link_libraries(minigolf-scene-tests PRIVATE minigolf_engine)
    add_test(NAME scene COMMAND minigolf-scene-tests)

    add_executable(minigolf-media-tests tests/media_tests.cpp)
    target_link_libraries(minigolf-media-tests PRIVATE minigolf_engine)
    add_test(NAME media COMMAND minigolf-media-tests)

    add_executable(minigolf-game-tests tests/game_tests.cpp)
    target_link_libraries(minigolf-game-tests PRIVATE minigolf_game)
    add_test(NAME game COMMAND minigolf-game-tests)

    add_executable(minigolf-network-tests tests/network_tests.cpp)
    target_link_libraries(minigolf-network-tests PRIVATE minigolf_network)
    add_test(NAME network COMMAND minigolf-network-tests)

    add_executable(minigolf-ui-tests tests/ui_tests.cpp)
    target_link_libraries(minigolf-ui-tests PRIVATE minigolf_ui)
    add_test(NAME ui COMMAND minigolf-ui-tests)

    add_executable(minigolf-port-tests tests/port_tests.cpp)
    target_link_libraries(minigolf-port-tests PRIVATE minigolf_game)
    add_test(NAME port COMMAND minigolf-port-tests)

    add_executable(minigolf-update-tests tests/update_tests.cpp)
    target_link_libraries(minigolf-update-tests PRIVATE minigolf_core)
    add_test(NAME update COMMAND minigolf-update-tests)

    set(MINIGOLF_PYTHON_EXECUTABLE "" CACHE FILEPATH "Optional explicit Python for tool tests")
    if(MINIGOLF_PYTHON_EXECUTABLE)
        set(Python3_EXECUTABLE "${MINIGOLF_PYTHON_EXECUTABLE}" CACHE FILEPATH "" FORCE)
    endif()
    if(NOT Python3_EXECUTABLE)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(NOT Python3_Interpreter_FOUND)
            if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.venv/Scripts/python.exe")
                set(Python3_EXECUTABLE "${CMAKE_CURRENT_SOURCE_DIR}/.venv/Scripts/python.exe" CACHE FILEPATH "" FORCE)
            elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.venv/bin/python")
                set(Python3_EXECUTABLE "${CMAKE_CURRENT_SOURCE_DIR}/.venv/bin/python" CACHE FILEPATH "" FORCE)
            endif()
        endif()
    endif()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME python-deps
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_python_deps.py")
    add_test(NAME python-tools
        COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s tests -p "test_*.py" -v)
    set_tests_properties(python-deps python-tools PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(python-tools PROPERTIES DEPENDS python-deps)

    if(TARGET minigolf)
        add_executable(minigolf-sdl-pixel-tests tests/sdl_pixel_tests.cpp)
        target_include_directories(minigolf-sdl-pixel-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(minigolf-sdl-pixel-tests PRIVATE ${MINIGOLF_SDL2_TARGET})
        if(TARGET SDL2::SDL2main)
            target_link_libraries(minigolf-sdl-pixel-tests PRIVATE SDL2::SDL2main)
        endif()
        add_executable(minigolf-exit-hotkey-tests tests/exit_hotkey_tests.cpp)
        target_include_directories(minigolf-exit-hotkey-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(minigolf-exit-hotkey-tests PRIVATE ${MINIGOLF_SDL2_TARGET})
        if(TARGET SDL2::SDL2main)
            target_link_libraries(minigolf-exit-hotkey-tests PRIVATE SDL2::SDL2main)
        endif()
        add_test(NAME exit-hotkey COMMAND minigolf-exit-hotkey-tests)
        add_test(NAME sdl-pixel COMMAND minigolf-sdl-pixel-tests)
        add_test(NAME sdl-smoke COMMAND minigolf --smoke-test --frames 2)
        set_tests_properties(exit-hotkey sdl-pixel sdl-smoke PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    endif()
endif()
