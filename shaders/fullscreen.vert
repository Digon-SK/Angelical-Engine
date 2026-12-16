#version 450
// Triangulo que cubre la pantalla (sin vertex buffer)
layout(location = 0) out vec2 outUV;
layout(location = 1) out vec2 outNDC;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    outUV = p;
    outNDC = p * 2.0 - 1.0;
    gl_Position = vec4(outNDC, 0.0, 1.0);  // z = 0: plano lejano con Z invertida
}
