cmake_minimum_required(VERSION 3.18)
project(ProjectDivaLinux LANGUAGES C CXX)
find_package(SDL2 REQUIRED)
find_library(VPX_LIBRARY NAMES libvpx.a vpx REQUIRED)
add_subdirectory(../PortableDsc portable)
add_library(linux-media STATIC Audio.cpp Video.cpp ../iOS/VorbisDecode.cpp
    ../iOS/UsmPlayer.cpp ../iOS/UsmVideo.cpp)
target_include_directories(linux-media PUBLIC ../iOS)
target_link_libraries(linux-media PUBLIC comfy_dsc SDL2::SDL2 GLESv2 EGL ${VPX_LIBRARY} dl pthread)
add_executable(project-diva main.cpp ../iOS/GameRuntime.cpp ../iOS/Layout.cpp
    ../AndroidPort/app/src/main/cpp/Gles3Render2DBackend.cpp)
target_include_directories(project-diva PRIVATE ../iOS ../AndroidPort/app/src/main/cpp)
target_link_libraries(project-diva PRIVATE linux-media)

option(LINUX_SMOKE_TEST "Build Linux audio, input and USM tests" OFF)
if(LINUX_SMOKE_TEST)
    add_executable(linux-smoke smoke.cpp)
    target_link_libraries(linux-smoke PRIVATE linux-media)
endif()
