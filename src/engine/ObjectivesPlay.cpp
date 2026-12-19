// Player 1's objectives in play, the objective marker points (ENTI
// 0x800B) and the objectives list on the Scores key (Tab). What is the
// original's and what is ours: game/Objectives.hpp, docs/OBJECTIVES.md.
#include "engine/AssetBrowser.hpp"
#include "game/Campaign.hpp"
#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "frontend/UiFont.hpp"
#include "game/WorldSpace.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace jddvd {

void AssetBrowser::resetObjectives() {
    objectives_.clear();
    lawMeter_ = 50;
    missionState_ = 0;
    levelEndTimer_ = 0;
    pendingLevel_.clear();
}

std::string AssetBrowser::currentLevelStem() const {
    return fs::toLower(walkContainer_.stem().string());
}

// Ours (the results page and the original's move to the next level are not
// traced): the story goes on to its next level (game/Campaign).
void AssetBrowser::finishLevel(std::string_view why) {
    if (!pendingLevel_.empty()) return;
    const auto stem = currentLevelStem();
    const auto next = game::nextStoryLevel(stem);
    log::info("level {} finished ({}): {}", stem, why, next.empty() ? std::string("no next level in the story") : "next " + next);
    if (!next.empty()) pendingLevel_ = next;
}

// The level's objs chunk (one per level, owner 1000).
void AssetBrowser::loadObjectives(const std::filesystem::path& container) {
    resetObjectives();
    auto& fx = objectives_.fx;
    fx.hudText = [this](std::uint32_t id) { hudText(1, id, 0); };
    fx.send = [this](std::uint32_t entity, std::uint16_t type) {
        game::ScriptMessage m;
        m.type = type;
        m.target = entity;
        m.sender = game::objective::kPlayerOne;
        script_.post(std::move(m));
    };
    fx.levelComplete = [this] {
        if (missionState_ == 0) missionState_ = 1;
        log::info("objectives: the level is complete (the results page is not done yet; the next level loads after 3 s, ours)");
    };
    fx.missionFailed = [this] {
        if (missionState_ != 1) missionState_ = -1;
        log::info("objectives: mission failed");
    };
    fx.lawMeter = [this](int amount) { lawMeter_ = std::clamp(lawMeter_ + static_cast<float>(amount), 0.0f, 100.0f); };
    fx.character = [this](std::uint32_t entity) {
        for (const auto& a : actors_)
            if (a.entityId == entity) return a.state == game::Actor::State::Dead ? 0 : a.state == game::Actor::State::Arrested ? 1 : 2;
        return 2;
    };
    fx.log = [](const std::string& s) { log::info("{}", s); };
    for (const auto* c : index_.chunksIn(container, "objs")) {
        auto data = asura::ResourceIndex::readData(*c);
        if (!data) continue;
        try {
            const auto list = asura::decodeObjectives(c->chunkVersion, *data);
            objectives_.load(list);
            log::info("objectives: {} for entity {}", list.nodes.size(), list.owner);
            for (const auto& n : list.nodes)
                log::info("  objective {}: kind {}, order {}, state {}, {}{}, title {} \"{}\", trigger {}, marker {}, {} actions", n.id, n.kind, n.order,
                          n.state, n.active ? "active" : "hidden", n.fatal ? ", fatal" : "", n.title, scriptText(0, n.title),
                          n.trigger == asura::kNoEntity ? std::string("-") : std::to_string(n.trigger),
                          n.markerId == asura::kNoEntity ? std::string("-") : std::to_string(n.markerId), n.slots.size());
        } catch (const std::exception& ex) {
            log::info("objectives: objs chunk: {}", ex.what());
        }
        break;
    }
}

void AssetBrowser::addMarker(const asura::Entity& e, const asura::MarkerRecord& rec) {
    Marker m;
    m.id = e.id;
    m.rec = rec;
    m.position = world::fromData(rec.position);
    m.visible = rec.visible();
    markerById_[m.id] = markers_.size();
    markers_.push_back(m);
}

// A marker point's messages (its handler is not in the export): 3 shows,
// 4 hides, 2 removes (inferred, docs/OBJECTIVES.md).
bool AssetBrowser::markerMessage(std::uint32_t id, std::uint16_t type) {
    auto it = markerById_.find(id);
    if (it == markerById_.end()) return false;
    auto& m = markers_[it->second];
    if (type == 3) m.visible = true;
    if (type == 4 || type == 2) m.visible = false;
    if (type == 2) m.removed = true;
    log::info("marker {}: message {} -> {}", id, type, m.visible ? "shown" : "hidden");
    return true;
}

