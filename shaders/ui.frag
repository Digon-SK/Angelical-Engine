#version 450
// Rectangulos solidos (bit 31 de mask.y), imagen de UI (bit 30: el mapa) o glifos 5x7
// codificados en 35 bits por vertice
layout(location = 0) in vec2 inUV;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in uvec2 inMask;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uiImage;

void main() {
    if ((inMask.y & 0x40000000u) != 0u) {
        outColor = texture(uiImage, inUV) * inColor;
        return;
    }
    if ((inMask.y & 0x80000000u) == 0u) {
        ivec2 c = clamp(ivec2(floor(inUV * vec2(5.0, 7.0))), ivec2(0), ivec2(4, 6));
        uint bit = uint(c.y * 5 + c.x);
        uint word = bit < 32u ? inMask.x : inMask.y;
        if (((word >> (bit & 31u)) & 1u) == 0u) discard;
    }
    outColor = inColor;
}
