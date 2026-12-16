cmake_minimum_required(VERSION 3.25)
# PDB embebido (/Z7): evita problemas de mspdbsrv con compilacion paralela
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>" CACHE STRING "")
project(AngelicalEngine VERSION 0.1.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
#  Angelical Engine - motor de mundo abierto en C++20 + Vulkan
#  Se usa como subdirectorio del juego (add_subdirectory(angelical)) o solo, para compilar la
#  biblioteca hz_engine y los shaders.
# ---------------------------------------------------------------------------
if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_C_STANDARD 17)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
    endif()
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/bin)
endif()

option(HZ_NATIVE_ARCH "Optimizar para la CPU de esta maquina (no portable)" OFF)
option(HZ_ENABLE_VALIDATION "Activar capas de validacion de Vulkan por defecto" OFF)

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# --- Vulkan headers (no hace falta el SDK: el loader se carga en runtime con volk)
FetchContent_Declare(vulkan_headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG        vulkan-sdk-1.3.296.0
    GIT_SHALLOW    TRUE)

# --- volk: carga dinamica de punteros de Vulkan (menos overhead de dispatch)
FetchContent_Declare(volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG        vulkan-sdk-1.3.296.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  _no_cmake_)

# --- Vulkan Memory Allocator
FetchContent_Declare(vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG        v3.1.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  _no_cmake_)

# --- SDL3 (ventana + input), enlazado estatico: no hace falta copiar SDL3.dll junto al ejecutable
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(sdl3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.22
    GIT_SHALLOW    TRUE)

# --- GLM (matematicas)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  _no_cmake_)

# --- Box3D (fisica 3D de Erin Catto)
set(BOX3D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX3D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BOX3D_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BOX3D_VALIDATE OFF CACHE BOOL "" FORCE)
# Doble precision: posiciones en double para mundos abiertos enormes (sin jitter lejos del origen)
set(BOX3D_DOUBLE_PRECISION ON CACHE BOOL "" FORCE)
FetchContent_Declare(box3d
    GIT_REPOSITORY https://github.com/erincatto/box3d.git
    GIT_TAG        v0.1.0
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(vulkan_headers volk vma sdl3 glm box3d)

# --- Compilador de shaders: usa glslc/glslangValidator del Vulkan SDK si existe,
#     si no, compila glslang desde codigo fuente.
find_program(HZ_GLSLANG glslangValidator HINTS $ENV{VULKAN_SDK}/Bin $ENV{VULKAN_SDK}/bin)
if(HZ_GLSLANG)
    message(STATUS "Usando glslangValidator del sistema: ${HZ_GLSLANG}")
    set(HZ_GLSLANG_CMD ${HZ_GLSLANG})
    set(HZ_GLSLANG_DEP "")
else()
    message(STATUS "glslangValidator no encontrado: se compilara glslang desde codigo fuente")
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glslang
        GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
        GIT_TAG        vulkan-sdk-1.3.296.0
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(glslang)
    set(HZ_GLSLANG_CMD $<TARGET_FILE:glslang-standalone>)
    set(HZ_GLSLANG_DEP glslang-standalone)
endif()

add_subdirectory(engine)
add_subdirectory(shaders)
