#pragma once
// Posing a character: the skeleton's bind pose, a pose sampled from an
// animation (HCAN), and linear blend skinning of the mesh's vertices
// (each vertex weighted to up to four bones, asura::MeshVertex).
//
// All in the data's own space (y down); the caller converts to engine space.
// A vertex is moved by each of its bones from where that bone sits in the
// bind pose to where it sits in the animated pose, and the results are
// blended by weight.

#include "formats/asura/Animation.hpp"
#include "formats/asura/Mesh.hpp"
#include "formats/asura/Skeleton.hpp"

#include <vector>

namespace jddvd::game {

using asura::Quat;
using asura::Vec3;

// Model-space rotation and position of every bone.
struct Pose {
    std::vector<Quat> rot;
    std::vector<Vec3> pos;
};

[[nodiscard]] Quat quatMul(const Quat& a, const Quat& b);
[[nodiscard]] Vec3 quatRotate(const Quat& q, const Vec3& v);
[[nodiscard]] Quat quatConjugate(const Quat& q);

// The rest pose the skeleton stores.
[[nodiscard]] Pose bindPose(const asura::Skeleton& skeleton);

// The pose at `seconds` (wrapped when `loop`, else held at the end). Bones
// without keys keep their rest values. The animation must have one track
// per bone; otherwise the bind pose is returned.
[[nodiscard]] Pose animationPose(const asura::Skeleton& skeleton, const asura::Animation& animation, float seconds, bool loop);

// Skins `vertices` from `bind` to `pose`. Bone slots with a weight <= 0 or a
// bone index outside the skeleton are skipped; a vertex with no usable slot
// stays where it is.
void skin(const std::vector<asura::MeshVertex>& vertices, const Pose& bind, const Pose& pose, std::vector<Vec3>& out);

// Opens the mouth: turns the skeleton's "jaw" bone (every PCChars skeleton
// has one, bone 8, with no children) by `radians` about the line between
// the clavicles, the way that moves the vertices it carries down (y down in
// data space). Nothing without a jaw bone. Ours: what the original does
// with the jaw during speech is not traced.
void openJaw(const asura::Skeleton& skeleton, const std::vector<asura::MeshVertex>& vertices, Pose& pose, float radians);

// Turns the upper body by `radians` about the vertical: the angle is shared
// evenly between "Bip01 Spine", "Spine1", "Spine2", "Neck" and "Head"
// (those the skeleton has), each turning itself and every bone under it,
// so the hips and legs stay put. Positive turns the way a positive actor
// yaw does. Nothing when none of those bones exist. Ours: the original's
// look-at code is not in the export; the user's comparison shows NPCs
// turning only the top half of the body towards Dredd while they talk.
void turnUpperBody(const asura::Skeleton& skeleton, Pose& pose, float radians);

} // namespace jddvd::game

