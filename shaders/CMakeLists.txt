# Compila los shaders Slang -> SPIR-V en tiempo de build con slangc del Vulkan SDK
# (SPIR-V 1.5 = Vulkan 1.2, el minimo del motor)
set(HZ_SHADER_OUT ${CMAKE_BINARY_DIR}/bin/shaders)
file(MAKE_DIRECTORY ${HZ_SHADER_OUT})
file(GLOB HZ_SHADER_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/*.slang)
set(HZ_SPIRV_OUTPUTS "")

# hz_shader(<fuente.slang> <entrada> <vertex|fragment> <salida.spv> [DEFINES ...])
# En el SPIR-V el punto de entrada se llama siempre "main" (lo que espera engine/rhi/Pipeline.cpp).
function(hz_shader SRC ENTRY STAGE OUT)
    cmake_parse_arguments(ARG "" "" "DEFINES" ${ARGN})
    set(DEFS "")
    if(STAGE STREQUAL "fragment")
        list(APPEND DEFS "-DHZ_FRAGMENT=1")  # derivadas (ddx) solo en fragment shaders
    endif()
    foreach(D ${ARG_DEFINES})
        list(APPEND DEFS "-D${D}")
    endforeach()
    set(OUTPUT_FILE ${HZ_SHADER_OUT}/${OUT})
    add_custom_command(
        OUTPUT ${OUTPUT_FILE}
        COMMAND ${HZ_SLANGC_CMD} ${CMAKE_CURRENT_SOURCE_DIR}/${SRC}
                -target spirv -profile spirv_1_5 -matrix-layout-row-major  # (ver common.slang)
                -warnings-disable 41012  # (aviso de capacidades implicitas: baricentricas)
                -entry ${ENTRY} -stage ${STAGE} -I${CMAKE_CURRENT_SOURCE_DIR} ${DEFS}
                -o ${OUTPUT_FILE}
        DEPENDS ${HZ_SHADER_SOURCES}
        COMMENT "Slang -> SPIR-V: ${OUT}"
        VERBATIM)
    set(HZ_SPIRV_OUTPUTS ${HZ_SPIRV_OUTPUTS} ${OUTPUT_FILE} PARENT_SCOPE)
endfunction()

# Escena
hz_shader(fullscreen.slang  vertexMain   vertex   fullscreen.vert.spv)
hz_shader(sky.slang         fragmentMain fragment sky.frag.spv)
hz_shader(terrain.slang     vertexMain   vertex   terrain.vert.spv)
hz_shader(terrain.slang     vertexMain   vertex   terrain_shadow.vert.spv DEFINES SHADOW_PASS=1)
hz_shader(terrain.slang     fragmentMain fragment terrain.frag.spv)
hz_shader(terrain.slang     fragmentMain fragment terrain_emul.frag.spv DEFINES VERTEX_EMULATION=1)
# Variantes sin 'discard' (early-Z): terreno que no esta en fundido de LOD y mallas sin tarjetas
hz_shader(terrain.slang     fragmentMain fragment terrain_solid.frag.spv DEFINES TERRAIN_SOLID=1)
hz_shader(terrain.slang     fragmentMain fragment terrain_emul_solid.frag.spv DEFINES VERTEX_EMULATION=1 TERRAIN_SOLID=1)
# Terreno lejano (nodos enteros donde las texturas ya valen su media): sin muestreo, menos registros
hz_shader(terrain.slang     fragmentMain fragment terrain_far.frag.spv DEFINES TERRAIN_SOLID=1 TERRAIN_FAR=1)
hz_shader(terrain.slang     fragmentMain fragment terrain_emul_far.frag.spv DEFINES VERTEX_EMULATION=1 TERRAIN_SOLID=1 TERRAIN_FAR=1)
# Horneado de la cache del suelo de biomas (engine/render/GroundCache.cpp)
hz_shader(terrain.slang     groundBakeMain fragment ground_bake.frag.spv DEFINES GROUND_BAKE=1)
hz_shader(mesh.slang        vertexMain   vertex   mesh.vert.spv)
hz_shader(mesh.slang        vertexMain   vertex   mesh_shadow.vert.spv DEFINES SHADOW_PASS=1)
hz_shader(mesh.slang        fragmentMain fragment mesh_shadow.frag.spv DEFINES SHADOW_PASS=1)
hz_shader(mesh.slang        fragmentMain fragment mesh.frag.spv)
hz_shader(mesh.slang        fragmentMain fragment mesh_emul.frag.spv DEFINES VERTEX_EMULATION=1)
hz_shader(mesh.slang        fragmentMain fragment mesh_edge.frag.spv DEFINES FOLIAGE_EDGE=1)
hz_shader(mesh.slang        fragmentMain fragment mesh_solid.frag.spv DEFINES MESH_SOLID=1)
hz_shader(mesh.slang        fragmentMain fragment mesh_emul_solid.frag.spv DEFINES VERTEX_EMULATION=1 MESH_SOLID=1)
hz_shader(mesh.slang        fragmentMain fragment mesh_emul_edge.frag.spv DEFINES VERTEX_EMULATION=1 FOLIAGE_EDGE=1)
hz_shader(water.slang       vertexMain   vertex   water.vert.spv)
hz_shader(water.slang       fragmentMain fragment water.frag.spv)
hz_shader(water_fx.slang    vertexMain   vertex   water_fx.vert.spv)
hz_shader(water_fx.slang    fragmentMain fragment water_fx.frag.spv)
hz_shader(clouds.slang      vertexMain   vertex   clouds.vert.spv)
hz_shader(clouds.slang      fragmentMain fragment clouds.frag.spv)
hz_shader(vol_clouds.slang  marchMain    fragment vol_clouds.frag.spv)
hz_shader(vol_clouds.slang  compositeMain fragment vol_clouds_comp.frag.spv)
hz_shader(vol_clouds.slang  gridMain     fragment vol_clouds_grid.frag.spv)
# Post-procesado
hz_shader(post.slang        bloomDownMain       fragment bloom_down.frag.spv)
hz_shader(post.slang        bloomPrefilterMain  fragment bloom_prefilter.frag.spv)
hz_shader(post.slang        bloomUpMain         fragment bloom_up.frag.spv)
hz_shader(post.slang        brightMain          fragment bright.frag.spv)
hz_shader(post.slang        glareMain           fragment glare.frag.spv)
hz_shader(post.slang        blurMain            fragment blur.frag.spv)
hz_shader(post.slang        kawaseMain          fragment kawase.frag.spv)
hz_shader(post.slang        trailsCompositeMain fragment trails_comp.frag.spv)
hz_shader(post.slang        trailsMain          fragment trails.frag.spv)
hz_shader(post.slang        fxaaMain            fragment fxaa.frag.spv)
hz_shader(composite.slang   fragmentMain        fragment composite.frag.spv)
# Interfaz
hz_shader(ui.slang          vertexMain   vertex   ui.vert.spv)
hz_shader(ui.slang          fragmentMain fragment ui.frag.spv)

add_custom_target(hz_shaders ALL DEPENDS ${HZ_SPIRV_OUTPUTS})
