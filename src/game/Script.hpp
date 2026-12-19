#pragma once
// Level scripting: stored message lists and the entities that send and
// receive them, as the original runs them.
//
// Stored lists (SMSG): a level has two stores (the SMSG chunk's first
// word after the list count picks one). Entities name a list by a u16 id in
// one number space; FUN_00443cd0 finds the store whose range holds the id
// (low ends at 0x5E577C, high ends at 0x5E5780 in the executable) and
// FUN_004439e0 sends every message of that list (id - the store's low end),
// in order, each with the list's target and the sending entity's id as
// sender. 0xFFFF is "no list".
//
// Entities (the base class 0x446AC0) keep an "enabled" bit, set from their
// record. The base message handler (0x446900) does, by message type:
//   2  reset: the entity's reset, then disabled
//   3  enable: if disabled, its enable step, then enabled
//   4  disable: if enabled, its disable step, then disabled
//   5  trigger: if enabled, its trigger step
//   10 if enabled, its second trigger step
// Other types go to the entity's own handler. An entity whose "dead" bit
// is set ignores everything.
//
// Delivery is immediate (FUN_0043fec0 in single player calls the target's
// handler at once, there is no queue), so a list that triggers an entity
// that sends another list runs that list before its own next message.
// Targets below 12 are routing modes, not entities (0: the game's handler;
// 8: the music player, used by the music cue); 1000 is player 1's
// controller. Every frame the game calls each entity's update.

#include "formats/asura/Chunks.hpp"
#include "formats/asura/Logic.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <vector>

namespace jddvd::game {

inline constexpr std::uint16_t kNoList = 0xFFFF;

struct ScriptMessage {
    std::uint16_t type = 0;
    std::uint32_t target = 0;
    std::uint32_t sender = 0;
    std::vector<std::byte> payload;
};

namespace msg {
inline constexpr std::uint16_t kReset = 2, kEnable = 3, kDisable = 4, kTrigger = 5, kTrigger2 = 10, kMusic = 0x35;
}

class Script;

class ScriptEntity {
public:
    ScriptEntity(std::uint32_t id, std::uint16_t type, bool enabled) : id_(id), type_(type), enabled_(enabled) {}
    virtual ~ScriptEntity() = default;

    [[nodiscard]] std::uint32_t id() const { return id_; }
    [[nodiscard]] std::uint16_t type() const { return type_; }
    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] bool dead() const { return dead_; }
    void setDead(bool d) { dead_ = d; }

    // The base handler (0x446900); true when the message was for it.
    virtual bool handle(const ScriptMessage& m, Script& s);
    // Called every frame (the entities that have an update).
    virtual void update(Script&, float /*dt*/) {}

protected:
    virtual void onEnable(Script&) {}
    virtual void onDisable(Script&) {}
    virtual void onTrigger(Script&) {}
    virtual void onTrigger2(Script&) {}
    virtual void onReset(Script&) {}
    void setEnabled(bool e) { enabled_ = e; }

private:
    std::uint32_t id_;
    std::uint16_t type_;
    bool enabled_ = false;
    bool dead_ = false;
};

// A music cue (ENTI 0x18, 0x447930). Its trigger step (0x4479A0) posts
// message 0x35 (8 bytes: f32 fade, u8 track, u8 loop bit) to target 8,
// with itself as sender (report 37 shows the bytes).
inline constexpr std::uint32_t kMusicSystemTarget = 8;
class MusicCue : public ScriptEntity {
public:
    MusicCue(std::uint32_t id, bool enabled, std::uint32_t track, float fade, bool loop)
        : ScriptEntity(id, 0x18, enabled), track_(track), fade_(fade), loop_(loop) {}

protected:
    void onTrigger(Script& s) override;

private:
    std::uint32_t track_;
    float fade_;
    bool loop_;
};

// The trigger base (0x4482F0): lists A..E. Enable sends A then re-arms,
// disable sends B, trigger sends C, the second trigger sends E (inferred:
// no visible code sends E, the volumes' data fits), reset sends D and
// kills the entity. Message 0xE re-arms and enables it even while disabled,
// without sending A. Every frame, while enabled: when the first condition
// holds it triggers, else when the second holds it runs the second
// trigger (0x4483A0).
class TriggerEntity : public ScriptEntity {
public:
    explicit TriggerEntity(const asura::LogicRecord& r) : ScriptEntity(r.id, r.type, r.enabled), lists_(r.lists) {}
    bool handle(const ScriptMessage& m, Script& s) override;
    void update(Script& s, float dt) override;
    [[nodiscard]] std::uint16_t list(std::size_t i) const { return lists_[i]; }

protected:
    void onEnable(Script& s) override;
    void onDisable(Script& s) override;
    void onTrigger(Script& s) override;
    void onTrigger2(Script& s) override;
    void onReset(Script& s) override;
    virtual void rearm() {}
    virtual bool condition1(Script&, float) { return false; }
    virtual bool condition2(Script&, float) { return false; }

private:
    std::array<std::uint16_t, 5> lists_;
};

// Type 1, a timer: counts its time down while enabled and triggers at 0.
// Enabling (or message 0xE) starts it again from its duration. Its count
// and condition methods are not in the export (only reached through the
// vtable); ours: it fires once per arming. An enabled timer of duration 0
// fires on the first frame, which is how levels start their scripts
// (ar_01: timer 100047 sends list 0, which triggers the music cue).
class TimerEntity : public TriggerEntity {
public:
    explicit TimerEntity(const asura::LogicRecord& r) : TriggerEntity(r), duration_(r.duration), remaining_(r.remaining) {}

protected:
    void rearm() override { remaining_ = duration_; fired_ = false; }
    bool condition1(Script&, float dt) override;

private:
    float duration_, remaining_;
    bool fired_ = false;
};

