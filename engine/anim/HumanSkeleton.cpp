#include "HumanSkeleton.h"

namespace hz {

namespace {
struct RawBone {
    vec3 start, end;
    float radius;
    int parent;
    float coneDeg, twistDeg;
    float strength;
};
// Esqueleto de ~1.8 m. Los brazos cuelgan casi verticales para que el eje X de todas las
// articulaciones coincida con el eje "derecha" del personaje (flexion = rotacion en X).
const RawBone kRaw[kHumanBones] = {
    /* Pelvis    */ {{0.0f, 0.93f, 0.0f}, {0.0f, 1.10f, 0.0f}, 0.13f, -1, 0, 0, 1.0f},
    /* Torso     */ {{0.0f, 1.10f, 0.0f}, {0.0f, 1.44f, 0.0f}, 0.14f, 0, 35, 40, 1.0f},
    /* Head      */ {{0.0f, 1.50f, 0.0f}, {0.0f, 1.72f, 0.0f}, 0.11f, 1, 40, 50, 0.7f},
    /* UpperArmL */ {{-0.22f, 1.42f, 0.0f}, {-0.26f, 1.12f, 0.0f}, 0.055f, 1, 150, 60, 0.6f},
    /* ForeArmL  */ {{-0.26f, 1.12f, 0.0f}, {-0.28f, 0.84f, 0.0f}, 0.05f, 3, 120, 10, 0.5f},
    /* UpperArmR */ {{0.22f, 1.42f, 0.0f}, {0.26f, 1.12f, 0.0f}, 0.055f, 1, 150, 60, 0.6f},
    /* ForeArmR  */ {{0.26f, 1.12f, 0.0f}, {0.28f, 0.84f, 0.0f}, 0.05f, 5, 120, 10, 0.5f},
    /* ThighL    */ {{-0.10f, 0.93f, 0.0f}, {-0.10f, 0.51f, 0.0f}, 0.075f, 0, 70, 25, 1.0f},
    /* ShinL     */ {{-0.10f, 0.51f, 0.0f}, {-0.10f, 0.10f, 0.0f}, 0.06f, 7, 75, 5, 1.0f},
    /* FootL     */ {{-0.10f, 0.06f, 0.06f}, {-0.10f, 0.06f, -0.16f}, 0.05f, 8, 30, 10, 0.8f},
    /* ThighR    */ {{0.10f, 0.93f, 0.0f}, {0.10f, 0.51f, 0.0f}, 0.075f, 0, 70, 25, 1.0f},
    /* ShinR     */ {{0.10f, 0.51f, 0.0f}, {0.10f, 0.10f, 0.0f}, 0.06f, 10, 75, 5, 1.0f},
    /* FootR     */ {{0.10f, 0.06f, 0.06f}, {0.10f, 0.06f, -0.16f}, 0.05f, 11, 30, 10, 0.8f},
};

quat jointFrameFor(const vec3& boneDir) {
    vec3 z = glm::normalize(boneDir);
    vec3 hint(1, 0, 0);
    if (std::abs(glm::dot(hint, z)) > 0.95f) hint = vec3(0, 0, 1);
    vec3 x = glm::normalize(hint - z * glm::dot(hint, z));
    vec3 y = glm::cross(z, x);
    return glm::normalize(glm::quat_cast(mat3(x, y, z)));
}

quat restFromDir(const vec3& dir) {
    vec3 d = glm::normalize(dir);
    if (glm::dot(d, vec3(0, 1, 0)) < -0.999f) return glm::angleAxis(kPi, vec3(1, 0, 0));
    return glm::rotation(vec3(0, 1, 0), d);
}

struct Table {
    HumanBoneDef bones[kHumanBones];
    Table() {
        for (u32 i = 0; i < kHumanBones; ++i) {
            const RawBone& r = kRaw[i];
            HumanBoneDef& b = bones[i];
            b.start = r.start;
            b.end = r.end;
            b.radius = r.radius;
            b.parent = r.parent;
            b.coneDeg = r.coneDeg;
            b.twistDeg = r.twistDeg;
            b.strength = r.strength;
            b.length = glm::length(r.end - r.start);
            b.halfHeight = std::max(b.length * 0.5f - b.radius * 0.6f, 0.02f);
            b.center = (r.start + r.end) * 0.5f;
            // los pies se articulan en el tobillo (no en el talon) para que giren de forma natural
            b.anchor = (i == u32(HumanBone::FootL) || i == u32(HumanBone::FootR)) ? vec3(r.start.x, 0.10f, 0.0f) : r.start;
            b.bodyRest = restFromDir(r.end - r.start);
            b.jointFrame = jointFrameFor(r.end - r.start);
        }
    }
};
const Table& table() {
    static const Table t;
    return t;
}

quat shortSlerp(const quat& a, quat b, float t) {
    if (glm::dot(a, b) < 0.0f) b = -b;
    return glm::normalize(glm::slerp(a, b, t));
}
} // namespace

const HumanBoneDef& humanBone(u32 index) { return table().bones[index]; }

HumanPose blendPoses(const HumanPose& a, const HumanPose& b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    HumanPose r;
    for (u32 i = 0; i < kHumanBones; ++i) r.joints[i] = shortSlerp(a.joints[i], b.joints[i], t);
    r.pelvisOffset = glm::mix(a.pelvisOffset, b.pelvisOffset, t);
    r.pelvisRotation = shortSlerp(a.pelvisRotation, b.pelvisRotation, t);
    return r;
}

HumanPose blendPosesMasked(const HumanPose& a, const HumanPose& b, float t, const std::array<float, kHumanBones>& mask) {
    HumanPose r;
    for (u32 i = 0; i < kHumanBones; ++i) r.joints[i] = shortSlerp(a.joints[i], b.joints[i], glm::clamp(t * mask[i], 0.0f, 1.0f));
    const float tp = glm::clamp(t * mask[0], 0.0f, 1.0f);
    r.pelvisOffset = glm::mix(a.pelvisOffset, b.pelvisOffset, tp);
    r.pelvisRotation = shortSlerp(a.pelvisRotation, b.pelvisRotation, tp);
    return r;
}

void solveSkeleton(const HumanPose& pose, const dvec3& root, float heading, SkeletonWorld& out, float scale) {
    const Table& T = table();
    const quat headingQ = glm::angleAxis(heading, vec3(0, 1, 0));
    // delta = rotacion que lleva el hueso de su reposo (espacio del personaje) al mundo
    std::array<quat, kHumanBones> delta;
    {
        const HumanBoneDef& p = T.bones[0];
        delta[0] = glm::normalize(headingQ * pose.pelvisRotation);
        out[0].position = root + dvec3(headingQ * ((p.center + pose.pelvisOffset) * scale));
        out[0].rotation = glm::normalize(delta[0] * p.bodyRest);
    }
    for (u32 i = 1; i < kHumanBones; ++i) {
        const HumanBoneDef& b = T.bones[i];
        const HumanBoneDef& p = T.bones[b.parent];
        const quat& pd = delta[b.parent];
        delta[i] = glm::normalize(pd * b.jointFrame * pose.joints[i] * glm::inverse(b.jointFrame));
        const dvec3 anchor = out[b.parent].position + dvec3(pd * ((b.anchor - p.center) * scale));
        out[i].position = anchor + dvec3(delta[i] * ((b.center - b.anchor) * scale));
        out[i].rotation = glm::normalize(delta[i] * b.bodyRest);
    }
}

void poseFromSkeleton(const SkeletonWorld& bones, double groundY, HumanPose& pose, dvec3& root, float& heading, float scale) {
    const Table& T = table();
    std::array<quat, kHumanBones> delta;
    for (u32 i = 0; i < kHumanBones; ++i) delta[i] = glm::normalize(bones[i].rotation * glm::inverse(T.bones[i].bodyRest));
    // Rumbo: hacia donde mira la pelvis; si esta tumbada, hacia donde apunta la cabeza
    vec3 fwd = delta[0] * vec3(0, 0, -1);
    vec3 up = delta[0] * vec3(0, 1, 0);
    vec3 dir = std::abs(fwd.y) < 0.7f ? fwd : (up.y < 0.0f ? -up : up);
    if (std::abs(fwd.y) >= 0.7f && fwd.y > 0.0f) dir = -dir;  // boca arriba: los pies apuntan "delante"
    heading = (dir.x * dir.x + dir.z * dir.z) > 1e-6f ? std::atan2(-dir.x, -dir.z) : 0.0f;
    const quat headingQ = glm::angleAxis(heading, vec3(0, 1, 0));
    const quat invH = glm::inverse(headingQ);
    root = dvec3(bones[0].position.x, groundY, bones[0].position.z);
    pose.pelvisRotation = glm::normalize(invH * delta[0]);
    pose.pelvisOffset = invH * vec3((bones[0].position - root) / double(scale)) - T.bones[0].center;
    pose.joints[0] = quat(1, 0, 0, 0);
    for (u32 i = 1; i < kHumanBones; ++i) {
        const HumanBoneDef& b = T.bones[i];
        pose.joints[i] = glm::normalize(glm::inverse(b.jointFrame) * glm::inverse(delta[b.parent]) * delta[i] * b.jointFrame);
    }
}

dvec3 boneEndPoint(const SkeletonWorld& s, HumanBone b, float scale) {
    const HumanBoneDef& d = humanBone(b);
    return s[u32(b)].position + dvec3(s[u32(b)].rotation * vec3(0.0f, (d.halfHeight + d.radius * 0.6f) * scale, 0.0f));
}

void boneSegment(const SkeletonWorld& s, HumanBone b, dvec3& a, dvec3& e, float& radius, float scale) {
    const HumanBoneDef& d = humanBone(b);
    vec3 axis = s[u32(b)].rotation * vec3(0.0f, d.halfHeight * scale, 0.0f);
    a = s[u32(b)].position - dvec3(axis);
    e = s[u32(b)].position + dvec3(axis);
    radius = d.radius * scale;
}
} // namespace hz