// Where an entity is, for an objective's own marker: a character's head
// (its box height above its feet), a marker point, else a placed entity.
std::optional<std::array<float, 3>> AssetBrowser::entityPosition(std::uint32_t id) const {
    for (const auto& a : actors_)
        if (a.entityId == id) return std::array<float, 3>{a.position[0], a.position[1] + a.height, a.position[2]};
    if (auto it = markerById_.find(id); it != markerById_.end()) return markers_[it->second].position;
    for (const auto& e : entities_)
        if (e.id == id && e.placed) return e.position;
    return std::nullopt;
}

// The HUD markers (FUN_004E7FB0 for marker points, FUN_00560F90 for the
// objectives' own), projected as the view is.
void AssetBrowser::hudMarkers(HudState& s) const {
    if (missionState_ == -1) return; // not drawn once the mission has failed
    const float cyaw = std::cos(camYaw_), syaw = std::sin(camYaw_), cp = std::cos(camPitch_), sp = std::sin(camPitch_);
    auto add = [&](const std::array<float, 3>& p, std::uint32_t rgb) {
        float x = p[0] - camPos_[0], y = p[1] - camPos_[1], z = p[2] - camPos_[2];
        const float dist = std::sqrt(x * x + y * y + z * z);
        const float rx = x * cyaw - z * syaw, rz = x * syaw + z * cyaw;
        const float ry = y * cp - rz * sp, rz2 = y * sp + rz * cp;
        HudMarker m;
        m.rgb = rgb;
        m.distance = dist;
        m.behind = rz2 <= 0.05f;
        const float zz = std::max(rz2, 0.05f);
        m.sx = (hudProj_[1] + rx / zz * hudProj_[0]) / std::max(1.0f, hudProj_[3]);
        m.sy = (hudProj_[2] - ry / zz * hudProj_[0]) / std::max(1.0f, hudProj_[4]);
        if (m.behind) { // the direction the target lies in, from the screen centre
            m.sx = 0.5f + (rx >= 0 ? 1.0f : -1.0f) * std::max(0.01f, std::fabs(rx));
            m.sy = 0.5f + std::fabs(ry) + 1.0f;
        }
        float hit = 0;
        game::Vec3 normal{};
        const auto eye = player_.eye();
        game::Vec3 dir{p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
        const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len > 1e-3f) {
            for (auto& c : dir) c /= len;
            m.lineOfSight = !walkWorld_.raycast(eye, dir, len - 0.1f, hit, normal);
        }
        s.markers.push_back(m);
    };
    for (const auto& m : markers_)
        if (m.visible && !m.removed) add(m.position, m.rec.ownColour() ? m.rec.colour : hud_.colour);
    for (const auto* n : objectives_.listed())
        if (n->markerId != asura::kNoEntity && n->state == n->markerState)
            if (const auto p = entityPosition(n->markerId)) add(*p, hud_.colour);
}

// The use target's box for the HUD's corners (FUN_004E3000, called for a
// target in line of sight): the box's eight corners projected, their least
// and greatest screen x and y; nothing while any corner is behind the eye
// (the original skips a target whose centre is behind). Boxes are ours
// where the original's are not traced: a door's moved box, a button's posed
// box, a character's collision radius up to its height.
void AssetBrowser::hudUseBox(HudState& s) const {
    if (usePrompt_ == 0 || useHit_.kind == UseHit::Kind::Nothing) return;
    std::array<float, 3> lo{}, hi{};
    if (useHit_.kind == UseHit::Kind::Mover && useHit_.index < movers_.size()) {
        const auto& d = movers_[useHit_.index];
        for (std::size_t i = 0; i < 3; ++i) {
            lo[i] = d.lo[i] + d.path[i] * d.open;
            hi[i] = d.hi[i] + d.path[i] * d.open;
        }
    } else if (useHit_.kind == UseHit::Kind::Object && useHit_.index < placedAnims_.size()) {
        lo = placedAnims_[useHit_.index].lo;
        hi = placedAnims_[useHit_.index].hi;
    } else if (useHit_.kind == UseHit::Kind::Actor && useHit_.index < actors_.size()) {
        const auto& a = actors_[useHit_.index];
        lo = {a.position[0] - a.radius, a.position[1], a.position[2] - a.radius};
        hi = {a.position[0] + a.radius, a.position[1] + a.height, a.position[2] + a.radius};
    } else {
        return;
    }
    if (lo[0] > hi[0]) return;
    const float cyaw = std::cos(camYaw_), syaw = std::sin(camYaw_), cp = std::cos(camPitch_), sp = std::sin(camPitch_);
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int c = 0; c < 8; ++c) {
        const float x = ((c & 1) ? hi[0] : lo[0]) - camPos_[0], y = ((c & 2) ? hi[1] : lo[1]) - camPos_[1], z = ((c & 4) ? hi[2] : lo[2]) - camPos_[2];
        const float rx = x * cyaw - z * syaw, rz = x * syaw + z * cyaw;
        const float ry = y * cp - rz * sp, rz2 = y * sp + rz * cp;
        if (rz2 <= 0.05f) return;
        const float sx = (hudProj_[1] + rx / rz2 * hudProj_[0]) / std::max(1.0f, hudProj_[3]);
        const float sy = (hudProj_[2] - ry / rz2 * hudProj_[0]) / std::max(1.0f, hudProj_[4]);
        x0 = std::min(x0, sx);
        x1 = std::max(x1, sx);
        y0 = std::min(y0, sy);
        y1 = std::max(y1, sy);
    }
    s.useBox = true;
    s.useX0 = x0;
    s.useY0 = y0;
    s.useX1 = x1;
    s.useY1 = y1;
}

