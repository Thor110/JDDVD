#include "game/Skinning.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

namespace jddvd::game {

Quat quatMul(const Quat& a, const Quat& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

Vec3 quatRotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t{2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])};
    return {v[0] + q[3] * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + q[3] * t[1] + (u[2] * t[0] - u[0] * t[2]),
            v[2] + q[3] * t[2] + (u[0] * t[1] - u[1] * t[0])};
}

Quat quatConjugate(const Quat& q) { return {-q[0], -q[1], -q[2], q[3]}; }

namespace {

// Chains local transforms to model space (parents come before children;
// a bone whose parent is not earlier is a root).
Pose chain(const asura::Skeleton& sk, const std::vector<Quat>& localRot, const std::vector<Vec3>& localPos) {
    Pose p;
    const auto n = sk.bones.size();
    p.rot.resize(n);
    p.pos.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto parent = sk.bones[i].parent;
        if (i == 0 || parent >= i) {
            p.rot[i] = localRot[i];
            p.pos[i] = localPos[i];
            continue;
        }
        p.rot[i] = quatMul(p.rot[parent], localRot[i]);
        const auto off = quatRotate(p.rot[parent], localPos[i]);
        p.pos[i] = {p.pos[parent][0] + off[0], p.pos[parent][1] + off[1], p.pos[parent][2] + off[2]};
    }
    return p;
}

} // namespace

Pose bindPose(const asura::Skeleton& sk) {
    std::vector<Quat> r;
    std::vector<Vec3> t;
    for (const auto& b : sk.bones) {
        r.push_back(b.rot);
        t.push_back(b.pos);
    }
    return chain(sk, r, t);
}

Pose animationPose(const asura::Skeleton& sk, const asura::Animation& anim, float seconds, bool loop) {
    if (anim.tracks.size() != sk.bones.size() || !anim.hasKeys()) return bindPose(sk);
    float t = seconds;
    if (anim.duration > 0) t = loop ? std::fmod(std::max(0.0f, seconds), anim.duration) : std::clamp(seconds, 0.0f, anim.duration);
    std::vector<Quat> r;
    std::vector<Vec3> p;
    for (std::size_t i = 0; i < sk.bones.size(); ++i) {
        Quat q = sk.bones[i].rot;
        Vec3 v = sk.bones[i].pos;
        Quat sq;
        Vec3 sp;
        bool hasPos = false;
        if (anim.sample(i, t, sq, sp, hasPos)) {
            q = sq;
            if (hasPos) v = sp;
        }
        r.push_back(q);
        p.push_back(v);
    }
    return chain(sk, r, p);
}

void skin(const std::vector<asura::MeshVertex>& vertices, const Pose& bind, const Pose& pose, std::vector<Vec3>& out) {
    out.resize(vertices.size());
    const auto n = std::min(bind.rot.size(), pose.rot.size());
    // Per bone: the rotation taking bind to pose.
    std::vector<Quat> delta(n);
    for (std::size_t b = 0; b < n; ++b) delta[b] = quatMul(pose.rot[b], quatConjugate(bind.rot[b]));
    for (std::size_t k = 0; k < vertices.size(); ++k) {
        const auto& v = vertices[k];
        Vec3 sum{0, 0, 0};
        float total = 0;
        for (std::size_t s = 0; s < 4; ++s) {
            const float w = v.weights[s];
            const float bf = v.bones[s];
            if (!(w > 0) || !(bf >= 0)) continue;
            const auto b = static_cast<std::size_t>(bf + 0.5f);
            if (b >= n) continue;
            const Vec3 rel{v.pos[0] - bind.pos[b][0], v.pos[1] - bind.pos[b][1], v.pos[2] - bind.pos[b][2]};
            const auto moved = quatRotate(delta[b], rel);
            for (std::size_t i = 0; i < 3; ++i) sum[i] += w * (moved[i] + pose.pos[b][i]);
            total += w;
        }
        if (total > 1e-6f) out[k] = {sum[0] / total, sum[1] / total, sum[2] / total};
        else out[k] = v.pos;
    }
}

namespace {
int boneNamed(const asura::Skeleton& skeleton, std::string_view want) {
    for (std::size_t i = 0; i < skeleton.bones.size(); ++i) {
        const auto& n = skeleton.bones[i].name;
        if (n.size() != want.size()) continue;
        bool same = true;
        for (std::size_t k = 0; k < n.size() && same; ++k)
            same = std::tolower(static_cast<unsigned char>(n[k])) == std::tolower(static_cast<unsigned char>(want[k]));
        if (same) return static_cast<int>(i);
    }
    return -1;
}
} // namespace

void openJaw(const asura::Skeleton& skeleton, const std::vector<asura::MeshVertex>& vertices, Pose& pose, float radians) {
    const int jaw = boneNamed(skeleton, "jaw");
    const int left = boneNamed(skeleton, "Bip01 L Clavicle"), right = boneNamed(skeleton, "Bip01 R Clavicle");
    if (jaw < 0 || left < 0 || right < 0 || radians == 0) return;
    const auto j = static_cast<std::size_t>(jaw), l = static_cast<std::size_t>(left), r = static_cast<std::size_t>(right);
    if (j >= pose.rot.size() || l >= pose.pos.size() || r >= pose.pos.size()) return;
    Vec3 axis{pose.pos[r][0] - pose.pos[l][0], pose.pos[r][1] - pose.pos[l][1], pose.pos[r][2] - pose.pos[l][2]};
    const float len = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (len < 1e-6f) return;
    for (auto& a : axis) a /= len;
    // Which way is down for the chin: the centre of the jaw's vertices in
    // the bind pose, about the bone, turned a little each way.
    const Pose bind = bindPose(skeleton);
    Vec3 centre{};
    float weight = 0;
    for (const auto& v : vertices)
        for (std::size_t k = 0; k < 4; ++k)
            if (v.weights[k] > 0 && static_cast<std::size_t>(std::lround(v.bones[k])) == j) {
                for (std::size_t c = 0; c < 3; ++c) centre[c] += (v.pos[c] - bind.pos[j][c]) * v.weights[k];
                weight += v.weights[k];
            }
    float sign = 1;
    if (weight > 0) {
        for (auto& c : centre) c /= weight;
        const float h = std::sin(0.1f), w = std::cos(0.1f);
        const Quat q{axis[0] * h, axis[1] * h, axis[2] * h, w};
        if (quatRotate(q, centre)[1] < centre[1]) sign = -1; // moved up: turn the other way
    }
    const float h = std::sin(sign * radians / 2), w = std::cos(sign * radians / 2);
    pose.rot[j] = quatMul(Quat{axis[0] * h, axis[1] * h, axis[2] * h, w}, pose.rot[j]);
}

} // namespace jddvd::game
