#include "game/Objectives.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace jddvd::game {

using asura::ObjectiveNode;

void Objectives::load(const asura::ObjectiveList& list) {
    nodes_ = list.nodes;
    started_ = false;
}

ObjectiveNode* Objectives::find(std::uint32_t id) {
    for (auto& n : nodes_)
        if (n.id == id) return &n;
    return nullptr;
}

std::vector<const ObjectiveNode*> Objectives::listed() const {
    std::vector<const ObjectiveNode*> out;
    for (const auto& n : nodes_)
        if (n.active) out.push_back(&n);
    std::stable_sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->order < b->order; });
    return out;
}

void Objectives::status(std::uint32_t state, std::uint32_t& stringId, std::uint32_t& argb) {
    switch (state) {
    case objective::kFailed: stringId = 6; argb = 0xFFFF0000u; break;
    case objective::kComplete: stringId = 4; argb = 0xFF00FF00u; break;
    case objective::kInProgress: stringId = 5; argb = 0xFFFFFF00u; break;
    default: stringId = 1; argb = 0x00FFFFFFu; break;
    }
}

void Objectives::start() {
    if (started_) return;
    started_ = true;
    for (auto& n : listed()) {
        if (fx.hudText) fx.hudText(objective::kUpdated);
        if (fx.hudText) fx.hudText(n->title);
        note(std::format("objective {} (\"title\" {}) active at the start", n->id, n->title));
    }
}

// 0x55E4A0 for the HUD, then the outcome when the state changed.
void Objectives::changed(ObjectiveNode& n, std::uint32_t old, bool wasActive) {
    const bool stateChanged = n.state != old;
    const bool revealed = !wasActive && n.active;
    if (!stateChanged && !revealed) return;
    if (fx.hudText) {
        fx.hudText(n.state == objective::kComplete ? objective::kCompleteText
                   : n.state == objective::kFailed ? objective::kFailedText
                                                   : objective::kUpdated);
        if (n.state == objective::kComplete || n.state == objective::kFailed || revealed) fx.hudText(n.title);
    }
    note(std::format("objective {} (kind {}, title {}): state {} -> {}, {}", n.id, n.kind, n.title, old, n.state, n.active ? "active" : "hidden"));
    if (stateChanged) outcome(n);
}

void Objectives::outcome(ObjectiveNode& n) {
    if (++depth_ > 16) { --depth_; return; } // a loop of slots in bad data
    if (n.state == objective::kComplete && n.reward && fx.lawMeter) fx.lawMeter(static_cast<int>(n.reward));
    if (n.state == objective::kFailed && n.fatal) {
        note(std::format("objective {} failed and is fatal: mission failed", n.id));
        if (fx.missionFailed) fx.missionFailed();
    }
    const std::uint32_t when = n.state == objective::kComplete ? 1u : n.state == objective::kFailed ? 0u : 99u;
    const auto slots = n.slots; // the actions can change the node list
    for (const auto& s : slots) {
        if (s.when != when && s.when != 2) continue;
        switch (s.action) {
        case 1: activate(s.target); break;
        case 6:
            if (fx.send) fx.send(s.target, static_cast<std::uint16_t>(s.arg));
            break;
        case 8:
            note(std::format("objective {}: end of level", n.id));
            if (fx.levelComplete) fx.levelComplete();
            break;
        default: note(std::format("objective {}: action {} (target {}, arg {}) not known", n.id, s.action, s.target, s.arg)); break;
        }
    }
    --depth_;
}

void Objectives::activate(std::uint32_t id) {
    auto* n = find(id);
    if (!n) { note(std::format("objectives: activate {}: no such objective", id)); return; }
    const bool was = n->active;
    n->active = true;
    changed(*n, n->state, was);
}

void Objectives::setState(std::uint32_t id, std::uint32_t state) {
    auto* n = find(id);
    if (!n) { note(std::format("objectives: set {} to {}: no such objective", id, state)); return; }
    const auto old = n->state;
    n->state = state;
    changed(*n, old, n->active);
}

void Objectives::message(std::uint16_t type, std::uint32_t sender, std::span<const std::byte> payload) {
    auto word = [&](std::size_t i) {
        std::uint32_t v = 0;
        if (payload.size() >= (i + 1) * 4) std::memcpy(&v, payload.data() + i * 4, 4);
        return v;
    };
    switch (type) {
    case 5: {
        bool used = false;
        for (auto& n : nodes_) {
            if (n.kind != 4 || n.trigger != sender || !n.active || n.state != objective::kInProgress) continue;
            const auto old = n.state;
            n.state = objective::kComplete;
            used = true;
            changed(n, old, true);
        }
        if (!used) note(std::format("objectives: trigger from {} completes no active objective", sender));
        break;
    }
    case 0x8001: activate(word(0)); break;
    case 0x8002: setState(word(0), word(1)); break;
    default: break;
    }
}

void Objectives::step() {
    for (auto& n : nodes_) {
        if (!n.active || n.state != objective::kInProgress) continue;
        if (n.kind == 5 && fx.character && !n.entries.empty()) {
            std::uint32_t arrested = 0, possible = 0;
            for (auto& e : n.entries) {
                const int c = fx.character(e.entity);
                if (c == 1) { ++arrested; e.status = 1; }
                if (c != 0) ++possible;
            }
            const std::uint32_t minimum = n.own.size() > 2 ? std::max(1u, n.own[2]) : 1u;
            const auto old = n.state;
            n.progress = arrested;
            if (arrested >= n.entries.size()) n.state = objective::kComplete;
            else if (possible < minimum) n.state = objective::kFailed;
            if (n.state != old) changed(n, old, true);
        }
    }
}

} // namespace jddvd::game
