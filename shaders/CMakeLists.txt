# Compila GLSL -> SPIR-V en tiempo de build (target Vulkan 1.1 para soportar GPUs antiguas)
set(HZ_SHADER_OUT ${CMAKE_BINARY_DIR}/bin/shaders)
file(MAKE_DIRECTORY ${HZ_SHADER_OUT})
file(GLOB HZ_SHADER_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/*.glsl)
set(HZ_SPIRV_OUTPUTS "")

# hz_shader(<fuente> <salida.spv> [DEFINES ...])
function(hz_shader SRC OUT)
    cmake_parse_arguments(ARG "" "" "DEFINES" ${ARGN})
    set(DEFS "")
    if(SRC MATCHES "\\.frag$")
        list(APPEND DEFS "-DHZ_FRAGMENT=1")  # derivadas (dFdx) solo en fragment shaders
    endif()
    foreach(D ${ARG_DEFINES})
        list(APPEND DEFS "-D${D}")
    endforeach()
    set(OUTPUT_FILE ${HZ_SHADER_OUT}/${OUT})
    add_custom_command(
        OUTPUT ${OUTPUT_FILE}
        COMMAND ${HZ_GLSLANG_CMD} -V --target-env vulkan1.1 -I${CMAKE_CURRENT_SOURCE_DIR} ${DEFS}
                -o ${OUTPUT_FILE} ${CMAKE_CURRENT_SOURCE_DIR}/${SRC}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${SRC} ${HZ_SHADER_INCLUDES} ${HZ_GLSLANG_DEP}
        COMMENT "GLSL -> SPIR-V: ${OUT}"
        VERBATIM)
    set(HZ_SPIRV_OUTPUTS ${HZ_SPIRV_OUTPUTS} ${OUTPUT_FILE} PARENT_SCOPE)
endfunction()

# Escena
hz_shader(fullscreen.vert      fullscreen.vert.spv)
hz_shader(sky.frag             sky.frag.spv)
hz_shader(terrain.vert         terrain.vert.spv)
hz_shader(terrain.frag         terrain.frag.spv)
hz_shader(terrain.frag         terrain_emul.frag.spv DEFINES VERTEX_EMULATION=1)
hz_shader(terrain.vert         terrain_shadow.vert.spv DEFINES SHADOW_PASS=1)
hz_shader(mesh.vert            mesh.vert.spv)
hz_shader(mesh.frag            mesh.frag.spv)
hz_shader(mesh.frag            mesh_emul.frag.spv DEFINES VERTEX_EMULATION=1)
hz_shader(terrain.frag         terrain_bary.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1)
hz_shader(mesh.frag            mesh_bary.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1)
hz_shader(mesh.frag            mesh_edge.frag.spv DEFINES FOLIAGE_EDGE=1)
# Variantes sin 'discard' (early-Z): terreno que no esta en fundido de LOD y mallas sin tarjetas
hz_shader(terrain.frag         terrain_solid.frag.spv DEFINES TERRAIN_SOLID=1)
hz_shader(terrain.frag         terrain_emul_solid.frag.spv DEFINES VERTEX_EMULATION=1 TERRAIN_SOLID=1)
hz_shader(terrain.frag         terrain_bary_solid.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1 TERRAIN_SOLID=1)
# Terreno lejano (nodos enteros donde las texturas ya valen su media): sin muestreo, menos registros
hz_shader(terrain.frag         terrain_far.frag.spv DEFINES TERRAIN_SOLID=1 TERRAIN_FAR=1)
hz_shader(terrain.frag         terrain_emul_far.frag.spv DEFINES VERTEX_EMULATION=1 TERRAIN_SOLID=1 TERRAIN_FAR=1)
hz_shader(terrain.frag         terrain_bary_far.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1 TERRAIN_SOLID=1 TERRAIN_FAR=1)
hz_shader(mesh.frag            mesh_solid.frag.spv DEFINES MESH_SOLID=1)
hz_shader(mesh.frag            mesh_emul_solid.frag.spv DEFINES VERTEX_EMULATION=1 MESH_SOLID=1)
hz_shader(mesh.frag            mesh_bary_solid.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1 MESH_SOLID=1)
hz_shader(mesh.frag            mesh_emul_edge.frag.spv DEFINES VERTEX_EMULATION=1 FOLIAGE_EDGE=1)
hz_shader(mesh.frag            mesh_bary_edge.frag.spv DEFINES VERTEX_EMULATION=1 BARY_EMULATION=1 FOLIAGE_EDGE=1)
hz_shader(mesh.vert            mesh_shadow.vert.spv DEFINES SHADOW_PASS=1)
hz_shader(mesh_shadow.frag     mesh_shadow.frag.spv)
hz_shader(vertex_emul.geom     vertex_emul.geom.spv)
hz_shader(water.vert           water.vert.spv)
hz_shader(water.frag           water.frag.spv)
hz_shader(clouds.vert          clouds.vert.spv)
hz_shader(clouds.frag          clouds.frag.spv)
hz_shader(vol_clouds.vert      vol_clouds.vert.spv)
hz_shader(vol_clouds.frag      vol_clouds.frag.spv)
# Post-procesado
hz_shader(bloom_down.frag      bloom_down.frag.spv)
hz_shader(bloom_down.frag      bloom_prefilter.frag.spv DEFINES PREFILTER=1)
hz_shader(bloom_up.frag        bloom_up.frag.spv)
hz_shader(bright.frag          bright.frag.spv)
hz_shader(blur.frag            blur.frag.spv)
hz_shader(kawase.frag          kawase.frag.spv)
hz_shader(trails_comp.frag       trails_comp.frag.spv)
hz_shader(trails.frag          trails.frag.spv)
hz_shader(composite.frag       composite.frag.spv)
hz_shader(fxaa.frag            fxaa.frag.spv)
# Interfaz
hz_shader(ui.vert              ui.vert.spv)
hz_shader(ui.frag              ui.frag.spv)

add_custom_target(hz_shaders ALL DEPENDS ${HZ_SPIRV_OUTPUTS})
