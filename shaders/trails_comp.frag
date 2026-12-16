#version 450
#extension GL_GOOGLE_include_directive : require
#include "post_common.glsl"
// Trails (2/2): la estela es la diferencia entre la historia (media en el tiempo) y la imagen
// actual. Se tinta una sola vez aqui, fuera de la realimentacion: una imagen quieta (historia =
// imagen) sale exactamente igual a cualquier FPS y resolucion. Las estelas claras se imponen
// (rastros de luz); las oscuras solo velan a medias.
// tex0 = imagen actual, tex1 = historia nueva; pc.a.x = 1 activado, pc.b.rgb = tinte de la estela
void main() {
    vec3 cur = texture(tex0, inUV).rgb;
    vec3 d = texture(tex1, inUV).rgb - cur;
    vec3 trail = (max(d, 0.0) + 0.5 * min(d, 0.0)) * pc.b.rgb * pc.a.x;
    outColor = vec4(clamp(cur + trail, 0.0, 1.0), 1.0);
}
