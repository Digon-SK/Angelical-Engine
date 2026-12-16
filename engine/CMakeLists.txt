file(GLOB_RECURSE HZ_ENGINE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h)

add_library(hz_engine STATIC ${HZ_ENGINE_SOURCES} ${volk_SOURCE_DIR}/volk.c)

target_include_directories(hz_engine PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${volk_SOURCE_DIR}
    ${vma_SOURCE_DIR}/include
    ${glm_SOURCE_DIR})

target_compile_definitions(hz_engine PUBLIC
    VK_NO_PROTOTYPES
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    GLM_FORCE_RADIANS
    GLM_ENABLE_EXPERIMENTAL
    HZ_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    $<$<BOOL:${HZ_ENABLE_VALIDATION}>:HZ_VALIDATION_DEFAULT=1>
    $<$<PLATFORM_ID:Windows>:VK_USE_PLATFORM_WIN32_KHR NOMINMAX WIN32_LEAN_AND_MEAN>)

target_link_libraries(hz_engine PUBLIC Vulkan::Headers SDL3::SDL3-static box3d::box3d)
target_link_libraries(hz_engine PRIVATE meshoptimizer ktx_read enkiTS glaze::glaze)
# glaze pide C++23; el juego que enlaza el motor compila con el mismo estandar
target_compile_features(hz_engine PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(hz_engine PRIVATE /W4 /wd4100 /wd4201 /wd4324 /wd4505 /MP /permissive- /Zc:__cplusplus /utf-8
        $<$<CONFIG:Release>:/O2 /Oi /GS- /fp:fast>)
    if(HZ_NATIVE_ARCH)
        target_compile_options(hz_engine PRIVATE /arch:AVX2)
    endif()
    # C4702 (codigo inalcanzable) sale del optimizador dentro de las plantillas de glaze: no respeta
    # /external:W0 de las cabeceras SYSTEM
    set_source_files_properties(world/TimeCycle.cpp PROPERTIES COMPILE_OPTIONS /wd4702)
else()
    target_compile_options(hz_engine PRIVATE -Wall -Wextra -Wno-unused-parameter
        $<$<CONFIG:Release>:-O3 -ffast-math>)
    if(HZ_NATIVE_ARCH)
        target_compile_options(hz_engine PRIVATE -march=native)
    endif()
    find_package(Threads REQUIRED)
    target_link_libraries(hz_engine PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()
