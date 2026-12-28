cmake_minimum_required(VERSION 3.21)
project(StereoForge LANGUAGES CXX)

# StereoForge: real-time 2D-to-3D for glasses-free 3D displays.
# Build with build.bat (it downloads the dependencies with setup.ps1 first).

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "StereoForge must be built as 64-bit (run build.bat)")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(ORT_DIR "${CMAKE_SOURCE_DIR}/third_party/onnxruntime")
set(DML_DIR "${CMAKE_SOURCE_DIR}/third_party/directml")
set(ORT_BIN "${ORT_DIR}/runtimes/win-x64/native")

foreach(REQ "${ORT_DIR}/build/native/include/onnxruntime_cxx_api.h"
            "${ORT_BIN}/onnxruntime.dll"
            "${DML_DIR}/bin/x64-win/DirectML.dll")
    if(NOT EXISTS "${REQ}")
        message(FATAL_ERROR "Missing ${REQ}\nRun setup.ps1 (build.bat does this for you).")
    endif()
endforeach()

add_executable(StereoForge WIN32
    src/main.cpp
    src/capture.cpp
    src/config.cpp
    src/depth.cpp
    src/renderer.cpp
    src/sr_direct.cpp
    src/gamedepth.cpp
    src/sliders.cpp
    src/tvmenu.cpp
    src/tvlang.cpp
    src/audio.cpp
    src/mic.cpp
    src/lyrics.cpp
    src/mt.cpp
    src/translate.cpp
    src/ocr.cpp
    src/study.cpp
    src/stats.cpp
    src/download.cpp
    src/metric.cpp
    src/crop.cpp
    src/gputimer.cpp
    src/train.cpp
    src/app.rc       # the icon
)

target_include_directories(StereoForge PRIVATE src "${ORT_DIR}/build/native/include")
target_compile_definitions(StereoForge PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_compile_options(StereoForge PRIVATE /W3 /EHsc /permissive- /utf-8 /MP)

# ONNX Runtime is loaded at run time from the exe's folder, so it is not linked.
target_link_libraries(StereoForge PRIVATE d3d11 dxgi d3dcompiler dcomp runtimeobject ole32 user32 shell32 dwmapi comctl32 version windowscodecs comdlg32 winhttp bcrypt oleaut32 winmm crypt32 normaliz)

set_target_properties(StereoForge PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin")

# Put everything the program needs beside it in bin\.
file(GLOB ORT_DLLS "${ORT_BIN}/*.dll")
add_custom_command(TARGET StereoForge POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_DLLS} "$<TARGET_FILE_DIR:StereoForge>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DML_DIR}/bin/x64-win/DirectML.dll" "$<TARGET_FILE_DIR:StereoForge>"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:StereoForge>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/shaders/stereo.hlsl" "$<TARGET_FILE_DIR:StereoForge>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/models" "$<TARGET_FILE_DIR:StereoForge>/models"
    VERBATIM)
