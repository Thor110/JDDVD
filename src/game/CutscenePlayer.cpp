#include "game/CutscenePlayer.hpp"

#include "game/Skinning.hpp"

#include <algorithm>
#include <cmath>

namespace jddvd::game {

namespace {

using asura::Quat;
using asura::Vec3;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 mul(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float length(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
Vec3 lerp(const Vec3& a, const Vec3& b, float u) { return add(a, mul(sub(b, a), u)); }

// The track's points with a phantom before the first key and after the last.
Vec3 point(const asura::CutsceneTrack& t, long k) {
    const auto n = static_cast<long>(t.positions.size());
    const auto& P = t.positions;
    if (k >= 0 && k < n) return P[static_cast<std::size_t>(k)];
    const bool closed = (t.flags & 0x20) && n >= 3;
    if (k < 0) return closed ? P[static_cast<std::size_t>(n - 2)] : sub(mul(P[0], 2), P[1]);
    return closed ? P[1] : sub(mul(P[static_cast<std::size_t>(n - 1)], 2), P[static_cast<std::size_t>(n - 2)]);
}

// The direction the track's own key rotation faces, or a look along `d`.
Quat orient(const asura::CutsceneTrack& t, const Quat& key, Vec3 d) {
    if (t.flags & 2) return key;
    if (!(t.flags & 8)) d[1] = 0;
    if (std::fabs(d[0]) < 1e-9f && std::fabs(d[2]) < 1e-9f && (!(t.flags & 8) || std::fabs(d[1]) < 1e-9f)) d = {1, 0, 0};
    return lookRotation(d);
}

} // namespace

Vec3 forwardOf(const Quat& q) { return quatRotate(q, {0, 0, 1}); }

Quat lookRotation(const Vec3& forward) {
    const float fl = length(forward);
    if (fl < 1e-9f) return {0, 0, 0, 1};
    const Vec3 f = mul(forward, 1 / fl);
    Vec3 x{f[2], 0, -f[0]}; // +y cross forward
    const float xl = length(x);
    x = xl < 1e-6f ? Vec3{1, 0, 0} : mul(x, 1 / xl);
    const Vec3 y{f[1] * x[2] - f[2] * x[1], f[2] * x[0] - f[0] * x[2], f[0] * x[1] - f[1] * x[0]};
    // Matrix with columns x, y, f to a quaternion.
    const float m00 = x[0], m10 = x[1], m20 = x[2], m01 = y[0], m11 = y[1], m21 = y[2], m02 = f[0], m12 = f[1], m22 = f[2];
    const float trace = m00 + m11 + m22;
    Quat q;
    if (trace > 0) {
        const float s = std::sqrt(trace + 1) * 2;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const float s = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s};
    }
    return q;
}

Quat slerp(const Quat& a, Quat b, float u) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) { d = -d; for (auto& v : b) v = -v; }
    float wa = 1 - u, wb = u;
    if (d < 0.9995f) {
        const float th = std::acos(std::min(1.0f, d)), s = std::sin(th);
        wa = std::sin((1 - u) * th) / s;
        wb = std::sin(u * th) / s;
    }
    Quat q{a[0] * wa + b[0] * wb, a[1] * wa + b[1] * wb, a[2] * wa + b[2] * wb, a[3] * wa + b[3] * wb};
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l > 0) for (auto& v : q) v /= l;
    return q;
}

