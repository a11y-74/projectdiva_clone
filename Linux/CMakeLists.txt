cmake_minimum_required(VERSION 3.18)
project(ProjectDivaLinux LANGUAGES C CXX)
find_package(SDL2 REQUIRED)
add_subdirectory(../PortableDsc portable)
add_executable(project-diva main.cpp ../iOS/GameRuntime.cpp ../iOS/Layout.cpp
    ../iOS/VorbisDecode.cpp ../AndroidPort/app/src/main/cpp/Gles3Render2DBackend.cpp)
target_include_directories(project-diva PRIVATE ../iOS ../AndroidPort/app/src/main/cpp)
target_link_libraries(project-diva PRIVATE comfy_dsc SDL2::SDL2 GLESv2 EGL dl pthread)
