#version 450
// UI/HUD en pixeles de pantalla (origen arriba-izquierda)
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;
layout(location = 3) in uvec2 inMask;
layout(push_constant) uniform Push { vec4 screen; } pc;  // ancho, alto, 1/ancho, 1/alto

layout(location = 0) out vec2 outUV;
layout(location = 1) out vec4 outColor;
layout(location = 2) flat out uvec2 outMask;

void main() {
    outUV = inUV;
    outColor = inColor;
    outMask = inMask;
    gl_Position = vec4(inPos * pc.screen.zw * 2.0 - 1.0, 0.0, 1.0);
}
