cmake_minimum_required(VERSION 3.14)
project(ipcall CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(PJPROJECT REQUIRED libpjproject)
find_package(PNG REQUIRED)

# ── Version: yymmdd-HHHHH (build date + 5-char git hash) ─────────────────────
string(TIMESTAMP IPCALL_DATE "%y%m%d")
execute_process(
    COMMAND git rev-parse --short=5 HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE IPCALL_GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT IPCALL_GIT_HASH)
    set(IPCALL_GIT_HASH "00000")
endif()
set(IPCALL_VERSION "${IPCALL_DATE}-${IPCALL_GIT_HASH}")
message(STATUS "ipcall version: ${IPCALL_VERSION}")

find_library(READLINE_LIB readline)
find_path(READLINE_INC readline/readline.h)

# ── CLI target (unchanged) ────────────────────────────────────────────────────
add_executable(ipcall
    src/main.cpp
    src/phone.cpp
    src/ui/video/lvgl_vid_dev.c
)

target_include_directories(ipcall PRIVATE
    ${PJPROJECT_INCLUDE_DIRS}
    src
    src/ui/video
)

target_compile_options(ipcall PRIVATE
    ${PJPROJECT_CFLAGS_OTHER}
    -Wall -Wextra -Wno-unused-parameter
)

target_compile_definitions(ipcall PRIVATE
    IPCALL_VERSION="${IPCALL_VERSION}"
)

target_link_directories(ipcall PRIVATE ${PJPROJECT_LIBRARY_DIRS})
target_link_libraries(ipcall PRIVATE ${PJPROJECT_STATIC_LIBRARIES} PNG::PNG)

if(READLINE_LIB AND READLINE_INC)
    target_include_directories(ipcall PRIVATE ${READLINE_INC})
    target_link_libraries(ipcall PRIVATE ${READLINE_LIB})
else()
    message(FATAL_ERROR "libreadline-dev not found — install it with: apt install libreadline-dev")
endif()

add_custom_command(TARGET ipcall POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ipcall>
            $<TARGET_FILE_DIR:ipcall>/ipcall.${CMAKE_SYSTEM_PROCESSOR}
)

# ── LVGL UI target ────────────────────────────────────────────────────────────

# SDL2 (required for LVGL display driver)
pkg_check_modules(SDL2 sdl2)

if(SDL2_FOUND)
    # LVGL via FetchContent
    include(FetchContent)

    # Tell LVGL where to find lv_conf.h
    set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE PATH "LVGL config" FORCE)

    # CMake on Windows (MSYS2) does not translate /opt → C:/msys64/opt,
    # so check both the POSIX path (Linux) and the MSYS2 Windows path.
    if(EXISTS /opt/lvgl)
        set(LVGL_GIT_REPO /opt/lvgl)
    elseif(EXISTS "C:/msys64/opt/lvgl")
        set(LVGL_GIT_REPO "C:/msys64/opt/lvgl")
    else()
        set(LVGL_GIT_REPO https://github.com/lvgl/lvgl.git)
    endif()
    FetchContent_Declare(lvgl
        GIT_REPOSITORY ${LVGL_GIT_REPO}
        GIT_TAG        v9.2.2
        GIT_SHALLOW    TRUE
    )
    set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
    set(LV_CONF_BUILD_DISABLE_DEMOS    ON CACHE BOOL "" FORCE)
    set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(lvgl)

    # Strip ARM-only assembly from the lvgl target's source list on x86_64/amd64
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        get_target_property(_lvgl_srcs lvgl SOURCES)
        list(FILTER _lvgl_srcs EXCLUDE REGEX ".*\\.S$")
        set_property(TARGET lvgl PROPERTY SOURCES ${_lvgl_srcs})
    endif()

    add_executable(ipcall_ui
        src/main_ui.cpp
        src/phone.cpp
        src/call_history.cpp
        src/ui/app.cpp
        src/ui/screens/screen_idle.cpp
        src/ui/screens/screen_incall.cpp
        src/ui/screens/screen_settings.cpp
        src/ui/video/lvgl_vid_dev.c
        src/ui/video/video_canvas.cpp
    )

    target_include_directories(ipcall_ui PRIVATE
        ${PJPROJECT_INCLUDE_DIRS}
        ${SDL2_INCLUDE_DIRS}
        ${CMAKE_CURRENT_SOURCE_DIR}   # for lv_conf.h
        src
    )

    target_compile_options(ipcall_ui PRIVATE
        ${PJPROJECT_CFLAGS_OTHER}
        ${SDL2_CFLAGS_OTHER}
        -Wall -Wextra -Wno-unused-parameter
    )

    target_compile_definitions(ipcall_ui PRIVATE
        IPCALL_WITH_LVGL_UI
        IPCALL_VERSION="${IPCALL_VERSION}"
    )

    target_link_directories(ipcall_ui PRIVATE ${PJPROJECT_LIBRARY_DIRS})
    target_link_libraries(ipcall_ui PRIVATE
        ${PJPROJECT_STATIC_LIBRARIES}
        ${SDL2_LIBRARIES}
        lvgl
    )

    if(READLINE_LIB AND READLINE_INC)
        target_include_directories(ipcall_ui PRIVATE ${READLINE_INC})
        target_link_libraries(ipcall_ui PRIVATE ${READLINE_LIB})
    endif()

    add_custom_command(TARGET ipcall_ui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ipcall_ui>
                $<TARGET_FILE_DIR:ipcall_ui>/ipcall_ui.${CMAKE_SYSTEM_PROCESSOR}
    )

    message(STATUS "LVGL UI target enabled (SDL2 found)")
else()
    message(WARNING "SDL2 not found — ipcall_ui target skipped. Install: apt install libsdl2-dev")
endif()

# ── Windows: copy runtime DLLs next to the executables ───────────────────────
# On MSYS2/UCRT64 the runtime DLLs live in C:/msys64/ucrt64/bin.  Without them
# the exe only works inside an MSYS2 shell where that directory is on PATH.
if(WIN32)
    set(_UCRT64 "C:/msys64/ucrt64/bin")
    set(_RUNTIME_DLLS
        "${_UCRT64}/SDL2.dll"
        "${_UCRT64}/libvpx-1.dll"
        "${_UCRT64}/libssl-3-x64.dll"
        "${_UCRT64}/libcrypto-3-x64.dll"
        "${_UCRT64}/libstdc++-6.dll"
        "${_UCRT64}/libgcc_s_seh-1.dll"
        "${_UCRT64}/libwinpthread-1.dll"
        "${_UCRT64}/libpng16-16.dll"
        "${_UCRT64}/libreadline8.dll"
        "${_UCRT64}/libtermcap-0.dll"
        "${_UCRT64}/zlib1.dll"
    )
    foreach(_tgt ipcall ipcall_ui)
        if(TARGET ${_tgt})
            add_custom_command(TARGET ${_tgt} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${_RUNTIME_DLLS}
                    $<TARGET_FILE_DIR:${_tgt}>
                COMMENT "Copying runtime DLLs for ${_tgt}"
            )
        endif()
    endforeach()
endif()
