#pragma once
#include "core/MathUtil.h"
#include <array>

namespace hz {

// ---------------------------------------------------------------------------
// Esqueleto humanoide de 13 huesos compartido por la ANIMACION y el RAGDOLL.
//
// Una pose es, por hueso, la rotacion de su articulacion en el marco de la articulacion
// (identidad = reposo). Es exactamente lo que persiguen los muelles del active ragdoll,
// asi que una pose animada se puede:
//   - resolver por cinematica directa (FK) para dibujar al personaje animado,
//   - dar como objetivo a los musculos del ragdoll (reaccion fisica a un golpe),
//   - leer de vuelta desde los cuerpos fisicos (IK inversa trivial) para volver a la
//     animacion mezclando desde donde quedo el cuerpo.
// Ejes de cada articulacion: Z = direccion del hueso, X = derecha del personaje.
//   brazos/piernas: +X = flexion hacia delante · brazos: +Y = hacia la derecha del personaje
//   torso/cabeza:  -X = inclinarse hacia delante · +Z = girar a la izquierda
//   espinillas: -X = doblar la rodilla · pies: +X = punta arriba
// ---------------------------------------------------------------------------
enum class RagdollBone : u32 {
    Pelvis, Torso, Head,
    UpperArmL, ForeArmL, UpperArmR, ForeArmR,
    ThighL, ShinL, FootL, ThighR, ShinR, FootR,
    Count
};
using HumanBone = RagdollBone;
constexpr u32 kRagdollBones = u32(RagdollBone::Count);
constexpr u32 kHumanBones = kRagdollBones;

struct HumanBoneDef {
    vec3 start, end;       // espacio del personaje en reposo (m): suelo en y=0, mirando a -Z
    vec3 anchor;           // punto de la articulacion con el padre
    vec3 center;           // centro del cuerpo rigido
    float radius;
    float halfHeight;      // semieje de la capsula (sin las tapas)
    float length;
    int parent;
    float coneDeg, twistDeg;
    float strength;        // fuerza relativa del musculo en el ragdoll
    quat bodyRest;         // orientacion del cuerpo en reposo (+Y local = direccion del hueso)
    quat jointFrame;       // marco de la articulacion en reposo
};
const HumanBoneDef& humanBone(u32 index);
inline const HumanBoneDef& humanBone(HumanBone b) { return humanBone(u32(b)); }

// Pose completa: articulaciones + raiz (desplazamiento y giro de la pelvis respecto al reposo)
struct HumanPose {
    std::array<quat, kHumanBones> joints;
    vec3 pelvisOffset{0.0f};       // espacio del personaje
    quat pelvisRotation{1, 0, 0, 0};
    HumanPose() { joints.fill(quat(1, 0, 0, 0)); }
};

// Mezcla de poses (slerp por articulacion por el camino corto)
HumanPose blendPoses(const HumanPose& a, const HumanPose& b, float t);
// Mezcla con mascara por hueso (pesos 0..1 multiplicados por t)
HumanPose blendPosesMasked(const HumanPose& a, const HumanPose& b, float t, const std::array<float, kHumanBones>& mask);

struct BoneWorld {
    dvec3 position;   // centro del cuerpo
    quat rotation;    // orientacion del cuerpo (+Y local = hueso)
};
using SkeletonWorld = std::array<BoneWorld, kHumanBones>;

// FK: 'root' es el punto del suelo bajo la pelvis; heading 0 = mirando a -Z
void solveSkeleton(const HumanPose& pose, const dvec3& root, float heading, SkeletonWorld& out, float scale = 1.0f);
// Inversa: pose a partir de los cuerpos (p. ej. leidos del ragdoll). Deduce rumbo (guinada de la
// pelvis) y raiz (bajo la pelvis, a la altura groundY); el resto queda en pelvisOffset/Rotation.
void poseFromSkeleton(const SkeletonWorld& bones, double groundY, HumanPose& pose, dvec3& root, float& heading,
                      float scale = 1.0f);

// Utilidades sobre huesos resueltos
dvec3 boneEndPoint(const SkeletonWorld& s, HumanBone b, float scale = 1.0f);     // extremo distal
void boneSegment(const SkeletonWorld& s, HumanBone b, dvec3& a, dvec3& bEnd, float& radius, float scale = 1.0f);

// Atajos para escribir poses: rotaciones sobre los ejes de la articulacion
inline quat jointX(float a) { return glm::angleAxis(a, vec3(1, 0, 0)); }
inline quat jointY(float a) { return glm::angleAxis(a, vec3(0, 1, 0)); }
inline quat jointZ(float a) { return glm::angleAxis(a, vec3(0, 0, 1)); }
// flexion (X), abduccion (Y) y giro (Z) en ese orden de aplicacion: Z * Y * X
inline quat jointEuler(float flex, float abduct = 0.0f, float twist = 0.0f) { return jointZ(twist) * jointY(abduct) * jointX(flex); }
} // namespace hz