// The objectives page (0x1D, opened by the Scores key, Tab), as its draw
// method lays it out (0x48D8E0, disassembled from the report's bytes):
// the menu panel and title come from the page itself; the list starts 0.05
// below the panel's header (plus the page's scroll), text scale is the
// screen width x 0.0008. Objectives go in two groups, primary (fatal) first
// under "PRIMARY" (string 0x327), then the others under "SECONDARY"
// (0x328), each heading white at x 0.1 (x 1.2) shown only when its group
// has a visible objective; within a group the unfinished ones come before
// the complete ones. Per objective: the status right-aligned at x 0.9 in
// its state's colour (failed red, complete green, in progress yellow), the
// title at x 0.1 in hudcolour 0xFF4DC7FF (x 1.2) on the same line, and
// only while it is in progress the description below in yellow from x 0.2.
// The next objective starts 0.05 below whichever ran lower, the status or
// the text.
void AssetBrowser::drawObjectivesList(const SDL_FRect& area) {
    const auto* f = hud_.font();
    if (!f || !f->loaded()) return;
    const float w = area.w, h = area.h, x0 = area.x, y0 = area.y;
    const float s = w * 0.0008f;
    auto rgba = [](std::uint32_t argb) {
        return SDL_FColor{static_cast<float>(argb >> 16 & 0xFF) / 255, static_cast<float>(argb >> 8 & 0xFF) / 255,
                          static_cast<float>(argb & 0xFF) / 255, static_cast<float>(argb >> 24 & 0xFF) / 255};
    };
    constexpr float kPanelTop = 0.067f, kHeader = 0.087f; // FUN_00490D40, FUN_00491010
    float y = y0 + h * (kPanelTop + kHeader + 0.05f);
    const auto listed = objectives_.listed();
    for (int group = 0; group < 2; ++group) {
        bool heading = true;
        for (int done = 0; done < 2; ++done)
            for (const auto* n : listed) {
                if (n->fatal != (group == 0)) continue;
                if ((n->state == game::objective::kComplete) != (done == 1)) continue;
                if (heading) {
                    const float used = f->draw(renderer_, scriptText(0, group == 0 ? 0x327u : 0x328u), x0 + w * 0.1f, y, s * 1.2f,
                                               SDL_FColor{1, 1, 1, 1}, ui::kTextLeft | ui::kTextWrap, w * 0.8f);
                    y += used;
                    heading = false;
                }
                std::uint32_t word = 0, argb = 0;
                game::Objectives::status(n->state, word, argb);
                std::string st = n->counter && n->state == game::objective::kInProgress ? std::format("{}/{}", n->progress, n->target)
                                                                                         : scriptText(0, word);
                if (n->kind == 5 && n->own.size() > 3 && n->own[3] != 0) st += std::format("\n{} {}", scriptText(0, 0x9B), n->progress);
                float statusBottom = y;
                {
                    float line = y;
                    std::size_t from = 0;
                    while (from <= st.size()) {
                        const auto to = st.find('\n', from);
                        const auto part = st.substr(from, to == std::string::npos ? std::string::npos : to - from);
                        line += f->draw(renderer_, part, x0 + w * 0.9f, line, s, rgba(argb), ui::kTextRight);
                        if (to == std::string::npos) break;
                        from = to + 1;
                    }
                    statusBottom = line;
                }
                float textBottom = y + f->draw(renderer_, scriptText(0, n->title), x0 + w * 0.1f, y, s * 1.2f, rgba(0xFF4DC7FFu),
                                               ui::kTextLeft | ui::kTextWrap, w * 0.8f);
                if (n->state == game::objective::kInProgress)
                    textBottom += f->draw(renderer_, scriptText(0, n->description), x0 + w * 0.2f, textBottom, s, rgba(0xFFFFFF00u),
                                          ui::kTextLeft | ui::kTextWrap, w * 0.7f);
                y = std::max(statusBottom, textBottom) + h * 0.05f;
            }
    }
}

} // namespace jddvd
