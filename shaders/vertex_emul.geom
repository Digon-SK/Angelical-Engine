#version 450
#extension GL_GOOGLE_include_directive : require
#include "vertex_io.glsl"
// Entrega a cada fragmento los datos de los 3 vertices + coordenadas baricentricas
layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in Vin { VARYINGS } gin[];
layout(location = 0) out Vout { VARYINGS } gout;
layout(location = 11) flat out vec3 triPos[3];
layout(location = 14) flat out vec3 triNormal[3];
layout(location = 17) out vec3 bary;

void main() {
    for (int i = 0; i < 3; ++i) {
        gout.relPos = gin[i].relPos;
        gout.normal = gin[i].normal;
        gout.material = gin[i].material;
        gout.vDiffuse = gin[i].vDiffuse;
        gout.vSpecular = gin[i].vSpecular;
        gout.viewDepth = gin[i].viewDepth;
        gout.surf = gin[i].surf;
        gout.localPos = gin[i].localPos;
        gout.localNormal = gin[i].localNormal;
        gout.prelit = gin[i].prelit;
        gout.fx = gin[i].fx;
        for (int k = 0; k < 3; ++k) {
            triPos[k] = gin[k].relPos;
            triNormal[k] = gin[k].normal;
        }
        bary = vec3(i == 0, i == 1, i == 2);
        gl_Position = gl_in[i].gl_Position;
        EmitVertex();
    }
    EndPrimitive();
}
