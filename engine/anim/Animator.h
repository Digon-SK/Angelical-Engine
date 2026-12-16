#pragma once
#include "HumanSkeleton.h"
#include <string>
#include <vector>

namespace hz {

// ---------------------------------------------------------------------------
// Clip de animacion por fotogramas clave (poses completas en el tiempo).
// Los clips se pueden escribir a mano (poses), generar por codigo (ciclos de paso) o, mas
// adelante, importar. Interpolacion: slerp con suavizado por tramo (Ease::Smooth da el
// "golpe y pausa" de la animacion estilizada; Ease::Linear para ciclos densos).
// ---------------------------------------------------------------------------
struct PoseKey {
    float time;
    HumanPose pose;
};

struct AnimClip {
    enum class Ease { Linear, Smooth };
    std::string name;
    float duration = 1.0f;
    bool loop = false;
    Ease ease = Ease::Smooth;
    float rootSpeed = 0.0f;          // m/s hacia delante a velocidad 1 (ciclos de locomocion)
    std::vector<PoseKey> keys;       // ordenadas por tiempo; en bucle, la ultima enlaza con la primera
    // Velocidad de raiz durante la accion (espacio del personaje, m/s): estocadas, esquivas...
    std::vector<std::pair<float, vec3>> rootMotion;

    HumanPose sample(float t) const;
    vec3 sampleRootMotion(float t) const;
    AnimClip& key(float time, const HumanPose& pose) { keys.push_back({time, pose}); return *this; }
};

// Mascaras de huesos frecuentes
using BoneMask = std::array<float, kHumanBones>;
BoneMask maskFullBody();
BoneMask maskUpperBody();      // torso, cabeza y brazos
BoneMask maskArms();

// ---------------------------------------------------------------------------
// Animator: mezcla de capas al estilo de los peatones de GTA SA.
//   1) Locomocion: idle / andar / trotar / esprintar mezclados por el "move blend ratio"
//      (0..3) con fase compartida, de modo que los pies no patinan al cambiar de marcha.
//      La velocidad del clip ES la velocidad del personaje (la animacion manda).
//      Modo "lateral" (con objetivo fijado): se camina en cualquier direccion girando
//      cadera y piernas hacia el desplazamiento y compensando con el torso.
//   2) Postura: capa de tren superior permanente (p. ej. guardia con katana).
//   3) Accion: un clip con mascara (ataque, esquiva, reaccion, levantarse...), con fundido.
//   4) Instantanea: pose congelada (p. ej. la del ragdoll) que se desvanece hacia lo animado.
// ---------------------------------------------------------------------------
class Animator {
public:
    struct Locomotion {
        const AnimClip* idle = nullptr;
        const AnimClip* walk = nullptr;
        const AnimClip* run = nullptr;
        const AnimClip* sprint = nullptr;
    };
    void setLocomotion(const Locomotion& l) { m_loco = l; }
    void setStance(const AnimClip* clip, const BoneMask& mask) { m_stance = clip; m_stanceMask = mask; }
    void setStanceWeight(float w) { m_stanceTarget = glm::clamp(w, 0.0f, 1.0f); }
    // Segundo reposo (p. ej. en guardia frente a relajado): se funde con el de la locomocion segun w
    void setAltIdle(const AnimClip* clip, float w) { m_idleAlt = clip; m_idleAltTarget = glm::clamp(w, 0.0f, 1.0f); }

    // ratio 0..3; strafeLocal = direccion de avance relativa al personaje (x derecha, y delante)
    void setMoveRatio(float ratio) { m_ratio = glm::clamp(ratio, 0.0f, 3.0f); }
    void setStrafe(bool on, const vec2& strafeLocal = vec2(0.0f)) { m_strafe = on; m_strafeDir = strafeLocal; }

    void play(const AnimClip* clip, const BoneMask& mask, float fadeIn = 0.08f, float rate = 1.0f);
    void stopAction(float fadeOut = 0.15f);
    void snapshot(const HumanPose& from, float blendOut);

    void update(float dt);

    const HumanPose& pose() const { return m_pose; }
    float locomotionSpeed() const { return m_speed; }     // m/s a aplicar al controlador
    vec3 actionRootMotion() const;                          // m/s (espacio del personaje)
    const AnimClip* action() const { return m_action.clip; }
    float actionTime() const { return m_action.time; }
    bool actionFinished() const { return !m_action.clip || (!m_action.clip->loop && m_action.time >= m_action.clip->duration); }
    float phase() const { return m_phase; }

private:
    HumanPose locomotionPose(float dt);
    struct Slot {
        const AnimClip* clip = nullptr;
        BoneMask mask{};
        float time = 0.0f;
        float rate = 1.0f;
        float weight = 0.0f;
        float fade = 0.1f;    // s para entrar/salir
        bool stopping = false;
    };
    Locomotion m_loco;
    const AnimClip* m_stance = nullptr;
    BoneMask m_stanceMask{};
    float m_stanceWeight = 0.0f, m_stanceTarget = 1.0f, m_stanceTime = 0.0f;
    Slot m_action, m_prevAction;
    HumanPose m_snapshot;
    float m_snapWeight = 0.0f, m_snapRate = 0.0f;
    float m_ratio = 0.0f, m_smoothRatio = 0.0f;
    bool m_strafe = false;
    vec2 m_strafeDir{0.0f};
    float m_strafeYaw = 0.0f;
    float m_phase = 0.0f, m_idleTime = 0.0f;
    const AnimClip* m_idleAlt = nullptr;
    float m_idleAltTarget = 0.0f, m_idleAltW = 0.0f;
    float m_speed = 0.0f;
    HumanPose m_pose;
};
} // namespace hz
