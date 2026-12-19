// Player 1's objectives in play, the objective marker points (ENTI
// 0x800B) and the objectives list on the Scores key (Tab). What is the
// original's and what is ours: game/Objectives.hpp, docs/OBJECTIVES.md.
#include "engine/AssetBrowser.hpp"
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
        log::info("objectives: the level is complete (the results page is not done yet)");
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

// The objectives on the Scores key (Tab), drawn in page 0x1D, which pauses
// the game: the page's own layout is not in the export yet, so this is the
// HUD's objectives list (FUN_004E0DE0), in the menu area:
// "OBJECTIVES:" at (0.1, 0.25), then per active objective its title at
// (0.1, y) from y 0.35, the description wrapped in (0.2..0.7) below it and
// the status word at x 0.725; 0.05 between objectives. Ours: when the list
// would run past 0.9 of the area, the text and gaps shrink until it fits
// (the original's long lists are not traced).
void AssetBrowser::drawObjectivesList(const SDL_FRect& area) {
    const auto* f = hud_.font();
    if (!f || !f->loaded()) return;
    const float w = area.w, h = area.h, x0 = area.x, y0 = area.y;
    const float k = w / 1280.0f;
    auto rgba = [](std::uint32_t argb) {
        return SDL_FColor{static_cast<float>(argb >> 16 & 0xFF) / 255, static_cast<float>(argb >> 8 & 0xFF) / 255,
                          static_cast<float>(argb & 0xFF) / 255, 1};
    };
    const SDL_FColor white{1, 1, 1, 1};
    const auto listed = objectives_.listed();
    // The list's height at a given fit: titles, descriptions and gaps.
    auto listHeight = [&](float fit) {
        float total = 0;
        for (const auto* n : listed) {
            const float tall = f->height(scriptText(0, n->description), k * 1.25f * fit, ui::kTextLeft | ui::kTextWrap, w * 0.5f);
            total += h * 0.06f * fit + std::max(h * 0.04f * fit, tall) + h * 0.05f * fit;
        }
        return total;
    };
    float fit = 1;
    while (fit > 0.4f && h * 0.35f + listHeight(fit) > h * 0.9f) fit -= 0.05f;
    f->draw(renderer_, scriptText(0, 1).empty() ? "OBJECTIVES:" : scriptText(0, 1) + ":", x0 + w * 0.1f, y0 + h * 0.25f, k * 1.75f, white, ui::kTextLeft);
    float y = y0 + h * 0.35f;
    for (const auto* n : listed) {
        f->draw(renderer_, scriptText(0, n->title), x0 + w * 0.1f, y, k * 1.5f * fit, white, ui::kTextLeft);
        y += h * 0.06f * fit;
        std::uint32_t word = 0, argb = 0;
        game::Objectives::status(n->state, word, argb);
        std::string st = scriptText(0, word);
        if (n->counter && n->state == game::objective::kInProgress) {
            st = std::format("{}/{}", n->progress, n->target);
            argb = n->progress == n->target ? 0xFF00FF00u : 0xFFFFFF00u;
        }
        f->draw(renderer_, st, x0 + w * 0.725f, y, k * 1.25f * fit, rgba(argb), ui::kTextLeft);
        const float tall = f->draw(renderer_, scriptText(0, n->description), x0 + w * 0.2f, y, k * 1.25f * fit, SDL_FColor{1, 1, 0, 1},
                                   ui::kTextLeft | ui::kTextWrap, w * 0.5f);
        y += std::max(h * 0.04f * fit, tall) + h * 0.05f * fit;
    }
}

} // namespace jddvd
