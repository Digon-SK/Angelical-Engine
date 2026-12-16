#pragma once
#include "PhysicsWorld.h"
#include "anim/HumanSkeleton.h"
#include <array>
#include <string>

namespace hz {
class Renderer;

// ---------------------------------------------------------------------------
// Active ragdoll humanoide sobre Box3D.
//
// Mismo principio que Godot-Active-Ragdolls (R3X-G1L6AME5H): un esqueleto fisico de
// cuerpos rigidos + articulaciones que intenta seguir en todo momento una pose animada.
//   1) Cada articulacion esferica tiene un resorte angular (spring) cuyo objetivo es la
//      rotacion local de la animacion (b3SphericalJoint_SetTargetRotation). Es el
//      equivalente a los resortes angulares del Generic6DOFJoint de Godot.
//   2) Un controlador PD en espacio de mundo aplica torque a pelvis y torso para seguir
//      la orientacion global objetivo (mantenerse erguido y mirar hacia el rumbo).
//   3) Soporte de altura + control de velocidad sobre la pelvis (locomocion activa).
//   4) "Fuerza" (strength) global y por hueso: 0 = ragdoll flacido, 1 = sigue la animacion.
//      Al recibir un golpe la fuerza cae y se recupera con el tiempo (tambaleo realista).
// La animacion es procedural (idle/caminar/correr) para no depender de assets; se puede
// sustituir por poses de un esqueleto animado llamando setTargetPose().
// ---------------------------------------------------------------------------
struct RagdollDesc {
    dvec3 position{0.0};
    float heading = 0.0f;   // radianes, 0 = mirando a -Z
    float scale = 1.0f;
    vec4 color{0.8f, 0.35f, 0.2f, 0.6f};
    bool useBoneColors = false;                    // vestimenta por hueso (kimono, hakama...)
    std::array<vec4, kRagdollBones> boneColors{};
};

// Capsula fisica de un hueso (extremos en mundo) para pruebas de impacto
struct BoneCapsule {
    dvec3 a, b;
    float radius;
};

struct RagdollTuning {
    float jointHertz = 9.0f;          // rigidez de los resortes de articulacion
    float jointDamping = 0.8f;
    float uprightHertz = 3.0f;        // PD de equilibrio en espacio de mundo
    float uprightDamping = 0.9f;
    float supportHeight = 0.97f;      // altura de la pelvis sobre el suelo
    float supportHertz = 4.0f;
    float moveResponse = 6.0f;        // respuesta de la velocidad horizontal
    float recoveryRate = 0.45f;       // recuperacion de fuerza por segundo
};

class ActiveRagdoll : NonCopyable {
public:
    bool create(PhysicsWorld& physics, const RagdollDesc& desc, int groupIndex);
    // Crea el ragdoll en una pose cualquiera (la del personaje animado en ese instante), con la
    // velocidad lineal de cada hueso. Es el paso "animacion -> fisica".
    bool createFromSkeleton(PhysicsWorld& physics, const RagdollDesc& desc, const SkeletonWorld& bones,
                            const std::array<vec3, kHumanBones>& velocities, int groupIndex);
    // Lee la pose fisica actual (paso "fisica -> animacion")
    void readSkeleton(const PhysicsWorld& physics, SkeletonWorld& out, bool interpolated = true) const;
    // Equilibrio activo (pelvis/torso erguidos + soporte). Sin el, solo musculos de articulacion.
    bool balance = true;
    void destroy(PhysicsWorld& physics);

    // Control: se llama en cada paso fijo de fisica (antes de b3World_Step)
    void control(PhysicsWorld& physics, float dt);
    void draw(Renderer& renderer, const PhysicsWorld& physics) const;

    void setMove(const vec2& directionXZ, float speed);  // velocidad deseada en m/s
    void setHeading(float radians) { m_heading = radians; }
    // Golpe: impulso en un punto, reduce la fuerza temporalmente
    void hit(PhysicsWorld& physics, const dvec3& point, const vec3& impulse, float stagger = 0.9f);
    void setStrength(float s) { m_strength = glm::clamp(s, 0.0f, 1.0f); m_targetStrength = m_strength; }
    void setTargetStrength(float s) { m_targetStrength = glm::clamp(s, 0.0f, 1.0f); }
    // Pose objetivo manual (rotaciones locales por articulacion); desactiva la animacion procedural
    void setTargetPose(const std::array<quat, kRagdollBones>& localRotations);
    void useProceduralAnimation() { m_manualPose = false; }

    // Capas de pose por hueso sobre la locomocion (ataques, guardia, gestos): rotacion local
    // objetivo, peso de mezcla [0,1] y multiplicador de rigidez del musculo (golpes rapidos).
    // Ejes de cada articulacion: Z = direccion del hueso, X = derecha del personaje.
    void setOverride(RagdollBone bone, const quat& localRotation, float weight, float stiffness = 1.0f);
    void clearOverrides();

    // Consultas de huesos
    BodyId body(RagdollBone bone) const { return m_parts[u32(bone)].body; }
    RigidTransform boneTransform(const PhysicsWorld& physics, RagdollBone bone, bool interpolated = true) const;
    dvec3 boneEnd(const PhysicsWorld& physics, RagdollBone bone, bool interpolated = true) const;  // extremo distal
    BoneCapsule boneCapsule(const PhysicsWorld& physics, RagdollBone bone) const;
    vec3 velocity() const;
    float heading() const { return m_heading; }
    bool grounded() const { return m_grounded; }
    float totalMass() const { return m_totalMass; }
    void setEmissive(const vec3& e) { m_emissive = e; }

    dvec3 position(const PhysicsWorld& physics) const;
    float strength() const { return m_strength; }
    bool alive() const { return m_created; }
    RagdollTuning tuning;

private:
    struct Part {
        BodyId body = b3_nullBodyId;
        b3JointId joint = b3_nullJointId;  // articulacion con el padre
        int parent = -1;
        float halfHeight = 0.0f, radius = 0.0f;
        quat restRotation{1, 0, 0, 0};    // orientacion de reposo en espacio del personaje
        float strength = 1.0f;            // multiplicador por hueso
        float mass = 1.0f;
    };
    void animate(float dt);
    void applyUpright(Part& p, const quat& target, float dt, float gain);

    std::array<Part, kRagdollBones> m_parts;
    std::array<quat, kRagdollBones> m_target;  // rotacion local objetivo por articulacion
    struct Override {
        quat rotation{1, 0, 0, 0};
        float weight = 0.0f;
        float stiffness = 1.0f;
    };
    std::array<Override, kRagdollBones> m_overrides{};
    std::array<vec4, kRagdollBones> m_boneColors{};
    bool m_useBoneColors = false;
    bool m_grounded = false;
    vec3 m_emissive{0.0f};
    bool m_created = false;
    bool m_manualPose = false;
    float m_heading = 0.0f;
    vec2 m_moveDir{0.0f};
    float m_moveSpeed = 0.0f;
    float m_strength = 1.0f, m_targetStrength = 1.0f;
    float m_phase = 0.0f;
    float m_time = 0.0f;
    float m_totalMass = 0.0f;
    float m_scale = 1.0f;
    vec4 m_color{1.0f};
};
} // namespace hz
