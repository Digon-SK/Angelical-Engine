#include "Animator.h"

namespace hz {

namespace {
float easeOf(AnimClip::Ease e, float t) { return e == AnimClip::Ease::Smooth ? t * t * (3.0f - 2.0f * t) : t; }
} // namespace

HumanPose AnimClip::sample(float t) const {
    if (keys.empty()) return HumanPose{};
    if (keys.size() == 1) return keys[0].pose;
    if (loop) {
        t = std::fmod(t, duration);
        if (t < 0.0f) t += duration;
    } else {
        t = glm::clamp(t, 0.0f, duration);
    }
    if (t <= keys.front().time && !loop) return keys.front().pose;
    // Tramo que contiene t (en bucle, el ultimo tramo va de la ultima clave a la primera + duracion)
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const PoseKey& a = keys[i];
        const PoseKey& b = keys[i + 1];
        if (t >= a.time && t <= b.time) {
            float u = (b.time > a.time) ? (t - a.time) / (b.time - a.time) : 1.0f;
            return blendPoses(a.pose, b.pose, easeOf(ease, u));
        }
    }
    const PoseKey& last = keys.back();
    if (!loop) return last.pose;
    const PoseKey& first = keys.front();
    float span = duration - last.time + first.time;
    float u = t >= last.time ? (t - last.time) / span : (t + duration - last.time) / span;
    return blendPoses(last.pose, first.pose, easeOf(ease, glm::clamp(u, 0.0f, 1.0f)));
}

vec3 AnimClip::sampleRootMotion(float t) const {
    if (rootMotion.empty()) return vec3(0.0f);
    if (t <= rootMotion.front().first) return rootMotion.front().second;
    for (size_t i = 0; i + 1 < rootMotion.size(); ++i) {
        const auto& a = rootMotion[i];
        const auto& b = rootMotion[i + 1];
        if (t >= a.first && t <= b.first) {
            float u = (b.first > a.first) ? (t - a.first) / (b.first - a.first) : 1.0f;
            return glm::mix(a.second, b.second, u);
        }
    }
    return rootMotion.back().second;
}

BoneMask maskFullBody() {
    BoneMask m;
    m.fill(1.0f);
    return m;
}
BoneMask maskUpperBody() {
    BoneMask m{};
    for (HumanBone b : {HumanBone::Torso, HumanBone::Head, HumanBone::UpperArmL, HumanBone::ForeArmL, HumanBone::UpperArmR,
                        HumanBone::ForeArmR})
        m[u32(b)] = 1.0f;
    return m;
}
BoneMask maskArms() {
    BoneMask m{};
    for (HumanBone b : {HumanBone::UpperArmL, HumanBone::ForeArmL, HumanBone::UpperArmR, HumanBone::ForeArmR}) m[u32(b)] = 1.0f;
    return m;
}

void Animator::play(const AnimClip* clip, const BoneMask& mask, float fadeIn, float rate) {
    if (m_action.clip && m_action.weight > 0.01f) m_prevAction = m_action;  // se desvanece la anterior
    m_prevAction.stopping = true;
    m_action = Slot{};
    m_action.clip = clip;
    m_action.mask = mask;
    m_action.rate = rate;
    m_action.fade = std::max(fadeIn, 1e-3f);
    m_action.weight = 0.0f;
}

void Animator::stopAction(float fadeOut) {
    if (!m_action.clip) return;
    m_action.stopping = true;
    m_action.fade = std::max(fadeOut, 1e-3f);
}

void Animator::snapshot(const HumanPose& from, float blendOut) {
    m_snapshot = from;
    m_snapWeight = 1.0f;
    m_snapRate = 1.0f / std::max(blendOut, 1e-3f);
}

vec3 Animator::actionRootMotion() const {
    if (!m_action.clip || m_action.stopping) return vec3(0.0f);
    return m_action.clip->sampleRootMotion(m_action.time) * m_action.weight;
}

