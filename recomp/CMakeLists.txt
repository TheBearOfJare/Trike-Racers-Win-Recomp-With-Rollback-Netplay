cmake_minimum_required(VERSION 3.20)
project(TrikeRacersRecomp LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static VC++ CRT (/MT) so testers on fresh Windows 10/11 PCs never need VCRUNTIME140.dll
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(BB_BUILD_TESTS "Build standalone subsystem unit tests" OFF)
option(BB_ENABLE_EOS "Enable Epic Online Services Lobbies + P2P Relay" OFF)

set(TR_COMMON_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime
    ${CMAKE_CURRENT_SOURCE_DIR}/src/assets
    ${CMAKE_CURRENT_SOURCE_DIR}/src/world
    ${CMAKE_CURRENT_SOURCE_DIR}/src/gfx
    ${CMAKE_CURRENT_SOURCE_DIR}/src/platform
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rollback
    ${CMAKE_CURRENT_SOURCE_DIR}/src/generated
)

set(TR_ASSET_SOURCES
    src/assets/vfs.c
    src/assets/tex_loader.c
    src/assets/b3d_loader.c
    src/assets/mesh3ds_loader.c
    src/assets/wav_loader.c
)

set(TR_RUNTIME_SOURCES
    src/runtime/bb_arenas.c
    src/runtime/bb_math.c
    src/runtime/bb_string.c
    src/runtime/bb_obj.c
    src/runtime/bb_file.c
    src/runtime/bb_runtime.c
    src/runtime/bb_dispatch.c
)

set(TR_WORLD_SOURCES
    src/world/bb_world.c
    src/world/bb_mesh.c
    src/world/bb_collision.c
    src/world/bb_world_api.c
)

set(TR_GFX_SOURCES
    src/gfx/gfx_d3d11.cpp
)

set(TR_PLATFORM_SOURCES
    src/platform/platform_win32.c
    src/platform/audio_winmm.c
)

set(TR_ROLLBACK_SOURCES
    src/rollback/bb_rng.c
    src/rollback/rollback.c
    src/rollback/net_udp.c
)

set(TR_GENERATED_SOURCES
    src/generated/game_data.c
    src/generated/game_recomp_0.c
    src/generated/game_recomp_1.c
    src/generated/game_recomp_2.c
    src/generated/game_recomp_3.c
    src/generated/game_recomp_4.c
    src/generated/game_recomp_5.c
    src/generated/game_recomp_6.c
    src/generated/game_recomp_7.c
)

add_executable(TrikeRacersRecomp
    src/main.c
    src/rollback_bridge.c
    src/lobby_menu.c
    src/net_eos/eos_backend.c
    ${TR_ASSET_SOURCES}
    ${TR_RUNTIME_SOURCES}
    ${TR_WORLD_SOURCES}
    ${TR_GFX_SOURCES}
    ${TR_PLATFORM_SOURCES}
    ${TR_ROLLBACK_SOURCES}
    ${TR_GENERATED_SOURCES}
)

target_include_directories(TrikeRacersRecomp PRIVATE ${TR_COMMON_INCLUDES})

if(MSVC)
    target_compile_options(TrikeRacersRecomp PRIVATE /W4 /O2 /MP /utf-8)
    # Optimize generated shards with /O2 so rollback replay frames stay well under 20 ms.
    set_source_files_properties(${TR_GENERATED_SOURCES} PROPERTIES
        COMPILE_OPTIONS "/W3;/O2;/wd4101;/wd4102;/wd4146;/wd4244;/wd4702"
    )
endif()

target_link_libraries(TrikeRacersRecomp PRIVATE
    d3d11
    dxgi
    d3dcompiler
    gdi32
    user32
    winmm
    ws2_32
    winhttp
    windowscodecs
    ole32
    uuid
    kernel32
)

if(BB_ENABLE_EOS)
    set(EOS_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/eos/SDK")
    if(NOT EXISTS "${EOS_SDK_ROOT}/Include/eos_sdk.h")
        message(FATAL_ERROR "BB_ENABLE_EOS=ON requires EOS C SDK at ${EOS_SDK_ROOT} (see recomp/server/eos/README.md)")
    endif()
    target_compile_definitions(TrikeRacersRecomp PRIVATE BB_ENABLE_EOS=1)
    target_include_directories(TrikeRacersRecomp PRIVATE "${EOS_SDK_ROOT}/Include")
    target_link_libraries(TrikeRacersRecomp PRIVATE "${EOS_SDK_ROOT}/Lib/EOSSDK-Win64-Shipping.lib")
    add_custom_command(TARGET TrikeRacersRecomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${EOS_SDK_ROOT}/Bin/EOSSDK-Win64-Shipping.dll"
            "$<TARGET_FILE_DIR:TrikeRacersRecomp>/EOSSDK-Win64-Shipping.dll"
    )
endif()

if(BB_BUILD_TESTS)
    add_executable(asset_test src/assets/asset_test.c ${TR_ASSET_SOURCES})
    target_include_directories(asset_test PRIVATE ${TR_COMMON_INCLUDES})
    target_link_libraries(asset_test PRIVATE windowscodecs ole32 uuid kernel32)

    add_executable(world_test src/world/world_test.c ${TR_WORLD_SOURCES} ${TR_ASSET_SOURCES})
    target_include_directories(world_test PRIVATE ${TR_COMMON_INCLUDES})
    target_link_libraries(world_test PRIVATE windowscodecs ole32 uuid kernel32)

    add_executable(platform_test src/platform/platform_test.c ${TR_PLATFORM_SOURCES} src/assets/vfs.c src/assets/wav_loader.c)
    target_include_directories(platform_test PRIVATE ${TR_COMMON_INCLUDES})
    target_link_libraries(platform_test PRIVATE user32 gdi32 winmm kernel32)

    add_executable(rollback_test src/rollback/rollback_test.c ${TR_ROLLBACK_SOURCES})
    target_include_directories(rollback_test PRIVATE ${TR_COMMON_INCLUDES})
    target_link_libraries(rollback_test PRIVATE ws2_32)

    add_executable(gfx_test src/gfx/gfx_test.cpp ${TR_GFX_SOURCES} src/assets/vfs.c src/assets/tex_loader.c)
    target_include_directories(gfx_test PRIVATE ${TR_COMMON_INCLUDES})
    target_link_libraries(gfx_test PRIVATE d3d11 dxgi d3dcompiler gdi32 user32 windowscodecs ole32 uuid kernel32)

    add_executable(file_test src/runtime/file_test.c src/runtime/bb_file.c src/runtime/bb_string.c src/runtime/bb_arenas.c src/assets/vfs.c)
    target_include_directories(file_test PRIVATE ${TR_COMMON_INCLUDES})
    if(MSVC)
        target_compile_options(file_test PRIVATE /W4 /WX /utf-8)
    endif()
    target_link_libraries(file_test PRIVATE kernel32)
endif()
