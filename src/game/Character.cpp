#include "game/Character.hpp"
#include "game/WorldSpace.hpp"

#include "formats/asura/Collision.hpp"

#include <algorithm>
#include <cmath>

namespace jddvd::game {
namespace {

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 mul(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
Vec3 closestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return add(a, mul(ab, d1 / (d1 - d3)));
    const Vec3 cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return add(a, mul(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return add(b, mul(sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float denom = 1.0f / (va + vb + vc);
    return add(a, add(mul(ab, vb * denom), mul(ac, vc * denom)));
}

} // namespace

void CollisionWorld::clear() {
    tris_.clear();
    grid_.clear();
    stamp_.clear();
}

void CollisionWorld::addTriangle(const Vec3& a, const Vec3& b, const Vec3& c) {
    // Skip degenerate triangles: they have no normal to push along.
    if (length(cross(sub(b, a), sub(c, a))) < 1e-8f) return;
    tris_.push_back({a, b, c});
}

void CollisionWorld::addEmod(const asura::Emod& emod) {
    for (const auto& o : emod.objects) {
        const auto& v = o.mesh.vertices;
        for (const auto& t : o.mesh.triangles()) {
            if (t[0] >= v.size() || t[1] >= v.size() || t[2] >= v.size()) continue;
            auto at = [&](std::uint32_t i) { return world::fromData({v[i][0] + o.pivot[0], v[i][1] + o.pivot[1], v[i][2] + o.pivot[2]}); };
            addTriangle(at(t[0]), at(t[1]), at(t[2]));
        }
    }
}

std::uint64_t CollisionWorld::key(int x, int z) const {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) | static_cast<std::uint32_t>(z);
}

void CollisionWorld::build(float cellSize) {
    cell_ = cellSize;
    grid_.clear();
    for (std::uint32_t i = 0; i < tris_.size(); ++i) {
        const auto& t = tris_[i];
        const float x0 = std::min({t[0][0], t[1][0], t[2][0]}), x1 = std::max({t[0][0], t[1][0], t[2][0]});
        const float z0 = std::min({t[0][2], t[1][2], t[2][2]}), z1 = std::max({t[0][2], t[1][2], t[2][2]});
        for (int x = static_cast<int>(std::floor(x0 / cell_)); x <= static_cast<int>(std::floor(x1 / cell_)); ++x)
            for (int z = static_cast<int>(std::floor(z0 / cell_)); z <= static_cast<int>(std::floor(z1 / cell_)); ++z) grid_[key(x, z)].push_back(i);
    }
    stamp_.assign(tris_.size(), 0);
    queryId_ = 0;
}

void CollisionWorld::query(const Vec3& lo, const Vec3& hi, const std::function<void(std::size_t)>& fn) const {
    if (stamp_.size() != tris_.size()) stamp_.assign(tris_.size(), 0);
    if (++queryId_ == 0) { std::fill(stamp_.begin(), stamp_.end(), 0); queryId_ = 1; }
    for (int x = static_cast<int>(std::floor(lo[0] / cell_)); x <= static_cast<int>(std::floor(hi[0] / cell_)); ++x)
        for (int z = static_cast<int>(std::floor(lo[2] / cell_)); z <= static_cast<int>(std::floor(hi[2] / cell_)); ++z) {
            auto it = grid_.find(key(x, z));
            if (it == grid_.end()) continue;
            for (auto i : it->second) {
                if (stamp_[i] == queryId_) continue;
                stamp_[i] = queryId_;
                fn(i);
            }
        }
}

bool CollisionWorld::raycast(const Vec3& from, const Vec3& dir, float maxDist, float& hitDist, Vec3& hitNormal) const {
    const Vec3 to = add(from, mul(dir, maxDist));
    const Vec3 lo{std::min(from[0], to[0]), std::min(from[1], to[1]), std::min(from[2], to[2])};
    const Vec3 hi{std::max(from[0], to[0]), std::max(from[1], to[1]), std::max(from[2], to[2])};
    bool hit = false;
    hitDist = maxDist;
    query(lo, hi, [&](std::size_t i) {
        // Moller-Trumbore, both faces.
        const auto& t = tris_[i];
        const Vec3 e1 = sub(t[1], t[0]), e2 = sub(t[2], t[0]);
        const Vec3 p = cross(dir, e2);
        const float det = dot(e1, p);
        if (std::fabs(det) < 1e-9f) return;
        const float inv = 1.0f / det;
        const Vec3 s = sub(from, t[0]);
        const float u = dot(s, p) * inv;
        if (u < 0 || u > 1) return;
        const Vec3 q = cross(s, e1);
        const float v = dot(dir, q) * inv;
        if (v < 0 || u + v > 1) return;
        const float d = dot(e2, q) * inv;
        if (d < 0 || d >= hitDist) return;
        hitDist = d;
        Vec3 n = cross(e1, e2);
        const float len = length(n);
        n = mul(n, 1.0f / len);
        if (dot(n, dir) > 0) n = mul(n, -1.0f);
        hitNormal = n;
        hit = true;
    });
    return hit;
}

// Pushes the body (three spheres stacked from feet to head) out of every
// triangle it overlaps. A contact whose push direction points up steeply
// enough is floor.
void Character::collide(const CollisionWorld& world, bool& onFloor) {
    const float r = params.radius;
    for (int iteration = 0; iteration < 4; ++iteration) {
        bool moved = false;
        const float h0 = height();
        const float centres[3] = {r, h0 * 0.5f, h0 - r};
        for (float h : centres) {
            Vec3 c{position[0], position[1] + h, position[2]};
            world.query({c[0] - r, 0, c[2] - r}, {c[0] + r, 0, c[2] + r}, [&](std::size_t i) {
                const auto& t = world.triangle(i);
                if (std::min({t[0][1], t[1][1], t[2][1]}) > c[1] + r || std::max({t[0][1], t[1][1], t[2][1]}) < c[1] - r) return;
                const Vec3 q = closestOnTriangle(c, t[0], t[1], t[2]);
                const Vec3 d = sub(c, q);
                const float dist = length(d);
                if (dist >= r) return;
                Vec3 n;
                if (dist > 1e-6f) {
                    n = mul(d, 1.0f / dist);
                } else {
                    n = cross(sub(t[1], t[0]), sub(t[2], t[0]));
                    n = mul(n, 1.0f / length(n));
                    if (n[1] < 0) n = mul(n, -1.0f);
                }
                // Lower spheres only count as floor; the head sphere never does.
                const bool floor = n[1] > params.maxSlopeCos && h < h0 * 0.5f;
                Vec3 push = mul(n, r - dist);
                if (floor) push = {0, (r - dist) / n[1], 0}; // stand on slopes without sliding sideways
                position = add(position, push);
                c = add(c, push);
                // Remove the velocity going into the surface.
                const Vec3 pn = floor ? Vec3{0, 1, 0} : n;
                const float into = dot(velocity, pn);
                if (into < 0) velocity = sub(velocity, mul(pn, into));
                onFloor |= floor;
                moved = true;
            });
        }
        if (!moved) break;
    }
}

void Character::step(const CollisionWorld& world, MoveInput& input, float dt) {
    // Crouch: stand up again only where the full height fits.
    if (input.crouch) {
        crouched = true;
    } else if (crouched) {
        float d;
        Vec3 n;
        const Vec3 from{position[0], position[1] + params.crouchHeight - params.radius, position[2]};
        crouched = world.raycast(from, {0, 1, 0}, params.height - params.crouchHeight + 0.05f, d, n);
    }
    // Wanted walk velocity: forward at the run (or walk) speed, backwards and
    // sideways at the back speed, as the original splits them.
    const float scale = crouched ? params.crouchSpeedScale : 1.0f;
    const float fwdSpeed = (input.run ? params.runSpeed : params.walkSpeed) * scale;
    const float backSpeed = std::min(params.backSpeed, input.run ? params.backSpeed : params.walkSpeed) * scale;
    float f = std::clamp(input.forward, -1.0f, 1.0f), st = std::clamp(input.strafe, -1.0f, 1.0f);
    const float len = std::sqrt(f * f + st * st);
    if (len > 1) { f /= len; st /= len; }
    const float along = f * (f > 0 ? fwdSpeed : backSpeed), side = st * backSpeed;
    const float sy = std::sin(input.yaw), cy = std::cos(input.yaw);
    const Vec3 want{sy * along + cy * side, 0, cy * along - sy * side};
    // Towards it by at most the acceleration (less in the air), per axis.
    const float maxChange = params.acceleration * (grounded ? 1.0f : params.airControl) * dt;
    for (std::size_t k : {std::size_t{0}, std::size_t{2}})
        velocity[k] += std::clamp(want[k] - velocity[k], -maxChange, maxChange);

    jumpTimer = std::max(0.0f, jumpTimer - dt);
    if (input.jump && grounded && jumpTimer <= 0) {
        velocity[1] = std::max(velocity[1], 0.0f) + params.jumpSpeed;
        jumpTimer = params.jumpCooldown;
        grounded = false;
        ++jumps;
    }
    input.jump = false; // consumed: a press is used by exactly one step
    velocity[1] -= params.gravity * dt;

    // Move in sub-steps no longer than half the radius, so fast falls cannot tunnel.
    const float travel = length(mul(velocity, dt));
    const int sub = std::max(1, static_cast<int>(std::ceil(travel / (params.radius * 0.5f))));
    bool onFloor = false;
    for (int i = 0; i < sub; ++i) {
        position = add(position, mul(velocity, dt / static_cast<float>(sub)));
        collide(world, onFloor);
    }
    // Stay glued to the floor when walking down slopes and steps.
    if (!onFloor && grounded && velocity[1] <= 0) {
        float d;
        Vec3 n;
        const Vec3 from{position[0], position[1] + params.radius, position[2]};
        if (world.raycast(from, {0, -1, 0}, params.radius + 0.35f, d, n) && n[1] > params.maxSlopeCos) {
            position[1] = from[1] - d;
            velocity[1] = 0;
            onFloor = true;
        }
    }
    grounded = onFloor;
}

} // namespace jddvd::game
