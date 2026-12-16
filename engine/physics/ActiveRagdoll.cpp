#include "ActiveRagdoll.h"
#include "render/Renderer.h"

namespace hz {

namespace {
constexpr u64 kRagdollCategory = 0x2;
} // namespace

bool ActiveRagdoll::create(PhysicsWorld& physics, const RagdollDesc& desc, int groupIndex) {
    SkeletonWorld rest;
    solveSkeleton(HumanPose{}, desc.position, desc.heading, rest, desc.scale);
    std::array<vec3, kHumanBones> zero;
    zero.fill(vec3(0.0f));
    return createFromSkeleton(physics, desc, rest, zero, groupIndex);
}

bool ActiveRagdoll::createFromSkeleton(PhysicsWorld& physics, const RagdollDesc& desc, const SkeletonWorld& bones,
                                       const std::array<vec3, kHumanBones>& velocities, int groupIndex) {
    m_scale = desc.scale;
    m_heading = desc.heading;
    m_color = desc.color;
    m_useBoneColors = desc.useBoneColors;
    m_boneColors = desc.boneColors;
    m_totalMass = 0.0f;

    for (u32 i = 0; i < kRagdollBones; ++i) {
        const HumanBoneDef& b = humanBone(i);
        Part& p = m_parts[i];
        p.radius = b.radius * m_scale;
        p.halfHeight = b.halfHeight * m_scale;
        p.restRotation = b.bodyRest;
        p.parent = b.parent;
        p.strength = b.strength;
        p.body = physics.createCapsule(bones[i].position, bones[i].rotation, p.halfHeight, p.radius, 1000.0f, -groupIndex);
        b3Body_SetLinearVelocity(p.body, toB3(velocities[i]));
        p.mass = b3Body_GetMass(p.body);
        m_totalMass += p.mass;
        m_target[i] = quat(1, 0, 0, 0);
    }

    // Articulaciones esfericas con limites de cono/giro y resorte angular hacia la pose. Los marcos
    // locales salen del reposo, asi que no dependen de la pose en la que se crea el ragdoll.
    for (u32 i = 0; i < kRagdollBones; ++i) {
        const HumanBoneDef& b = humanBone(i);
        if (b.parent < 0) continue;
        const HumanBoneDef& pb = humanBone(u32(b.parent));
        Part& child = m_parts[i];
        Part& parent = m_parts[b.parent];
        b3SphericalJointDef jd = b3DefaultSphericalJointDef();
        jd.base.bodyIdA = parent.body;
        jd.base.bodyIdB = child.body;
        jd.base.localFrameA.p = toB3(glm::inverse(pb.bodyRest) * ((b.anchor - pb.center) * m_scale));
        jd.base.localFrameA.q = toB3(glm::normalize(glm::inverse(pb.bodyRest) * b.jointFrame));
        jd.base.localFrameB.p = toB3(glm::inverse(b.bodyRest) * ((b.anchor - b.center) * m_scale));
        jd.base.localFrameB.q = toB3(glm::normalize(glm::inverse(b.bodyRest) * b.jointFrame));
        jd.base.collideConnected = false;
        jd.enableSpring = true;
        jd.hertz = tuning.jointHertz;
        jd.dampingRatio = tuning.jointDamping;
        jd.targetRotation = b3Quat_identity;
        jd.enableConeLimit = true;
        jd.coneAngle = glm::radians(b.coneDeg);
        jd.enableTwistLimit = true;
        jd.lowerTwistAngle = -glm::radians(b.twistDeg);
        jd.upperTwistAngle = glm::radians(b.twistDeg);
        child.joint = b3CreateSphericalJoint(physics.world(), &jd);
    }
    m_created = true;
    m_strength = m_targetStrength = 1.0f;
    return true;
}

void ActiveRagdoll::readSkeleton(const PhysicsWorld& physics, SkeletonWorld& out, bool interp) const {
    for (u32 i = 0; i < kRagdollBones; ++i) {
        RigidTransform t = interp ? physics.interpolated(m_parts[i].body) : physics.transform(m_parts[i].body);
        out[i].position = t.position;
        out[i].rotation = t.rotation;
    }
}

void ActiveRagdoll::destroy(PhysicsWorld& physics) {
    if (!m_created) return;
    for (Part& p : m_parts) {
        if (b3Joint_IsValid(p.joint)) b3DestroyJoint(p.joint, false);
        physics.destroyBody(p.body);
        p = Part{};
    }
    m_created = false;
}

void ActiveRagdoll::setMove(const vec2& dir, float speed) {
    float l = glm::length(dir);
    m_moveDir = l > 1e-4f ? dir / l : vec2(0.0f);
    m_moveSpeed = l > 1e-4f ? speed : 0.0f;
}

void ActiveRagdoll::setTargetPose(const std::array<quat, kRagdollBones>& localRotations) {
    m_target = localRotations;
    m_manualPose = true;
}

// Animacion procedural de locomocion (rotaciones sobre el eje X de cada articulacion)
void ActiveRagdoll::animate(float dt) {
    if (m_manualPose) return;
    float move = glm::clamp(m_moveSpeed / 4.0f, 0.0f, 1.5f);
    float amp = std::min(move, 1.0f);
    float freq = 1.1f + 0.9f * move;
    if (amp > 0.01f) m_phase += dt * freq * 2.0f * kPi;
    else m_phase = std::fmod(m_phase, 2.0f * kPi) * std::max(0.0f, 1.0f - dt * 3.0f);
    float s = std::sin(m_phase), c = std::cos(m_phase);
    auto X = [](float a) { return glm::angleAxis(a, vec3(1, 0, 0)); };
    float breathe = 0.02f * std::sin(m_time * 1.7f);

    m_target[u32(RagdollBone::Torso)] = X(-0.10f * amp - breathe);  // inclinacion hacia delante al correr
    m_target[u32(RagdollBone::Head)] = X(0.06f * amp);
    m_target[u32(RagdollBone::ThighL)] = X(0.55f * amp * s);
    m_target[u32(RagdollBone::ThighR)] = X(-0.55f * amp * s);
    m_target[u32(RagdollBone::ShinL)] = X(-(0.06f + 1.1f * amp * std::max(0.0f, c)));
    m_target[u32(RagdollBone::ShinR)] = X(-(0.06f + 1.1f * amp * std::max(0.0f, -c)));
    m_target[u32(RagdollBone::FootL)] = X(0.2f * amp * std::max(0.0f, c));
    m_target[u32(RagdollBone::FootR)] = X(0.2f * amp * std::max(0.0f, -c));
    m_target[u32(RagdollBone::UpperArmL)] = X(-0.5f * amp * s + 0.05f);
    m_target[u32(RagdollBone::UpperArmR)] = X(0.5f * amp * s + 0.05f);
    m_target[u32(RagdollBone::ForeArmL)] = X(0.25f + 0.6f * amp);
    m_target[u32(RagdollBone::ForeArmR)] = X(0.25f + 0.6f * amp);
}

void ActiveRagdoll::setOverride(RagdollBone bone, const quat& rot, float weight, float stiffness) {
    Override& o = m_overrides[u32(bone)];
    o.rotation = rot;
    o.weight = glm::clamp(weight, 0.0f, 1.0f);
    o.stiffness = std::max(stiffness, 0.1f);
}

void ActiveRagdoll::clearOverrides() {
    for (Override& o : m_overrides) o = Override{};
}

RigidTransform ActiveRagdoll::boneTransform(const PhysicsWorld& physics, RagdollBone bone, bool interp) const {
    if (!m_created) return {};
    return interp ? physics.interpolated(m_parts[u32(bone)].body) : physics.transform(m_parts[u32(bone)].body);
}

dvec3 ActiveRagdoll::boneEnd(const PhysicsWorld& physics, RagdollBone bone, bool interp) const {
    const Part& p = m_parts[u32(bone)];
    RigidTransform t = boneTransform(physics, bone, interp);
    return t.position + dvec3(t.rotation * vec3(0.0f, p.halfHeight + p.radius * 0.6f, 0.0f));
}

BoneCapsule ActiveRagdoll::boneCapsule(const PhysicsWorld& physics, RagdollBone bone) const {
    const Part& p = m_parts[u32(bone)];
    RigidTransform t = physics.transform(p.body);
    vec3 axis = t.rotation * vec3(0.0f, p.halfHeight, 0.0f);
    return {t.position - dvec3(axis), t.position + dvec3(axis), p.radius};
}

vec3 ActiveRagdoll::velocity() const {
    return m_created ? fromB3(b3Body_GetLinearVelocity(m_parts[0].body)) : vec3(0.0f);
}

void ActiveRagdoll::applyUpright(Part& p, const quat& target, float dt, float gain) {
    b3Quat bq = b3Body_GetRotation(p.body);
    quat q = fromB3(bq);
    quat err = target * glm::inverse(q);
    if (err.w < 0.0f) err = -err;
    vec3 axis(err.x, err.y, err.z);
    float sinHalf = glm::length(axis);
    vec3 rotVec(0.0f);
    if (sinHalf > 1e-5f) rotVec = axis / sinHalf * (2.0f * std::atan2(sinHalf, err.w));
    vec3 w = fromB3(b3Body_GetAngularVelocity(p.body));
    float omega = 2.0f * kPi * tuning.uprightHertz;
    float kp = omega * omega, kd = 2.0f * tuning.uprightDamping * omega;
    // inercia efectiva: el cuerpo entero cuelga de la pelvis/torso
    float inertia = m_totalMass * 0.12f * m_scale * m_scale;
    vec3 torque = inertia * (kp * rotVec - kd * w) * gain;
    float maxTorque = m_totalMass * 40.0f;
    float tl = glm::length(torque);
    if (tl > maxTorque) torque *= maxTorque / tl;
    b3Body_ApplyTorque(p.body, toB3(torque), true);
    (void)dt;
}

void ActiveRagdoll::control(PhysicsWorld& physics, float dt) {
    if (!m_created) return;
    m_time += dt;
    m_strength = std::min(m_targetStrength, m_strength + tuning.recoveryRate * dt);
    animate(dt);
    for (u32 i = 0; i < kRagdollBones; ++i) {
        const Override& o = m_overrides[i];
        if (o.weight > 0.0f) m_target[i] = glm::normalize(glm::slerp(m_target[i], o.rotation, o.weight));
    }

    // 1) Resortes de articulacion hacia la pose animada
    for (u32 i = 0; i < kRagdollBones; ++i) {
        Part& p = m_parts[i];
        if (B3_IS_NULL(p.joint)) continue;
        float s = m_strength * p.strength;
        if (s < 0.03f) {
            b3SphericalJoint_EnableSpring(p.joint, false);
            continue;
        }
        b3SphericalJoint_EnableSpring(p.joint, true);
        const Override& o = m_overrides[i];
        float stiff = 1.0f + (o.stiffness - 1.0f) * o.weight;
        b3SphericalJoint_SetSpringHertz(p.joint, tuning.jointHertz * s * stiff);
        b3SphericalJoint_SetSpringDampingRatio(p.joint, tuning.jointDamping);
        b3SphericalJoint_SetTargetRotation(p.joint, toB3(m_target[i]));
    }

    Part& pelvis = m_parts[u32(RagdollBone::Pelvis)];
    Part& torso = m_parts[u32(RagdollBone::Torso)];
    if (m_strength < 0.15f || !balance) return;  // flacido (o sin equilibrio): solo musculos/fisica pasiva

    // 2) Equilibrio: orientacion global de pelvis y torso (rumbo + erguido)
    const quat headingQ = glm::angleAxis(m_heading, vec3(0, 1, 0));
    float balanceGain = glm::smoothstep(0.15f, 0.6f, m_strength);
    applyUpright(pelvis, headingQ * pelvis.restRotation, dt, balanceGain);
    applyUpright(torso, headingQ * torso.restRotation, dt, balanceGain * 0.7f);

    // 3) Soporte de altura sobre el suelo + locomocion
    RigidTransform pt = physics.transform(pelvis.body);
    RayHit hit;
    const float probe = tuning.supportHeight * m_scale + 0.6f;
    m_grounded = physics.raycast(pt.position, vec3(0, -1, 0), probe, hit, ~kRagdollCategory);
    if (!m_grounded) return;
    vec3 v = fromB3(b3Body_GetLinearVelocity(pelvis.body));
    float omega = 2.0f * kPi * tuning.supportHertz;
    float desired = tuning.supportHeight * m_scale;
    float accel = 9.81f + omega * omega * (desired - hit.distance) - 2.0f * 0.9f * omega * v.y;
    float up = glm::clamp(m_totalMass * accel * balanceGain, 0.0f, m_totalMass * 30.0f);
    b3Body_ApplyForceToCenter(pelvis.body, {0.0f, up, 0.0f}, true);

    vec2 vd = m_moveDir * m_moveSpeed;
    vec2 dv = vd - vec2(v.x, v.z);
    vec2 f = dv * (m_totalMass * tuning.moveResponse * balanceGain);
    float fl = glm::length(f), fmax = m_totalMass * 18.0f;
    if (fl > fmax) f *= fmax / fl;
    b3Body_ApplyForceToCenter(pelvis.body, {f.x * 0.7f, 0.0f, f.y * 0.7f}, true);
    b3Body_ApplyForceToCenter(torso.body, {f.x * 0.3f, 0.0f, f.y * 0.3f}, true);
}

void ActiveRagdoll::hit(PhysicsWorld& physics, const dvec3& point, const vec3& impulse, float stagger) {
    if (!m_created) return;
    u32 best = 0;
    double bestD = 1e30;
    for (u32 i = 0; i < kRagdollBones; ++i) {
        double d = glm::length(physics.transform(m_parts[i].body).position - point);
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    physics.applyImpulse(m_parts[best].body, impulse, point);
    m_strength = std::max(0.0f, m_strength - stagger);
}

dvec3 ActiveRagdoll::position(const PhysicsWorld& physics) const {
    return m_created ? physics.interpolated(m_parts[0].body).position : dvec3(0.0);
}

void ActiveRagdoll::draw(Renderer& renderer, const PhysicsWorld& physics) const {
    if (!m_created) return;
    for (u32 i = 0; i < kRagdollBones; ++i) {
        const Part& p = m_parts[i];
        RigidTransform t = physics.interpolated(p.body);
        vec3 axis = t.rotation * vec3(0, p.halfHeight, 0);
        vec4 color = m_color;
        if (m_useBoneColors) color = m_boneColors[i];
        else if (i == u32(RagdollBone::Head)) color = vec4(0.85f, 0.7f, 0.55f, 0.5f);
        else if (i >= u32(RagdollBone::ThighL)) color = vec4(m_color.r * 0.3f, m_color.g * 0.35f, m_color.b * 0.6f + 0.15f, 0.8f);
        // color mas apagado cuanto menos fuerza (feedback visual del estado del ragdoll)
        color = vec4(glm::mix(vec3(color) * 0.45f, vec3(color), m_strength), color.a);
        renderer.drawCapsule(t.position - dvec3(axis), t.position + dvec3(axis), p.radius, color, m_emissive);
    }
}
} // namespace hz
