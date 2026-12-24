# acfa - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(acfa LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.15.0 REQUIRED CONFIG)
endif ()
rexglue_project(acfa OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(ACFA_HOST_SOURCES src/acfa_hooks.cpp src/acfa_smd4_synth.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(acfa_common OBJECT ${ACFA_HOST_SOURCES})
rexglue_setup_host_library(acfa_common)

if (WIN32)
  add_executable(acfa WIN32 src/main.cpp src/acfa_debug_ui.cpp src/acfa_workbench_ipc.cpp src/acfa_save_paths.cpp)
else ()
  add_executable(acfa src/main.cpp src/acfa_debug_ui.cpp src/acfa_workbench_ipc.cpp src/acfa_save_paths.cpp)
endif ()

rexglue_setup_target(acfa)
target_link_libraries(acfa PRIVATE acfa_common)
if (WIN32)
  target_link_libraries(acfa PRIVATE shell32 ole32 advapi32 gdi32 windowscodecs)
endif ()

add_custom_command(TARGET acfa POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/config/gamecontrollerdb.txt"
    "$<TARGET_FILE_DIR:acfa>/gamecontrollerdb.txt"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/config/acfa.toml"
    "-DDST=$<TARGET_FILE_DIR:acfa>/acfa.toml"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_missing.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/onnxruntime-dml/bin/onnxruntime.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/onnxruntime.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_missing.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/onnxruntime-dml/bin/DirectML.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/DirectML.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_missing.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/config/models/deepbump256.onnx"
    "-DDST=$<TARGET_FILE_DIR:acfa>/models/deepbump256.onnx"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_missing.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/sl.interposer.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/sl.interposer.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/sl.common.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/sl.common.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/sl.dlss.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/sl.dlss.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/sl.reflex.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/sl.reflex.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/sl.pcl.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/sl.pcl.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline/bin/x64/nvngx_dlss.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/streamline/nvngx_dlss.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/fidelityfx/bin/x64/amd_fidelityfx_loader_dx12.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/fidelityfx/amd_fidelityfx_loader_dx12.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/fidelityfx/bin/x64/amd_fidelityfx_upscaler_dx12.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/fidelityfx/amd_fidelityfx_upscaler_dx12.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/xess/bin/x64/libxess.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/xess/libxess.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMAND ${CMAKE_COMMAND}
    "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/xess/bin/x64/libxell.dll"
    "-DDST=$<TARGET_FILE_DIR:acfa>/xess/libxell.dll"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_if_different_if_exists.cmake"
  COMMENT "Deploying runtime config files for acfa"
  VERBATIM
)
