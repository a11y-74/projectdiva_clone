cmake_minimum_required(VERSION 3.21)
project(ProjectDiva LANGUAGES C CXX OBJCXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=iOS -G Xcode on macOS")
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET 15.0 CACHE STRING "" FORCE)
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
add_subdirectory(PortableDsc)

set(IOS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/iOS")
set(VPX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvpx/install")
if(NOT EXISTS "${VPX_ROOT}/lib/libvpx.a")
    message(FATAL_ERROR "Run 'bash iOS/build-libvpx.sh' on macOS before CMake")
endif()
add_library(ios_vpx STATIC IMPORTED GLOBAL)
set_target_properties(ios_vpx PROPERTIES
    IMPORTED_LOCATION "${VPX_ROOT}/lib/libvpx.a"
    INTERFACE_INCLUDE_DIRECTORIES "${VPX_ROOT}/include")
set(ANDROID_CPP "${CMAKE_CURRENT_SOURCE_DIR}/AndroidPort/app/src/main/cpp")
set(APK_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/AndroidPort/app/src/main/apk_assets")
# Bundle ONLY DMCA-free custom UI assets, license, and app icon catalog.
# SEGA / copyrighted assets are placed by the user into Files -> Project Diva FT -> Assets.
set(BUNDLE_ASSETS
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvpx/src/LICENSE"
    "${APK_ASSETS}/dev_rom")
set_source_files_properties(${BUNDLE_ASSETS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(ProjectDiva MACOSX_BUNDLE
    "${IOS_DIR}/main.mm"
    "${IOS_DIR}/AppDelegate.mm"
    "${IOS_DIR}/GameViewController.mm"
    "${IOS_DIR}/EAGLView.mm"
    "${IOS_DIR}/FileSystem_iOS.mm"
    "${IOS_DIR}/AudioUnitPlayer.mm"
    "${IOS_DIR}/VideoPlayer.mm"
    "${IOS_DIR}/MobileStageVideo.mm"
    "${IOS_DIR}/Layout.cpp"
    "${IOS_DIR}/VorbisDecode.cpp"
    "${IOS_DIR}/VideoQuad.cpp"
    "${IOS_DIR}/UsmVideo.cpp"
    "${IOS_DIR}/UsmPlayer.cpp"
    "${IOS_DIR}/GameRuntime.cpp"
    "${ANDROID_CPP}/Gles3Render2DBackend.cpp"
    "${IOS_DIR}/Assets.xcassets"
    ${BUNDLE_ASSETS})
target_include_directories(ProjectDiva PRIVATE "${IOS_DIR}" "${ANDROID_CPP}")
target_compile_features(ProjectDiva PRIVATE cxx_std_17)
target_link_libraries(ProjectDiva PRIVATE comfy_dsc ios_vpx
    "-framework UIKit" "-framework Foundation" "-framework CoreGraphics" "-framework OpenGLES"
    "-framework QuartzCore" "-framework AudioToolbox" "-framework AVFoundation"
    "-framework VideoToolbox" "-framework CoreMedia" "-framework CoreVideo"
    "-framework GameController")
set_target_properties(ProjectDiva PROPERTIES
    OBJCXX_STANDARD 17
    OBJCXX_STANDARD_REQUIRED YES
    MACOSX_BUNDLE_INFO_PLIST "${IOS_DIR}/Info.plist"
    RESOURCE "${IOS_DIR}/Assets.xcassets"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.comfy.projectdiva"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES"
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
    XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS "iphoneos"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
    XCODE_GENERATE_SCHEME YES)
