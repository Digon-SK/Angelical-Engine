cmake_minimum_required(VERSION 3.25)
# PDB embebido (/Z7): evita problemas de mspdbsrv con compilacion paralela
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>" CACHE STRING "")
project(AngelicalEngine VERSION 0.1.0 LANGUAGES C CXX)

# ---------------------------------------------------------------------------
#  Angelical Engine - motor de mundo abierto en C++23 + Vulkan
#  Se usa como subdirectorio del juego (add_subdirectory(angelical)) o solo, para compilar la
#  biblioteca hz_engine y los shaders.
# ---------------------------------------------------------------------------
if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 23)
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

# --- Vulkan headers fijados (el loader se carga en runtime con volk; no hace falta vulkan-1.lib)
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

# --- meshoptimizer: orden de indices y vertices de las mallas (cache de vertices, overdraw, fetch)
FetchContent_Declare(meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG        v1.3
    GIT_SHALLOW    TRUE)

# --- libktx (KTX-Software): lectura de texturas KTX2 (solo la biblioteca de lectura, ktx_read).
# Se baja el tarball de la version: el repositorio trae imagenes de test pesadas (~210 MB, una vez
# por carpeta de build). Sin git no puede deducir su version: se le pasa.
set(KTX_GIT_VERSION_FULL v4.4.2 CACHE STRING "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
foreach(opt KTX_FEATURE_TESTS KTX_FEATURE_TOOLS KTX_FEATURE_DOC KTX_FEATURE_JNI KTX_FEATURE_PY
            KTX_FEATURE_VK_UPLOAD KTX_FEATURE_GL_UPLOAD KTX_FEATURE_ETC_UNPACK)
    set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
# ktx_read 4.4.2 enlaza ktxTexture1 aunque solo se lea KTX2: sin KTX1 falla el enlazado
set(KTX_FEATURE_KTX1 ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_LOADTEST_APPS "" CACHE STRING "" FORCE)
FetchContent_Declare(ktx
    URL      https://github.com/KhronosGroup/KTX-Software/archive/refs/tags/v4.4.2.tar.gz
    URL_HASH SHA256=9412cb45045a503005acd47d98f9e8b47154634a50b4df21e17a1dfa8971d323
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

# --- enkiTS: planificador de tareas (debajo de hz::JobSystem)
set(ENKITS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ENKITS_BUILD_C_INTERFACE OFF CACHE BOOL "" FORCE)
set(ENKITS_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ENKITS_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(enkits
    URL      https://github.com/dougbinks/enkiTS/archive/refs/tags/v1.12.tar.gz
    URL_HASH SHA256=8373b6199d56816bd3ba58432eae74e2ebd5afcfdffb723073cc34730b189fd5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

# --- glaze: serializacion JSON por reflexion (solo cabeceras; pide C++23)
set(glaze_DEVELOPER_MODE OFF CACHE BOOL "" FORCE)
set(glaze_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glaze
    URL      https://github.com/stephenberry/glaze/archive/refs/tags/v9.1.0.tar.gz
    URL_HASH SHA256=55f8a675397c505f9bee6c160e1c26b0085868f185d04d7a7727531fdbff4bd4
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)  # sus cabeceras no pasan por el /W4 del motor

FetchContent_MakeAvailable(vulkan_headers volk vma sdl3 glm box3d meshoptimizer ktx enkits glaze)
# de KTX-Software solo se compila lo que enlaza el motor (ktx_read), no la biblioteca completa
set_property(DIRECTORY ${ktx_SOURCE_DIR} PROPERTY EXCLUDE_FROM_ALL TRUE)

# --- Vulkan SDK obligatorio: el compilador de shaders sale del SDK (no hay alternativa)
if(NOT DEFINED ENV{VULKAN_SDK})
    message(FATAL_ERROR "Se requiere el Vulkan SDK (https://vulkan.lunarg.com/sdk/home) con la variable "
                        "de entorno VULKAN_SDK definida.")
endif()
find_program(HZ_SLANGC_CMD slangc
    HINTS $ENV{VULKAN_SDK}/Bin $ENV{VULKAN_SDK}/bin
    NO_DEFAULT_PATH
    REQUIRED)
message(STATUS "Vulkan SDK: $ENV{VULKAN_SDK} (slangc: ${HZ_SLANGC_CMD})")

add_subdirectory(engine)
add_subdirectory(shaders)
