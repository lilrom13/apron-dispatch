cmake_minimum_required(VERSION 3.21)
project(ApronDispatchXPlanePlugin VERSION 0.6.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Strictly ZERO Qt: pure C++20 + Win32/Winsock2 + OpenGL + X-Plane XPLM400 SDK.
set(XPLANE_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/sdk" CACHE PATH "Path to X-Plane SDK (CHeaders & Libraries)")
# Dev build: compiles the developer-only tools (code under #ifdef APRON_PLUGIN_DEV, such as the failure
# scenario test panel) and stamps version.txt with a hash of the built .xpl, so each changed build shows as
# an update in File > Settings without a version bump. Never for releases: build.ps1 refuses to package it.
option(APRON_PLUGIN_DEV "Build the X-Plane plugin with its developer-only tools (never for releases)" OFF)
if(APRON_PLUGIN_DEV)
    set(APRON_PLUGIN_VERSION "${PROJECT_VERSION}-dev")
else()
    set(APRON_PLUGIN_VERSION "${PROJECT_VERSION}")
endif()

add_library(ApronDispatchPlugin MODULE
    src/Protocol.h
    src/Protocol.cpp
    src/TcpClient.h
    src/TcpClient.cpp
    src/Chime.h
    src/Chime.cpp
    src/Voice.h
    src/Voice.cpp
    src/PluginMain.cpp
)

target_include_directories(ApronDispatchPlugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${XPLANE_SDK_DIR}/CHeaders/XPLM"
)

target_compile_definitions(ApronDispatchPlugin PRIVATE
    XPLM200=1
    XPLM210=1
    XPLM300=1
    XPLM301=1
    XPLM303=1
    XPLM400=1
    APRON_PLUGIN_VERSION="${APRON_PLUGIN_VERSION}"
    $<$<BOOL:${APRON_PLUGIN_DEV}>:APRON_PLUGIN_DEV=1>
)

set_target_properties(ApronDispatchPlugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "ApronDispatch"
    SUFFIX ".xpl"
    AUTOMOC OFF
    AUTORCC OFF
    AUTOUIC OFF
)

if(WIN32)
    target_compile_definitions(ApronDispatchPlugin PRIVATE IBM=1 APL=0 LIN=0)
    set(APRON_PLUGIN_SUBDIR "win_x64")
    target_link_libraries(ApronDispatchPlugin PRIVATE
        "${XPLANE_SDK_DIR}/Libraries/Win/XPLM_64.lib"
        ws2_32
        opengl32
        ole32
    )
    if(MINGW)
        # Statically link MinGW/GCC/winpthread runtime so the .xpl has zero external DLL dependencies inside X-Plane.
        target_link_options(ApronDispatchPlugin PRIVATE
            -static-libgcc
            -static-libstdc++
            -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive,-Bdynamic
        )
    endif()
elseif(APPLE)
    target_compile_definitions(ApronDispatchPlugin PRIVATE IBM=0 APL=1 LIN=0)
    set(APRON_PLUGIN_SUBDIR "mac_x64")
    target_link_options(ApronDispatchPlugin PRIVATE -undefined dynamic_lookup)
else()
    target_compile_definitions(ApronDispatchPlugin PRIVATE IBM=0 APL=0 LIN=1)
    set(APRON_PLUGIN_SUBDIR "lin_x64")
    target_link_libraries(ApronDispatchPlugin PRIVATE GL)
    # The C++ runtime inside the .xpl, and nothing of it visible: X-Plane and other plugins may use another version.
    set_target_properties(ApronDispatchPlugin PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    target_link_options(ApronDispatchPlugin PRIVATE -static-libgcc -static-libstdc++ -Wl,--exclude-libs,ALL)
endif()

set(APRON_PLUGIN_OUT_ROOT "${CMAKE_BINARY_DIR}/Resources/plugins/ApronDispatch")
set_target_properties(ApronDispatchPlugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${APRON_PLUGIN_OUT_ROOT}/${APRON_PLUGIN_SUBDIR}"
    RUNTIME_OUTPUT_DIRECTORY "${APRON_PLUGIN_OUT_ROOT}/${APRON_PLUGIN_SUBDIR}"
)

add_custom_command(TARGET ApronDispatchPlugin POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        -DDEV=${APRON_PLUGIN_DEV}
        -DVER=${PROJECT_VERSION}
        "-DBIN=$<TARGET_FILE:ApronDispatchPlugin>"
        "-DOUT=${APRON_PLUGIN_OUT_ROOT}/version.txt"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/write_version.cmake"
    COMMENT "Updating plugin version.txt"
)

# Next to bin/, where the program looks for the plugin it installs into X-Plane.
install(TARGETS ApronDispatchPlugin LIBRARY DESTINATION "Resources/plugins/ApronDispatch/${APRON_PLUGIN_SUBDIR}")
install(FILES "${APRON_PLUGIN_OUT_ROOT}/version.txt" DESTINATION "Resources/plugins/ApronDispatch")
