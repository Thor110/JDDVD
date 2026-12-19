#pragma once
// Playing a cutscene (asura::Cutscene) as the original does
// (docs/SCRIPTING.md "Cutscenes"): a clock from 0, actors posed by their
// tracks, events fired once when the clock reaches them, a loop or a stop
// at the length. Everything here is in the data's space (y down); the
// caller converts.
//
// Tracks: a key holds the actor still for its hold time, then the segment
// to the next key is a uniform Catmull-Rom curve (mirrored phantom ends, or
// wrapped for a closed path) or a straight line when the key says so. The
// orientation is the slerp of the key rotations (track flag 2), else a look
// along the path with +y as up, kept level unless flag 8. Forward is +z.
// Ours: roll from the keys (flag 4) is not applied, and the tangent is the
// curve's derivative rather than the original's arc-length difference
// (the same direction).

#include "formats/asura/Cutscene.hpp"
#include "game/Skinning.hpp"

#include <cstdint>
#include <vector>

namespace jddvd::game {

struct CutscenePose {
    asura::Vec3 position{};
    asura::Quat rotation{0, 0, 0, 1}; // forward = rotation applied to (0, 0, 1)
};

// One track at time t (cutscene seconds).
[[nodiscard]] CutscenePose evaluateTrack(const asura::CutsceneTrack& track, float t);
// Rotation whose forward (+z) is `forward`, with +y as up.
[[nodiscard]] asura::Quat lookRotation(const asura::Vec3& forward);
[[nodiscard]] asura::Quat slerp(const asura::Quat& a, asura::Quat b, float u);
// Pose a blended toward pose b by w (0..1): positions lerped, rotations
// slerped, bone by bone (for clip switches with a blend time).
[[nodiscard]] Pose blendPose(const Pose& a, const Pose& b, float w);
[[nodiscard]] asura::Vec3 forwardOf(const asura::Quat& q);

class CutscenePlayer {
public:
    explicit CutscenePlayer(const asura::Cutscene& cutscene);

    struct ActorState {
        CutscenePose pose;
        std::int32_t clip = -1;   // index into the cutscene's animation tables
        bool loopClip = false;
        float clipStart = 0;      // cutscene time the clip started
        // The clip before the last switch, blended out over `blend` seconds
        // from clipStart (the event's blend time; -1 clip: none).
        std::int32_t prevClip = -1;
        bool prevLoop = false;
        float prevStart = 0, blend = 0;
        std::size_t track = 0;    // current track
        bool posed = false;       // has tracks
    };

    void play(float at = 0);
    void stop() { playing_ = false; }
    // Advances the clock; returns the events that fired.
    std::vector<const asura::CutsceneEvent*> step(float dt);
    // The original's skip (vtable +0x10): a cutscene with no length, or a
    // looping one, stops; any other runs on to its end (seeks to length +
    // 1 and ticks), so the events it had left fire now, and it stops on
    // the next step.
    std::vector<const asura::CutsceneEvent*> skip();
    [[nodiscard]] bool hasCamera() const;

    [[nodiscard]] bool playing() const { return playing_; }
    [[nodiscard]] float time() const { return time_; }
    [[nodiscard]] float length() const { return length_; }
    [[nodiscard]] const asura::Cutscene& cutscene() const { return *s_; }
    [[nodiscard]] const std::vector<ActorState>& actors() const { return actors_; }
    // The camera's pose when the cutscene has a camera actor.
    [[nodiscard]] bool camera(CutscenePose& out) const;
    // The camera's field of view now (full horizontal angle, radians): the
    // cutscene's own from play, changed by type 2 events over their blend
    // time (the blend's shape is ours: linear).
    [[nodiscard]] float fov() const { return fov_; }

private:
    void resetActors();
    void poseActors();
    const asura::Cutscene* s_;
    std::vector<ActorState> actors_;
    std::vector<bool> fired_;
    float time_ = 0, length_ = 0;
    float fov_ = 0, fovFrom_ = 0, fovTo_ = 0, fovBlend_ = 0, fovElapsed_ = 0;
    bool playing_ = false;
};

} // namespace jddvd::game
