cmake_minimum_required(VERSION 3.18)
project(ComfyAndroidDsc LANGUAGES C CXX)
add_subdirectory(../../../../../PortableDsc "${CMAKE_CURRENT_BINARY_DIR}/portable_dsc")
add_library(unrar_lib STATIC
    unrar/rar.cpp unrar/strlist.cpp unrar/strfn.cpp unrar/pathfn.cpp unrar/smallfn.cpp
    unrar/global.cpp unrar/file.cpp unrar/filefn.cpp unrar/filcreat.cpp unrar/archive.cpp
    unrar/arcread.cpp unrar/unicode.cpp unrar/system.cpp unrar/crypt.cpp unrar/crc.cpp
    unrar/rawread.cpp unrar/encname.cpp unrar/resource.cpp unrar/match.cpp unrar/timefn.cpp
    unrar/rdwrfn.cpp unrar/consio.cpp unrar/options.cpp unrar/errhnd.cpp unrar/rarvm.cpp
    unrar/secpassword.cpp unrar/rijndael.cpp unrar/getbits.cpp unrar/sha1.cpp unrar/sha256.cpp
    unrar/blake2s.cpp unrar/hash.cpp unrar/extinfo.cpp unrar/extract.cpp unrar/volume.cpp
    unrar/list.cpp unrar/find.cpp unrar/unpack.cpp unrar/headers.cpp unrar/threadpool.cpp
    unrar/rs16.cpp unrar/cmddata.cpp unrar/ui.cpp unrar/largepage.cpp
    unrar/filestr.cpp unrar/scantree.cpp unrar/dll.cpp unrar/qopen.cpp
)
target_compile_definitions(unrar_lib PRIVATE
    RARDLL _FILE_OFFSET_BITS=64 _LARGEFILE_SOURCE RAR_SMP SILENT
)
target_compile_options(unrar_lib PRIVATE
    -O2 -Wno-logical-op-parentheses -Wno-switch -Wno-dangling-else -Wno-unused-value -Wno-deprecated-declarations
)
target_include_directories(unrar_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/unrar")

add_library(comfy_android SHARED DscJni.cpp GameJni.cpp MobileStageVideo.cpp AssetStore.cpp AudioJni.cpp NativeAudio.cpp Gles3Render2DBackend.cpp AngleEgl.cpp RarJni.cpp)
target_link_libraries(comfy_android PRIVATE comfy_dsc unrar_lib android log GLESv3 EGL aaudio)

# Generate typed dispatch for the NDK GLES 3 core calls. Android's GLES stubs
# only see system contexts, so bundled ANGLE must handle every draw call.
file(STRINGS "${CMAKE_SYSROOT}/usr/include/GLES3/gl3.h" declarations REGEX "GL_APIENTRY gl[A-Z]")
set(dispatch "")
foreach(decl IN LISTS declarations)
    string(REGEX MATCH "gl[A-Z][a-zA-Z0-9_]+" func "${decl}")
    string(APPEND dispatch "#define ${func} ::Comfy::Android::SelectGL<&::${func}>(\"${func}\")\n")
endforeach()
if(NOT dispatch MATCHES "glDrawArrays")
    message(FATAL_ERROR "Cannot generate GLES dispatch from NDK headers")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/GlesCalls.inc" CONTENT "${dispatch}")
foreach(target comfy_dsc comfy_android)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
target_link_libraries(comfy_android PRIVATE dl m)

set(FFMPEG_ABI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../prebuilt/ffmpeg/${ANDROID_ABI}")
if(NOT EXISTS "${FFMPEG_ABI_DIR}/lib/libavformat.a")
    set(FFMPEG_FALLBACK_DIR "C:/Users/Public/ffmpeg_wmv_build/install_${ANDROID_ABI}")
    if(EXISTS "${FFMPEG_FALLBACK_DIR}/lib/libavformat.a" AND EXISTS "${FFMPEG_FALLBACK_DIR}/lib/libavcodec.a" AND EXISTS "${FFMPEG_FALLBACK_DIR}/lib/libavutil.a")
        set(FFMPEG_ABI_DIR "${FFMPEG_FALLBACK_DIR}")
    endif()
endif()
if(EXISTS "${FFMPEG_ABI_DIR}/lib/libavformat.a" AND EXISTS "${FFMPEG_ABI_DIR}/lib/libavcodec.a" AND EXISTS "${FFMPEG_ABI_DIR}/lib/libavutil.a")
    message(STATUS "ComfyAndroid: Enabling built-in FFmpeg WMV decoder for ${ANDROID_ABI} (${FFMPEG_ABI_DIR})")
    target_compile_definitions(comfy_android PRIVATE COMFY_ANDROID_HAS_FFMPEG=1)
    target_include_directories(comfy_android PRIVATE "${FFMPEG_ABI_DIR}/include")
    target_link_libraries(comfy_android PRIVATE
        "${FFMPEG_ABI_DIR}/lib/libavformat.a"
        "${FFMPEG_ABI_DIR}/lib/libavcodec.a"
        "${FFMPEG_ABI_DIR}/lib/libavutil.a"
    )
endif()
