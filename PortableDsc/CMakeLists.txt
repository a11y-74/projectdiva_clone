cmake_minimum_required(VERSION 3.18)
project(ComfyPortableDsc LANGUAGES C CXX)

add_library(comfy_zlib STATIC
    ../engine/Dependencies/zlib/src/adler32.c
    ../engine/Dependencies/zlib/src/crc32.c
    ../engine/Dependencies/zlib/src/inffast.c
    ../engine/Dependencies/zlib/src/inflate.c
    ../engine/Dependencies/zlib/src/inftrees.c
    ../engine/Dependencies/zlib/src/zutil.c)
set_target_properties(comfy_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(comfy_zlib PUBLIC ../engine/Dependencies/zlib/include)

add_library(comfy_dsc STATIC
    src/Diva3DPvPlayer.cpp
    src/Diva3DRenderer.cpp
    ../engine/ComfyLib/src/Graphics/Auth3D/ObjSet.cpp
    ../engine/ComfyLib/src/Graphics/Auth3D/ObjSetFile.cpp
    src/Dsc.cpp
    src/Gameplay.cpp
    src/ChartImport.cpp
    src/PlayPairs.cpp
    src/PlaySession.cpp
    src/ButtonAudio.cpp
    src/PortableComfyPlatform.cpp
    src/TextureDecode.cpp
    src/PortableRenderer2D.cpp
    src/SoftwareRender2DBackend.cpp
    src/PortableTargetRenderHelper.cpp
    src/PortableSfxEngine.cpp
    src/PortableRenderSession.cpp
    src/PortableCamera2D.cpp
    src/PortableChrome.cpp
    src/PortableFArc.cpp
    src/ModSongPack.cpp
    src/UsmDemux.cpp
    src/MenuMusic.cpp
    ../engine/ComfyLib/src/Graphics/Auth2D/Aet/AetSet.cpp
    ../engine/ComfyLib/src/Graphics/Auth2D/Aet/AetSetFile.cpp
    ../engine/ComfyLib/src/Graphics/Auth2D/Aet/AetUtil.cpp
    ../engine/ComfyLib/src/Graphics/Auth2D/SprSet.cpp
    ../engine/ComfyLib/src/Graphics/TexSet.cpp
    ../engine/ComfyLib/src/Graphics/Auth2D/Font/FontMap.cpp
    ../engine/ComfyLib/src/Database/Game/GmBtnSfxDB.cpp
    ../engine/ComfyLib/src/Database/Game/GmPvListDB.cpp
    ../engine/ComfyLib/src/Database/SprDB.cpp
    ../engine/ComfyLib/src/Database/SfxDB.cpp
    ../engine/ComfyLib/src/IO/Stream/FileSection.cpp
    ../engine/ComfyLib/src/IO/Stream/MemoryStream.cpp
    ../engine/ComfyLib/src/IO/Stream/MemoryWriteStream.cpp
    ../engine/ComfyLib/src/IO/Stream/Manipulator/StreamReader.cpp
    ../engine/ComfyLib/src/IO/Stream/Manipulator/StreamWriter.cpp
    ../engine/ComfyLib/src/Misc/StringParseHelper.cpp
    ../engine/ComfyEngine/src/Render/Core/Renderer2D/AetRenderer.cpp
    ../engine/ComfyEngine/src/Render/Core/Renderer2D/FontRenderer.cpp
    ../engine/ComfyEngine/src/Render/Core/Renderer2D/Detail/SpriteBatchData.cpp
    ../engine/ComfyEngine/src/Audio/Decoder/Detail/HevagDecoder.cpp
    ../engine/ComfyStudio/src/Editor/Chart/SortedTempoMap.cpp
    ../engine/ComfyStudio/src/Editor/Chart/SortedTargetList.cpp
    ../engine/ComfyStudio/src/Editor/Chart/RenderWindow/TargetRenderHelperEx.cpp)

set_target_properties(comfy_dsc PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(comfy_dsc PUBLIC
    include
    src
    ../engine/ComfyLib/src
    ../engine/ComfyEngine/src
    ../engine/ComfyStudio/src
    ../engine/Dependencies/glm/include
    ../engine/Dependencies/stb/include
    ../engine/Dependencies/dr_libs)
target_link_libraries(comfy_dsc PUBLIC comfy_zlib)
target_compile_features(comfy_dsc PUBLIC cxx_std_17)
if(NOT MSVC)
    target_compile_options(comfy_zlib PRIVATE $<$<CONFIG:Release>:-O3 -DNDEBUG -ffunction-sections -fdata-sections>)
    target_compile_options(comfy_dsc PRIVATE $<$<CONFIG:Release>:-O3 -DNDEBUG -ffunction-sections -fdata-sections>)
endif()

option(COMFY_DSC_BUILD_INSPECTOR "Build a native command-line chart importer" OFF)
if((NOT ANDROID AND NOT IOS) OR COMFY_DSC_BUILD_INSPECTOR)
    add_executable(dsc-inspect src/main.cpp)
    target_link_libraries(dsc-inspect PRIVATE comfy_dsc)
endif()

option(COMFY_DSC_BUILD_TESTS "Build native gameplay unit tests" OFF)
if((NOT ANDROID AND NOT IOS) OR COMFY_DSC_BUILD_TESTS)
    enable_testing()
    add_executable(dsc-test tests/test.cpp)
    target_link_libraries(dsc-test PRIVATE comfy_dsc)
    add_test(NAME dsc-test COMMAND dsc-test)
    add_executable(dsc-ui-test tests/ui_test.cpp)
    target_link_libraries(dsc-ui-test PRIVATE comfy_dsc)
endif()

if(NOT ANDROID AND NOT IOS)
    add_executable(dsc-play src/play_harness.cpp)
    target_link_libraries(dsc-play PRIVATE comfy_dsc)
    add_test(NAME user-chart COMMAND dsc-inspect
        "${CMAKE_CURRENT_SOURCE_DIR}/../AndroidPort/app/src/main/assets/pv_096_extreme.dsc")
    add_test(NAME user-chart-native COMMAND dsc-test
        "${CMAKE_CURRENT_SOURCE_DIR}/../AndroidPort/app/src/main/assets/pv_096_extreme.dsc"
        "${CMAKE_CURRENT_SOURCE_DIR}/../AndroidPort/app/src/main/assets/dev_rom")
    set_tests_properties(user-chart PROPERTIES PASS_REGULAR_EXPRESSION "commands=2218 targets=1099")
endif()