CutscenePose evaluateTrack(const asura::CutsceneTrack& t, float time) {
    CutscenePose out;
    const auto n = t.positions.size();
    if (n == 0) return out;
    if (n == 1 || t.times.size() < n) {
        out.position = t.positions[0];
        out.rotation = orient(t, t.rotations.empty() ? Quat{0, 0, 0, 1} : t.rotations[0], forwardOf(t.rotations.empty() ? Quat{0, 0, 0, 1} : t.rotations[0]));
        return out;
    }
    const float tc = std::clamp(time, t.times.front(), t.times.back());
    std::size_t i = 0;
    while (i + 2 < n && tc > t.times[i + 1]) ++i;
    const float start = t.times[i] + (i < t.holds.size() ? t.holds[i] : 0.0f);
    const float span = t.times[i + 1] - start;
    const float u = (span > 0 && tc > start) ? std::min(1.0f, (tc - start) / span) : 0.0f;
    const auto k = static_cast<long>(i);
    const Vec3 p0 = point(t, k - 1), p1 = point(t, k), p2 = point(t, k + 1), p3 = point(t, k + 2);
    Vec3 d;
    if (i < t.keyFlags.size() && (t.keyFlags[i] & 1)) {
        out.position = lerp(p1, p2, u);
        d = sub(p2, p1);
    } else {
        // Uniform Catmull-Rom: p1 + 0.5 (a u + b u^2 + c u^3).
        const Vec3 a = sub(p2, p0);
        const Vec3 b = add(sub(mul(p0, 2), mul(p1, 5)), sub(mul(p2, 4), p3));
        const Vec3 c = add(sub(mul(p1, 3), p0), sub(p3, mul(p2, 3)));
        out.position = add(p1, mul(add(add(mul(a, u), mul(b, u * u)), mul(c, u * u * u)), 0.5f));
        d = mul(add(add(a, mul(b, 2 * u)), mul(c, 3 * u * u)), 0.5f);
    }
    const Quat key = i + 1 < t.rotations.size() ? slerp(t.rotations[i], t.rotations[i + 1], u) : Quat{0, 0, 0, 1};
    out.rotation = orient(t, key, d);
    return out;
}

CutscenePlayer::CutscenePlayer(const asura::Cutscene& cutscene) : s_(&cutscene) {
    actors_.resize(cutscene.actors.size());
    fired_.assign(cutscene.events.size(), false);
}

void CutscenePlayer::resetActors() {
    for (std::size_t i = 0; i < actors_.size(); ++i) {
        const auto& a = s_->actors[i];
        auto& st = actors_[i];
        st = {};
        st.clip = a.animIndex;
        st.loopClip = (a.animFlags & 1) != 0;
        st.posed = !a.tracks.empty();
    }
}

void CutscenePlayer::play(float at) {
    playing_ = true;
    time_ = at;
    fov_ = fovFrom_ = fovTo_ = s_->fov;
    fovBlend_ = fovElapsed_ = 0;
    fired_.assign(s_->events.size(), false);
    length_ = s_->length;
    if (s_->flags & 1) {
        length_ = 0;
        for (const auto& a : s_->actors) {
            if (a.tracks.empty()) continue;
            const auto& t = a.tracks.back();
            length_ = std::max(length_, t.times.back() + (t.holds.empty() ? 0.0f : t.holds.back()));
        }
    }
    resetActors();
    poseActors();
}

void CutscenePlayer::poseActors() {
    for (std::size_t i = 0; i < actors_.size(); ++i) {
        const auto& tracks = s_->actors[i].tracks;
        auto& st = actors_[i];
        if (tracks.empty()) continue;
        while (st.track + 1 < tracks.size() && time_ >= tracks[st.track + 1].times.front()) ++st.track;
        const auto& cur = tracks[st.track];
        st.pose = evaluateTrack(cur, time_);
        // Flag 1: from the end of this track, ease into the next one's start.
        if ((cur.flags & 1) && st.track + 1 < tracks.size()) {
            const float end = cur.times.back(), next = tracks[st.track + 1].times.front();
            if (time_ > end && time_ < next && next > end) {
                const auto to = evaluateTrack(tracks[st.track + 1], next);
                const float u = (time_ - end) / (next - end);
                st.pose.position = lerp(st.pose.position, to.position, u);
                st.pose.rotation = slerp(st.pose.rotation, to.rotation, u);
            }
        }
    }
}

