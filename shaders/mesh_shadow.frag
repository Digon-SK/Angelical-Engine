#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// Sombra de las tarjetas de follaje: recorta con el mismo alpha test que el color, asi la copa
// proyecta manchas de hojas y no cuadrados. Las mallas opacas no muestrean nada.
layout(location = 0) in vec2 sUV;
layout(location = 1) flat in float sLayer;

void main() {
    if (sLayer >= 0.0 && frame.worldMap2.w > 0.5) {
        if (cardSample(sUV, int(sLayer + 0.5)).a < 0.5) discard;
    }
}
