#include "game/Script.hpp"

#include <cstring>
#include <utility>

namespace jddvd::game {

bool ScriptEntity::handle(const ScriptMessage& m, Script& s) {
    if (dead_) return true;
    switch (m.type) {
    case msg::kReset:
        onReset(s);
        enabled_ = false;
        return true;
    case msg::kEnable:
        if (!enabled_) {
            onEnable(s);
            enabled_ = true;
        }
        return true;
    case msg::kDisable:
        if (enabled_) {
            onDisable(s);
            enabled_ = false;
        }
        return true;
    case msg::kTrigger:
        if (enabled_) onTrigger(s);
        return true;
    case msg::kTrigger2:
        if (enabled_) onTrigger2(s);
        return true;
    default: return false;
    }
}

void MusicCue::onTrigger(Script& s) {
    ScriptMessage m;
    m.type = msg::kMusic;
    m.target = kMusicSystemTarget;
    m.sender = id();
    m.payload.resize(8);
    std::memcpy(m.payload.data(), &fade_, 4);
    m.payload[4] = static_cast<std::byte>(track_ & 0xFF);
    m.payload[5] = static_cast<std::byte>(loop_ ? 1 : 0);
    s.post(std::move(m));
}

void Script::setStore(const asura::StoredMessages& sm) {
    // The chunk's second word is the store index (FUN_00436050 reads it
    // and refuses anything above 1).
    if (sm.flag > 1) return;
    stores_[sm.flag] = sm.lists;
}

void Script::clear() {
    for (auto& s : stores_) s.clear();
    entities_.clear();
    delivered_ = 0;
    depth_ = 0;
}

ScriptEntity* Script::add(std::unique_ptr<ScriptEntity> e) {
    auto* p = e.get();
    entities_[e->id()] = std::move(e);
    return p;
}

ScriptEntity* Script::find(std::uint32_t id) const {
    const auto it = entities_.find(id);
    return it == entities_.end() ? nullptr : it->second.get();
}

void Script::sendList(std::uint16_t listId, std::uint32_t sender) {
    if (listId == kNoList) return;
    if (traceList) traceList(listId, sender);
    for (std::size_t s = 0; s < 2; ++s) {
        const auto& r = ranges_[s];
        if (listId < r.low || listId > r.high) continue;
        const std::size_t local = listId - r.low;
        if (local >= stores_[s].size()) return;
        // Copy: a message can change the script (an entity killed).
        const auto list = stores_[s][local];
        for (const auto& m : list) post({m.id, m.target, sender, m.payload});
        return;
    }
}

void Script::post(ScriptMessage m) {
    // Lists that trigger each other in a loop would recurse for ever; the
    // original has no guard (ours: give up 64 deep).
    if (depth_ >= 64) return;
    ++depth_;
    ++delivered_;
    if (trace) trace(m);
    if (auto* e = find(m.target); e && e->handle(m, *this)) {
    } else if (other) {
        other(m);
    }
    --depth_;
}

void Script::step(float dt) {
    // Collect first: an update can kill entities.
    std::vector<ScriptEntity*> live;
    live.reserve(entities_.size());
    for (auto& [id, e] : entities_)
        if (!e->dead()) live.push_back(e.get());
    for (auto* e : live)
        if (!e->dead()) e->update(*this, dt);
}

bool TriggerEntity::handle(const ScriptMessage& m, Script& s) {
    if (dead()) return true;
    if (m.type == 0xE) {
        rearm();
        setEnabled(true);
        return true;
    }
    return ScriptEntity::handle(m, s);
}

void TriggerEntity::update(Script& s, float dt) {
    if (dead() || !enabled()) return;
    if (condition1(s, dt)) onTrigger(s);
    else if (condition2(s, dt)) onTrigger2(s);
}

void TriggerEntity::onEnable(Script& s) {
    setEnabled(true);
    s.sendList(lists_[0], id());
    rearm();
}

void TriggerEntity::onDisable(Script& s) {
    setEnabled(false);
    s.sendList(lists_[1], id());
}

void TriggerEntity::onTrigger(Script& s) { s.sendList(lists_[2], id()); }
void TriggerEntity::onTrigger2(Script& s) { s.sendList(lists_[4], id()); }

void TriggerEntity::onReset(Script& s) {
    s.sendList(lists_[3], id());
    setDead(true);
}

bool TimerEntity::condition1(Script&, float dt) {
    if (fired_) return false;
    remaining_ -= dt;
    if (remaining_ > 0) return false;
    fired_ = true;
    return true;
}

void CounterEntity::onTrigger(Script& s) {
    if (current_ <= 0) return;
    if (--current_ == 0) TriggerEntity::onTrigger(s);
}

bool VolumeEntity::condition1(Script& s, float) {
    if (inside_ || !s.volumeTest || !s.volumeTest(record_)) return false;
    inside_ = true;
    if (s.traceVolume) s.traceVolume(id(), true);
    return true;
}

bool VolumeEntity::condition2(Script& s, float) {
    if (!inside_ || (s.volumeTest && s.volumeTest(record_))) return false;
    inside_ = false;
    if (s.traceVolume) s.traceVolume(id(), false);
    return true;
}

bool FollowerZoneEntity::condition1(Script& s, float) { return s.followerTest && s.followerTest(record_); }

void RelayEntity::onTrigger(Script& s) {
    if (!(flags_ & 1)) {
        for (auto& e : entries_) {
            if (!e.enabled) continue;
            if (flags_ & 2) e.enabled = false;
            s.sendList(e.list, id());
        }
        return;
    }
    std::uint64_t total = 0;
    for (const auto& e : entries_)
        if (e.enabled) total += e.weight;
    if (total == 0) return;
    auto pick = std::uniform_int_distribution<std::uint64_t>(0, total - 1)(s.random());
    for (auto& e : entries_) {
        if (!e.enabled) continue;
        if (pick < e.weight) {
            if (flags_ & 2) e.enabled = false;
            s.sendList(e.list, id());
            return;
        }
        pick -= e.weight;
    }
}

void AmbientSwitchEntity::onEnable(Script& s) {
    if (s.ambient) s.ambient(ambient_, true);
}

void AmbientSwitchEntity::onDisable(Script& s) {
    if (s.ambient) s.ambient(ambient_, false);
}

std::unique_ptr<ScriptEntity> makeLogicEntity(const asura::LogicRecord& r) {
    switch (r.type) {
    case asura::logic::kTimer: return std::make_unique<TimerEntity>(r);
    case asura::logic::kCounter: return std::make_unique<CounterEntity>(r);
    case asura::logic::kVolume: return std::make_unique<VolumeEntity>(r);
    case asura::logic::kFollowerZone: return std::make_unique<FollowerZoneEntity>(r);
    case asura::logic::kText: return std::make_unique<TextEntity>(r);
    case asura::logic::kRelay: return std::make_unique<RelayEntity>(r);
    case asura::logic::kAmbientSwitch: return std::make_unique<AmbientSwitchEntity>(r);
    default: return nullptr;
    }
}

} // namespace jddvd::game