Pose blendPose(const Pose& a, const Pose& b, float w) {
    Pose out = b;
    w = std::clamp(w, 0.0f, 1.0f);
    for (std::size_t i = 0; i < out.rot.size() && i < a.rot.size(); ++i) out.rot[i] = slerp(a.rot[i], b.rot[i], w);
    for (std::size_t i = 0; i < out.pos.size() && i < a.pos.size(); ++i)
        for (std::size_t k = 0; k < 3; ++k) out.pos[i][k] = a.pos[i][k] + (b.pos[i][k] - a.pos[i][k]) * w;
    return out;
}

std::vector<const asura::CutsceneEvent*> CutscenePlayer::skip() {
    if (!playing_) return {};
    if (length_ <= 0 || (s_->flags & 2)) {
        playing_ = false;
        return {};
    }
    return step(std::max(0.0f, length_ + 1.0f - time_));
}

bool CutscenePlayer::hasCamera() const {
    for (const auto& a : s_->actors)
        if (a.type == asura::CutsceneActor::Camera) return true;
    return false;
}

std::vector<const asura::CutsceneEvent*> CutscenePlayer::step(float dt) {
    std::vector<const asura::CutsceneEvent*> out;
    if (!playing_) return out;
    // A cutscene that reached its length stops on the next frame.
    if (length_ > 0 && time_ >= length_ && !(s_->flags & 2)) {
        playing_ = false;
        return out;
    }
    time_ += dt;
    if (length_ > 0 && time_ >= length_) {
        if (s_->flags & 2) {
            const float wrapped = std::fmod(time_, length_);
            play(0);
            time_ = wrapped;
        } else {
            time_ = length_;
        }
    }
    poseActors();
    if (fovBlend_ > 0) {
        fovElapsed_ = std::min(fovBlend_, fovElapsed_ + dt);
        fov_ = fovFrom_ + (fovTo_ - fovFrom_) * (fovElapsed_ / fovBlend_);
    }
    for (std::size_t e = 0; e < s_->events.size(); ++e) {
        const auto& ev = s_->events[e];
        if (fired_[e] || time_ < ev.time) continue;
        fired_[e] = true;
        out.push_back(&ev);
        if (ev.type == 2 && ev.fovDegrees > 0) {
            fovFrom_ = fov_;
            fovTo_ = ev.fovDegrees * 3.14159265f / 180.0f;
            fovBlend_ = std::max(0.0f, ev.fovBlend);
            fovElapsed_ = 0;
            if (fovBlend_ <= 0) fov_ = fovTo_;
        }
        if (ev.type == 0 || ev.type == 3) {
            for (std::size_t i = 0; i < actors_.size(); ++i)
                if (&s_->actors[i] == s_->actor(ev.actor)) {
                    actors_[i].prevClip = actors_[i].clip;
                    actors_[i].prevLoop = actors_[i].loopClip;
                    actors_[i].prevStart = actors_[i].clipStart;
                    actors_[i].blend = std::max(0.0f, ev.blend);
                    actors_[i].clip = ev.animIndex;
                    actors_[i].loopClip = (ev.animFlags & 1) != 0;
                    actors_[i].clipStart = ev.time;
                }
        }
    }
    return out;
}

bool CutscenePlayer::camera(CutscenePose& out) const {
    const ActorState* cam = nullptr;
    const ActorState* target = nullptr;
    for (std::size_t i = 0; i < actors_.size(); ++i) {
        const auto type = s_->actors[i].type;
        if (type == asura::CutsceneActor::Camera && !cam && actors_[i].posed) cam = &actors_[i];
        if (type == asura::CutsceneActor::CameraTarget && !target && actors_[i].posed) target = &actors_[i];
    }
    if (!cam) return false;
    out = cam->pose;
    if (target) out.rotation = lookRotation(sub(target->pose.position, cam->pose.position));
    return true;
}

} // namespace jddvd::game
