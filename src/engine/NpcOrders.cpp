// NPC order stacks and the props the level script takes away.
//
// Orders (docs/SCRIPTING.md 6a): every NPC's AI keeps a stack of orders
// (the list at +0x4AC); the top one is what it does. The level gives the
// starting stack in the character's AI block (formats/asura/CharacterAi),
// 0x8008 / 0x8009 push a "say a line" order (5), 0x8005 drops the top one
// when another lies under it. We run say orders only: the line plays with
// its subtitle once the order is on top, the NPC faces the player, and the
// order ends when the line has finished and c more seconds have passed
// (inferred: the order's update is not in the export). Other order types
// stay on the stack doing nothing (ours) until their layouts are traced.
//
// Props (ENTI type 7, docs/SCRIPTING.md 7b): their message handler 0x4B8E10
// kills on 0x8007 while their health is above 0 (the death itself is a
// virtual call not in the export); 2 goes to the base handler 0x451AF0,
// which sends the prop's event-3 lists and removes the object (0x440CC0).
// Both take the prop out of the view and the collision here; that a killed
// prop vanishes is inferred (SP_00's helmet does, in the original).
#include "engine/AssetBrowser.hpp"

#include "core/Log.hpp"
#include "formats/asura/Tannoy.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace jddvd {

void AssetBrowser::startingOrders(game::Actor& a) {
    a.orders.clear();
    const auto it = characterAi_.find(a.entityId);
    if (it == characterAi_.end()) {
        log::info("character {} ({}): no AI block found", a.entityId, a.templateName);
        return;
    }
    const auto& ai = it->second;
    std::string types;
    for (const auto& o : ai.orders) types += o.type == asura::kSayOrder ? std::format(" say({})", o.line) : std::format(" {}", o.type);
    log::info("character {} ({}): AI v{} at byte {}, {} orders{}{}", a.entityId, a.templateName, ai.version, ai.offset, ai.orderCount,
              ai.orders.empty() ? std::string() : ", bottom to top:" + types,
              ai.ordersComplete ? std::string() : std::format(" (stopped at order type {}: its layout is not traced yet)", ai.stoppedAt));
    // Only a stack read whole is used: otherwise its top is unknown.
    if (!ai.ordersComplete) return;
    for (const auto& o : ai.orders) {
        game::Actor::Order g;
        g.type = o.type;
        if (o.type == asura::kSayOrder) {
            g.line = o.line;
            g.a = o.a;
            g.b = o.b;
            g.c = std::isfinite(o.c) && o.c >= 0 ? o.c : 0.0f;
        }
        game::pushOrder(a, g);
    }
}

void AssetBrowser::stepOrders(float dt) {
    for (auto& a : actors_) {
        auto* o = game::currentOrder(a);
        if (!o || o->type != asura::kSayOrder || !a.alive()) {
            a.sayTime = 0;
            continue;
        }
        if (!o->started) {
            o->started = true;
            o->time = 0;
            o->voice = playSpeech(asura::kScriptedSpeechBase + o->line, nullptr, 0, 0);
            hudText(3, o->line, asura::textHash("scripted"));
            a.speech = o->line;
            log::info("character {}: says line {}", a.entityId, o->line);
        }
        o->time += dt;
        a.sayTime = 1.0f; // stand and face the player (game::Rules::step)
        const bool playing = o->voice >= 0 && mixer_ && mixer_->playing(o->voice);
        // Without a voice, give the line b seconds (its default is 5).
        const float spoken = o->voice >= 0 ? 0.0f : std::max(0.0f, o->b);
        if (!playing && o->time >= spoken + o->c) {
            a.orders.pop_back();
            a.sayTime = 0;
        }
    }
}

void AssetBrowser::rebuildCollision() {
    walkWorld_.clear();
    // Collide with exactly what is drawn: the loaded level triangles (Env =
    // EMOD + pivot on game data, report 5) and the props; a removed prop's
    // triangles have collapsed to a point and are skipped. Characters drawn
    // after them are not part of the level.
    const std::size_t n = levelTriangles_ ? std::min(levelTriangles_, triangles_.size()) : triangles_.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& t = triangles_[i];
        walkWorld_.addTriangle(positions_[t[0]], positions_[t[1]], positions_[t[2]]);
    }
    walkWorld_.build(4.0f);
}

bool AssetBrowser::propMessage(std::uint32_t id, std::uint16_t type) {
    const auto it = propRanges_.find(id);
    if (it == propRanges_.end()) return false;
    auto& p = it->second;
    if (p.removed || (type != 0x8007 && type != 2)) return true;
    if (type == 2)
        for (const auto& [ev, list] : p.events)
            if (ev == 3) script_.sendList(list, id);
    p.removed = true;
    if (p.vertexCount > 0 && p.firstVertex + p.vertexCount <= positions_.size()) {
        const auto at = positions_[p.firstVertex];
        for (std::uint32_t k = 0; k < p.vertexCount; ++k) positions_[p.firstVertex + k] = at;
    }
    if (walkWorld_.triangleCount() > 0) rebuildCollision();
    log::info("prop {}: message 0x{:X} -> {}", id, type, type == 2 ? "removed" : "destroyed, taken away");
    return true;
}

} // namespace jddvd
