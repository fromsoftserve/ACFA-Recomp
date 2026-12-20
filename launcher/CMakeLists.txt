cmake_minimum_required(VERSION 3.25)

project(acfa_launcher LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(acfa_launcher_core STATIC
    src/paths.cpp
    src/game_validator.cpp
    src/config_io.cpp
    src/extractor.cpp
    src/gpu_probe.cpp
)
target_include_directories(acfa_launcher_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(WIN32)
    target_link_libraries(acfa_launcher_core PUBLIC dxgi)
endif()
if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(acfa_launcher_core PRIVATE /W4 /EHsc)
else()
    target_compile_options(acfa_launcher_core PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    target_compile_definitions(acfa_launcher_core PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(acfa_launcher WIN32
    src/main.cpp
    src/launcher_window.cpp
)
target_link_libraries(acfa_launcher PRIVATE
    acfa_launcher_core
    user32
    gdi32
    gdiplus
    comctl32
    ole32
    shell32
    dwmapi
    uxtheme
)
if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(acfa_launcher PRIVATE /W4 /EHsc)
else()
    target_compile_options(acfa_launcher PRIVATE -Wall -Wextra)
endif()
if(WIN32)
    target_link_options(acfa_launcher PRIVATE
        "LINKER:/MANIFEST:EMBED"
        "LINKER:/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest"
    )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher_bg.jpg")
    add_custom_command(TARGET acfa_launcher POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/launcher_bg.jpg"
            "$<TARGET_FILE_DIR:acfa_launcher>/launcher_bg.jpg"
        COMMENT "Copying launcher_bg.jpg to output directory"
    )
endif()

enable_testing()
add_executable(acfa_launcher_tests
    tests/launcher_tests.cpp
)
target_link_libraries(acfa_launcher_tests PRIVATE acfa_launcher_core)
add_test(NAME acfa_launcher_tests COMMAND acfa_launcher_tests)