HumanPose Animator::locomotionPose(float dt) {
    // Mezcla de marchas por el ratio suavizado (cambios de marcha sin saltos)
    m_smoothRatio += (m_ratio - m_smoothRatio) * (1.0f - std::exp(-dt * 10.0f));
    const float r = m_smoothRatio;
    const AnimClip* cycle[3] = {m_loco.walk, m_loco.run, m_loco.sprint};
    m_idleTime += dt;
    HumanPose idle = m_loco.idle ? m_loco.idle->sample(m_idleTime) : HumanPose{};
    m_idleAltW += (m_idleAltTarget - m_idleAltW) * (1.0f - std::exp(-dt * 5.0f));
    if (m_idleAlt && m_idleAltW > 0.001f) idle = blendPoses(idle, m_idleAlt->sample(m_idleTime), m_idleAltW);
    if (r < 0.02f || !m_loco.walk) {
        m_speed = 0.0f;
        return idle;
    }
    // Dos ciclos vecinos y su peso
    int i0 = 0;
    float w = 0.0f;
    if (r >= 1.0f) {
        i0 = std::min(int(r) - 1, 1);
        w = glm::clamp(r - float(i0 + 1), 0.0f, 1.0f);
    }
    const AnimClip* a = cycle[i0] ? cycle[i0] : m_loco.walk;
    const AnimClip* b = cycle[std::min(i0 + 1, 2)] ? cycle[std::min(i0 + 1, 2)] : a;
    // Fase compartida: la duracion del ciclo se interpola, la fase normalizada es comun
    float dur = glm::mix(a->duration, b->duration, w);
    float speed = glm::mix(a->rootSpeed, b->rootSpeed, w);
    float moveScale = r < 1.0f ? r : 1.0f;  // por debajo de "andar" se ralentiza el paso
    float dirSign = 1.0f;
    if (m_strafe) {
        // Con objetivo fijado: paso corto en cualquier direccion (hacia atras, el ciclo al reves)
        float len = glm::length(m_strafeDir);
        vec2 d = len > 1e-3f ? m_strafeDir / len : vec2(0.0f, 1.0f);
        dirSign = d.y < -0.3f ? -1.0f : 1.0f;
        float yaw = std::atan2(-d.x * dirSign, d.y * dirSign);   // giro de cadera hacia el desplazamiento
        yaw = glm::clamp(yaw, -1.2f, 1.2f);
        m_strafeYaw += (yaw - m_strafeYaw) * (1.0f - std::exp(-dt * 10.0f));
    } else {
        m_strafeYaw += (0.0f - m_strafeYaw) * (1.0f - std::exp(-dt * 10.0f));
    }
    m_phase += dt / std::max(dur, 0.05f) * std::max(moveScale, 0.35f) * dirSign;
    m_phase -= std::floor(m_phase);
    m_speed = speed * moveScale;
    HumanPose pa = a->sample(m_phase * a->duration);
    HumanPose pb = b->sample(m_phase * b->duration);
    HumanPose moving = blendPoses(pa, pb, w);
    if (std::abs(m_strafeYaw) > 1e-3f) {
        // cadera y piernas giran hacia el desplazamiento; el torso compensa para seguir mirando al rival
        moving.pelvisRotation = glm::angleAxis(m_strafeYaw, vec3(0, 1, 0)) * moving.pelvisRotation;
        moving.joints[u32(HumanBone::Torso)] = jointZ(-m_strafeYaw) * moving.joints[u32(HumanBone::Torso)];
    }
    return r < 1.0f ? blendPoses(idle, moving, glm::smoothstep(0.0f, 1.0f, r)) : moving;
}

void Animator::update(float dt) {
    HumanPose p = locomotionPose(dt);

    // Postura del tren superior (con fundido de su peso)
    m_stanceWeight += (m_stanceTarget - m_stanceWeight) * (1.0f - std::exp(-dt * 8.0f));
    if (m_stance && m_stanceWeight > 0.001f) {
        m_stanceTime += dt;
        p = blendPosesMasked(p, m_stance->sample(m_stanceTime), m_stanceWeight, m_stanceMask);
    }

    // Acciones (la anterior se desvanece mientras entra la nueva)
    auto advance = [&](Slot& s) {
        if (!s.clip) return;
        s.time += dt * s.rate;
        bool ended = !s.clip->loop && s.time >= s.clip->duration;
        if (s.stopping) s.weight -= dt / s.fade;
        else s.weight = std::min(1.0f, s.weight + dt / s.fade);
        if (s.weight <= 0.0f && s.stopping) s = Slot{};
        (void)ended;
    };
    advance(m_prevAction);
    advance(m_action);
    if (m_prevAction.clip) p = blendPosesMasked(p, m_prevAction.clip->sample(m_prevAction.time), m_prevAction.weight, m_prevAction.mask);
    if (m_action.clip) p = blendPosesMasked(p, m_action.clip->sample(m_action.time), m_action.weight, m_action.mask);

    // Instantanea (vuelta desde el ragdoll): parte de la pose fisica y se funde a la animada
    if (m_snapWeight > 0.0f) {
        float w = m_snapWeight * m_snapWeight * (3.0f - 2.0f * m_snapWeight);
        p = blendPoses(p, m_snapshot, w);
        m_snapWeight = std::max(0.0f, m_snapWeight - dt * m_snapRate);
    }
    m_pose = p;
}
} // namespace hz