// Type 13, a counter (0x446F80): each trigger counts down by one and sends
// C when it reaches 0. Re-arming sets it back (inferred, the methods are
// not in the export).
class CounterEntity : public TriggerEntity {
public:
    explicit CounterEntity(const asura::LogicRecord& r) : TriggerEntity(r), initial_(r.initial), current_(r.current) {}

protected:
    void rearm() override { current_ = initial_; }
    void onTrigger(Script& s) override;

private:
    std::int32_t initial_, current_;
};

// Type 0x14, a trigger volume: entering sends C, leaving sends E. The
// engine says whether its subject is inside (who: bit 0 a player, 1 any
// character, 2 all players, 3 one entity; box min <= p < max per axis).
class VolumeEntity : public TriggerEntity {
public:
    explicit VolumeEntity(const asura::LogicRecord& r) : TriggerEntity(r), record_(r), inside_((r.volumeFlags & 1) != 0) {}

protected:
    bool condition1(Script& s, float) override;
    bool condition2(Script& s, float) override;

private:
    asura::LogicRecord record_;
    bool inside_;
};

// Type 0x8017, a follower zone (0x4DD0A0): while enabled, the first
// character in its box whose current order is an unreleased follower
// (0xE) is released and the zone triggers (sends C). The engine does the
// test and the release.
class FollowerZoneEntity : public TriggerEntity {
public:
    explicit FollowerZoneEntity(const asura::LogicRecord& r) : TriggerEntity(r), record_(r) {}

protected:
    bool condition1(Script& s, float) override;

private:
    asura::LogicRecord record_;
};

// Type 0x1C (one in the game, SP_05): its trigger calls an empty function
// in the PC build, then sends C, as the base does.
class TextEntity : public TriggerEntity {
public:
    using TriggerEntity::TriggerEntity;
};

// Type 11, a relay (0x447FF0): on trigger it sends every enabled entry's
// list, or (flags bit 0) one enabled entry picked by weight; flags bit 1
// disables an entry once it has fired.
class RelayEntity : public ScriptEntity {
public:
    explicit RelayEntity(const asura::LogicRecord& r) : ScriptEntity(r.id, r.type, r.enabled), flags_(r.relayFlags), entries_(r.relay) {}

protected:
    void onTrigger(Script& s) override;

private:
    std::uint32_t flags_;
    std::vector<asura::LogicRecord::RelayEntry> entries_;
};

// Type 14, an ambient sound switch: turns a PHON emitter on when enabled,
// off when disabled (its own enable and disable are not in the export;
// the proxy that sets the emitter at load is).
class AmbientSwitchEntity : public ScriptEntity {
public:
    explicit AmbientSwitchEntity(const asura::LogicRecord& r) : ScriptEntity(r.id, r.type, r.enabled), ambient_(r.ambientId) {}
    [[nodiscard]] std::uint32_t ambient() const { return ambient_; }

protected:
    void onEnable(Script& s) override;
    void onDisable(Script& s) override;

private:
    std::uint32_t ambient_;
};

// The entity for a logic record, or null for types the script does not run.
[[nodiscard]] std::unique_ptr<ScriptEntity> makeLogicEntity(const asura::LogicRecord& r);

class Script {
public:
    // The two stores' id ranges, low and high ends (inclusive), as the
    // executable holds them at 0x5E577C.
    // Empty until set: no list id is sent.
    struct Range {
        std::uint16_t low = 1, high = 0;
    };
    void setRanges(Range store0, Range store1) { ranges_ = {store0, store1}; }
    // A level's SMSG chunk: its store index picks which store it fills.
    void setStore(const asura::StoredMessages& sm);
    void clear();

    // Entities, by id. The script owns them.
    ScriptEntity* add(std::unique_ptr<ScriptEntity> e);
    [[nodiscard]] ScriptEntity* find(std::uint32_t id) const;

    // FUN_00443cd0: send every message of a list, in order.
    void sendList(std::uint16_t listId, std::uint32_t sender);
    // Delivers a message now. Messages for no script entity go to `other`
    // (the music player, the player, characters, doors, ...).
    void post(ScriptMessage m);
    // The entities' per-frame updates.
    void step(float dt);
    std::function<void(const ScriptMessage&)> other;
    // Sees every list sent and every message delivered (a play log).
    std::function<void(std::uint16_t list, std::uint32_t sender)> traceList;
    std::function<void(const ScriptMessage&)> trace;
    // Is a volume's subject inside its box (data space)?
    std::function<bool(const asura::LogicRecord&)> volumeTest;
    // Told when a trigger volume's subject goes in (true) or out (false).
    std::function<void(std::uint32_t volume, bool in)> traceVolume;
    // A follower zone's test (0x4DD0A0): true when it released a follower
    // standing in the box.
    std::function<bool(const asura::LogicRecord&)> followerTest;
    // A PHON emitter switched on or off.
    std::function<void(std::uint32_t ambient, bool on)> ambient;
    std::mt19937& random() { return random_; }

    [[nodiscard]] std::size_t listCount(std::size_t store) const { return store < 2 ? stores_[store].size() : 0; }
    [[nodiscard]] std::size_t delivered() const { return delivered_; }

private:
    std::array<Range, 2> ranges_{};
    std::array<std::vector<std::vector<asura::StoredMessage>>, 2> stores_;
    std::map<std::uint32_t, std::unique_ptr<ScriptEntity>> entities_;
    std::size_t delivered_ = 0;
    int depth_ = 0;
    std::mt19937 random_{0x4A444456u};
};

} // namespace jddvd::game
