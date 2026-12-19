#pragma once
// The in-game HUD as the original draws it (docs/HUD.md): sprites from
// graphics/HUD/hud.asr and hud2.asr (TTXT atlases), laid out on a 1280-wide
// reference screen (every size and offset x screen width / 1280), placed by
// the original's flags (which screen edge, which anchor) at the positions
// the executable holds (0x615B64..0x615CF4, report 38).
//
// Drawn: the weapon panel (body, gun symbol, clip bar, spare clips, grenade
// icons, reload latch and ring), the health panel (body, health bar with
// white overcharge, ring with the low-health pulse, middle, shield
// segments, medi-pack icons), the law meter (body and needle), the
// crosshair (per gun, pulsing, growing with spread), the damage arrows, the
// two-slot weapon selector and the centre prompts.
// Objective markers (docs/HUD.md 3.10). Not yet: the sniper scopes, rap
// sheet, use brackets,
// arcade stats, the shield charger lights.
// Text: queue A (script messages and subtitles, bottom left) and queue B
// (centre messages), fed by addText (FUN_004E3B00, docs/HUD.md 3.8).

#include "formats/asura/ResourceIndex.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jddvd::ui {
class UiFont;
}

namespace jddvd {

struct HudSprite {
    SDL_Texture* texture = nullptr;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // normalised
    float texW = 0, texH = 0;             // the atlas size in pixels, as TTXT gives it
    [[nodiscard]] float width() const { return (u1 - u0) * texW; }
    [[nodiscard]] float height() const { return (v1 - v0) * texH; }
};

// A marker to draw (FUN_004E6330): where it is on screen (0..1 of the
// width and height), how far, and whether it can be seen.
struct HudMarker {
    float sx = 0.5f, sy = 0.5f;
    bool behind = false;
    float distance = 0;
    bool lineOfSight = false;
    std::uint32_t rgb = 0x4DC7FF;
};

// What the HUD shows, in the original's terms.
struct HudState {
    float health = 100;     // 100 = a full bar, up to 200 with the white overcharge
    float shield = 0;       // 0..25 (player +0x54), five segments
    float law = 50;         // law meter 0..100 (starts at 50)
    int medpacks = 1;       // icons, up to 3 (player +0x5C)
    int grenades = 0;
    int weaponId = 3;       // the original's weapon numbers: 3 none, 4..9 Lawgiver ammo types, 0xA.. others
    int clip = 0, clipSize = 0, reserve = 0;
    bool reloading = false;
    float spread = 0;       // 0..1
    bool onTarget = false;  // the crosshair stops pulsing
    std::array<int, 2> slotIds{0, 0}; // weapon in each slot (0 = empty)
    int currentSlot = 0;
    unsigned damageBits = 0; // new hits this frame: bit 0 left?, 1 right?, 2 front, 3 back
    std::string prompt;      // centre prompt (queue B)
    // Which parts show (hud+0x194, docs/HUD.md section 2): set by the level
    // script with message 0x800B to player 1, all on (-1) after a HUD reset.
    // SP_00 starts with 7 (crosshair only) and adds the panels as it goes.
    std::uint32_t elements = 0xFFFFFFFFu;
    std::vector<HudMarker> markers; // objective markers (FUN_004E7FB0, FUN_00560F90)
    // The use target's box on screen, 0..1 (FUN_004E3000): its corners are
    // drawn while `useBox` is set.
    bool useBox = false;
    float useX0 = 0, useY0 = 0, useX1 = 0, useY1 = 0;
};

class GameHud {
public:
    // Loads the two atlases. False when the game data has neither.
    bool load(SDL_Renderer* r, const asura::ResourceIndex& index);
    void unload();
    [[nodiscard]] bool loaded() const { return !sprites_.empty(); }
    [[nodiscard]] std::size_t spriteCount() const { return sprites_.size(); }
    void setFont(const ui::UiFont* f) { font_ = f; }
    [[nodiscard]] const ui::UiFont* font() const { return font_; }
    // hudcolour (RGB) and hudalpha (0..255): the console variables.
    std::uint32_t colour = 0x4DC7FF;
    int hudAlpha = 255;

    void draw(SDL_Renderer* r, float screenW, float screenH, const HudState& s, float dt);

    // FUN_004E3B00: a line of HUD text. Type 0 or 3 (3 = a subtitle, shown
    // only with the profile's subtitles on) goes to queue A (4 lines), 1 or 2
    // to queue B (2 lines); a full queue drops its oldest line. The line
    // shows for max(characters x 0.1, 2) seconds and fades over its last one.
    void addText(int type, const std::string& text, bool subtitles);
    // Clears both queues (the HUD reset, FUN_004E9550).
    void clearText();
    // The sound the text queues asked for this frame (0x1786 when a new line
    // shows; queue B's at most every 2 s), or 0; cleared by the call.
    std::uint32_t takeSound() { return std::exchange(sound_, 0u); }
    [[nodiscard]] std::size_t textLines() const { return queueA_.size() + queueB_.size(); }

private:
    const HudSprite* sprite(const std::string& name) const;
    // FUN_004e3f00: one quad.
    void quad(float x, float y, float w, float h, const HudSprite& sp, float u, float v, float du, float dv, unsigned flags,
              std::uint32_t rgb, int alpha, float angle = 0) const;
    void whole(float x, float y, const std::string& name, unsigned flags, std::uint32_t rgb, int alpha, float scale = 1) const;
    void cell(float x, float y, const std::string& name, int frame, int count, unsigned flags, std::uint32_t rgb, int alpha,
              float scale = 1) const;
    void rotated(float cx, float cy, const std::string& name, float angle, std::uint32_t rgb, int alpha) const;

    void weaponPanel(const HudState& s, float dt);
    void healthPanel(const HudState& s, float dt);
    void lawMeter(const HudState& s, float dt);
    void crosshair(const HudState& s, float dt);
    void damage(const HudState& s, float dt);
    void selector(const HudState& s);
    void prompts(const HudState& s);
    void textQueues(float dt);
    void markers(const HudState& s);
    void useCorners(const HudState& s);

    struct TextLine {
        std::string text;
        float expiry = 0; // on clock_
        bool fresh = true;
    };
    std::vector<TextLine> queueA_, queueB_;
    float clock_ = 0;
    float queueBSound_ = -10; // +0x168: when queue B last played its sound
    std::uint32_t sound_ = 0;

    std::unordered_map<std::string, HudSprite> sprites_;
    std::vector<SDL_Texture*> textures_;
    const ui::UiFont* font_ = nullptr;
    SDL_Renderer* r_ = nullptr;
    float W_ = 0, H_ = 0, k_ = 1; // screen size, width / 1280

    // State the original keeps in the HUD object.
    float smoothHealth_ = 1;           // +0xE0
    float pulseAlpha_ = 255, pulseStep_ = -8, pulseClock_ = 0; // +0xD8, +0xDC
    std::array<float, 5> shieldAlpha_{255, 255, 255, 255, 255}; // +0xEC
    float needle_ = 0;                 // +0xCC, radians
    bool needleSet_ = false;
    float lawBlink_ = 1, lawBlinkRate_ = 3; // +0xD0, +0xD4
    float crossPulse_ = 255, crossStep_ = -16, crossClock_ = 0; // +0x138, +0x134
    std::array<float, 4> damageTimer_{}; // +0x174..+0x180
    float latchX_ = 117.5f;            // +0x100
    bool latched_ = false, spinning_ = false;
    float ringAngle_ = 0;              // +0xE8
};

} // namespace jddvd
