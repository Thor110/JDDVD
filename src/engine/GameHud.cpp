#include "engine/GameHud.hpp"

#include "formats/asura/SpriteAtlas.hpp"
#include "formats/image/Image.hpp"
#include "frontend/UiFont.hpp"

#include <cctype>
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace jddvd {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// The original's quad flags (FUN_004e3f00).
enum : unsigned {
    kCentreX = 0x1, kRight = 0x4, kCentreY = 0x8, kBottom = 0x20, kBuildOnly = 0x40, kPixels = 0x80, kVertical = 0x100,
    kFromLeft = 0x400, kFromRight = 0x800, kFromTop = 0x1000, kFromBottom = 0x2000, kFromCentre = 0x4000,
    kFlipU = 0x8000, kFlipV = 0x10000,
};

SDL_FColor rgba(std::uint32_t rgb, int alpha) {
    return {static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
            static_cast<float>(rgb & 0xFF) / 255.0f, static_cast<float>(std::clamp(alpha, 0, 255)) / 255.0f};
}

constexpr std::uint32_t kWhite = 0xFFFFFF, kRed = 0xFF0000;

} // namespace

bool GameHud::load(SDL_Renderer* r, const asura::ResourceIndex& index) {
    unload();
    for (const char* file : {"graphics\\hud.dds", "graphics\\hud2.dds"}) {
        const auto* texEntry = index.find(file);
        if (!texEntry) continue;
        auto data = asura::ResourceIndex::readData(*texEntry);
        if (!data) continue;
        SDL_Texture* tex = nullptr;
        try {
            const auto img = image::decodeAuto(*data);
            tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, static_cast<int>(img.width), static_cast<int>(img.height));
            if (tex) {
                SDL_UpdateTexture(tex, nullptr, img.rgba.data(), static_cast<int>(img.width * 4));
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            }
        } catch (const std::exception&) {
        }
        if (!tex) continue;
        textures_.push_back(tex);
        // The atlas in the same container.
        for (const auto* c : index.chunksIn(texEntry->container, "TTXT")) {
            auto payload = asura::ResourceIndex::readData(*c);
            if (!payload) continue;
            try {
                const auto atlas = asura::decodeTTXT(*payload);
                for (const auto& s : atlas.sprites) {
                    auto name = s.name;
                    for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (auto dot = name.rfind('.'); dot != std::string::npos) name.resize(dot);
                    sprites_[name] = {tex, s.u0, s.v0, s.u1, s.v1, s.width, s.height};
                }
            } catch (const std::exception&) {
            }
        }
    }
    return loaded();
}

void GameHud::unload() {
    for (auto* t : textures_) SDL_DestroyTexture(t);
    textures_.clear();
    sprites_.clear();
}

const HudSprite* GameHud::sprite(const std::string& name) const {
    const auto it = sprites_.find(name);
    return it == sprites_.end() ? nullptr : &it->second;
}

void GameHud::quad(float x, float y, float w, float h, const HudSprite& sp, float u, float v, float du, float dv, unsigned flags,
                   std::uint32_t rgb, int alpha, float angle) const {
    if (alpha <= 0 || flags & kBuildOnly) return;
    w *= k_;
    h *= k_;
    if (!(flags & kPixels)) {
        x *= k_;
        y *= k_;
        if (flags & kFromRight) x = W_ - x;
        if (flags & kFromBottom) y = H_ - y;
        if (flags & kFromCentre) { x += W_ * 0.5f; y += H_ * 0.5f; }
    }
    if (flags & kCentreX) x -= w * 0.5f;
    if (flags & kRight) x -= w;
    if (flags & kCentreY) y -= h * 0.5f;
    if (flags & kBottom) y -= h;
    float tw = 0, th = 0;
    SDL_GetTextureSize(sp.texture, &tw, &th);
    const SDL_FRect src{u * tw, v * th, du * tw, dv * th};
    const SDL_FRect dst{x, y, w, h};
    const auto c = rgba(rgb, alpha);
    SDL_SetTextureColorModFloat(sp.texture, c.r, c.g, c.b);
    SDL_SetTextureAlphaModFloat(sp.texture, c.a);
    int flip = SDL_FLIP_NONE;
    if (flags & kFlipU) flip |= SDL_FLIP_HORIZONTAL;
    if (flags & kFlipV) flip |= SDL_FLIP_VERTICAL;
    SDL_RenderTextureRotated(r_, sp.texture, &src, &dst, angle * 180.0f / kPi, nullptr, static_cast<SDL_FlipMode>(flip));
}

// FUN_004e4040: the whole sprite at a scale.
void GameHud::whole(float x, float y, const std::string& name, unsigned flags, std::uint32_t rgb, int alpha, float scale) const {
    const auto* sp = sprite(name);
    if (!sp) return;
    quad(x, y, sp->width() * scale, sp->height() * scale, *sp, sp->u0, sp->v0, sp->u1 - sp->u0, sp->v1 - sp->v0, flags, rgb, alpha);
}

// FUN_004e4140: one cell of a strip, horizontal unless kVertical.
void GameHud::cell(float x, float y, const std::string& name, int frame, int count, unsigned flags, std::uint32_t rgb, int alpha,
                   float scale) const {
    const auto* sp = sprite(name);
    if (!sp || count <= 0 || frame < 0 || frame >= count) return;
    float w = sp->width() * scale, h = sp->height() * scale, u = sp->u0, v = sp->v0, du = sp->u1 - sp->u0, dv = sp->v1 - sp->v0;
    if (flags & kVertical) {
        h /= static_cast<float>(count);
        dv /= static_cast<float>(count);
        v += dv * static_cast<float>(frame);
    } else {
        w /= static_cast<float>(count);
        du /= static_cast<float>(count);
        u += du * static_cast<float>(frame);
    }
    quad(x, y, w, h, *sp, u, v, du, dv, flags, rgb, alpha);
}

// FUN_0041c370: the whole sprite centred on a screen point, rotated.
void GameHud::rotated(float cx, float cy, const std::string& name, float angle, std::uint32_t rgb, int alpha) const {
    const auto* sp = sprite(name);
    if (!sp) return;
    quad(cx, cy, sp->width(), sp->height(), *sp, sp->u0, sp->v0, sp->u1 - sp->u0, sp->v1 - sp->v0, kPixels | kCentreX | kCentreY, rgb, alpha,
         angle);
}

void GameHud::draw(SDL_Renderer* r, float screenW, float screenH, const HudState& s, float dt) {
    if (!loaded()) return;
    r_ = r;
    W_ = screenW;
    H_ = screenH;
    k_ = screenW / 1280.0f; // DAT_0067de70
    markers(s); // the HUD's 3D pass (FUN_004E7FB0) comes before its 2D one
    useCorners(s);
    // The 2D order of FUN_004e91e0.
    weaponPanel(s, dt);
    healthPanel(s, dt);
    lawMeter(s, dt);
    damage(s, dt);
    textQueues(dt);
    if (queueB_.empty()) prompts(s); // the use hint shows only while queue B is empty
    crosshair(s, dt);
    selector(s);
}

// FUN_004e42f0.
void GameHud::weaponPanel(const HudState& s, float dt) {
    const int ha = hudAlpha;
    const auto on = [&](std::uint32_t bit) { return (s.elements & bit) != 0; };
    if (on(0x80)) whole(27, 25.5f, "weapons_body", kFromRight | kFromBottom | kRight | kBottom, colour, ha);
    // The gun's symbol: an 8-cell strip.
    const int id = s.weaponId;
    if (!on(0x100)) {
    } else if (id >= 4 && id < 0xC) cell(114, 114, "weapon_symbols", id - 4, 8, kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    else if (id >= 0xC) cell(114, 114, "weapon_symbols_2", id == 0x16 ? 6 : id - 0xC, 8, kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    // The clip bar: the health bar's sprite mirrored, emptying from the top.
    if (const auto* bar = sprite("health_bar"); bar && id != 3 && on(0x200) && on(0x10)) {
        const float f = s.clipSize > 0 ? std::clamp(static_cast<float>(s.clip) / static_cast<float>(s.clipSize), 0.0f, 1.0f) : 1.0f;
        const float dv = bar->v1 - bar->v0;
        quad(40, 156.5f, bar->width(), bar->height() * f, *bar, bar->u0, bar->v0 + (1 - f) * dv, bar->u1 - bar->u0, dv * f,
             kFlipU | kFromRight | kFromBottom | kRight | kBottom, colour, ha);
    }
    // Spare clips: two digits, the tens 17 px further left.
    if (id != 3 && s.clipSize > 0 && on(0x800)) {
        const int n = std::clamp(s.reserve / s.clipSize, 0, 99);
        cell(94.5f + 17, 246.5f, "numbers", n / 10, 10, kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
        cell(94.5f, 246.5f, "numbers", n % 10, 10, kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    }
    // Grenades.
    if (on(0x400) && s.grenades > 0) whole(119, 44, "grenade_01", kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    if (on(0x400) && s.grenades > 1) whole(84, 46, "grenade_02", kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    if (on(0x400) && s.grenades > 2) whole(56, 62, "grenade_03", kFromRight | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    // The reload latch slides out at 160 px/s; past 108.5 the ring spins
    // (2 pi rad/s) and finishes its turn before the latch goes back.
    if (s.reloading) latched_ = true;
    if (latched_) {
        latchX_ = std::max(97.5f, latchX_ - 160 * dt);
        if (latchX_ <= 108.5f) spinning_ = true;
    } else {
        latchX_ = std::min(117.5f, latchX_ + 160 * dt);
        if (latchX_ >= 108.5f) spinning_ = false;
    }
    if (spinning_) {
        ringAngle_ += 2 * kPi * dt;
        if (ringAngle_ >= 2 * kPi) ringAngle_ -= 2 * kPi;
        if (!s.reloading && ringAngle_ > 5.6548667f) latched_ = false;
    } else {
        ringAngle_ = 0;
    }
    if (on(0x100)) {
        whole(latchX_, 165.5f, "weapon_latch", kFromRight | kFromBottom | 0x12, colour, ha);
        rotated(W_ - k_ * 115, H_ - k_ * 114, "weapon_ring", ringAngle_, colour, ha); // (its bit is taken to be the latch's)
    }
}

// FUN_004e4c90.
void GameHud::healthPanel(const HudState& s, float dt) {
    const int ha = hudAlpha;
    const auto on = [&](std::uint32_t bit) { return (s.elements & bit) != 0; };
    if (on(0x8)) whole(25, 25.5f, "health_n_shield", kFromLeft | kFromBottom | kBottom | 0x2, colour, ha);
    // The bar follows the health by a fifth of the gap each frame (at the
    // original's frame rate; ours scales it to 60 per second).
    const float target = s.health * 0.01f;
    smoothHealth_ += (target - smoothHealth_) * std::min(1.0f, 0.2f * dt * 60);
    float shown = smoothHealth_, over = 0;
    if (shown > 1) {
        over = std::min(target - 1, 1.0f);
        shown = 1;
    }
    if (const auto* bar = sprite("health_bar"); bar && on(0x10)) {
        const float dv = bar->v1 - bar->v0;
        auto crop = [&](float f, std::uint32_t rgb) {
            f = std::clamp(f, 0.0f, 1.0f);
            quad(37.5f, 156.5f, bar->width(), bar->height() * f, *bar, bar->u0, bar->v0 + (1 - f) * dv, bar->u1 - bar->u0, dv * f,
                 kFromLeft | kFromBottom | kBottom | 0x2, rgb, ha);
        };
        crop(shown, colour);
        if (over > 0) crop(over, kWhite);
    }
    // The ring pulses (a triangle, 8 a step every 0.01 s) below 15 %.
    int ringAlpha = ha;
    if (shown < 0.15f) {
        pulseClock_ += dt;
        while (pulseClock_ >= 0.01f) {
            pulseClock_ -= 0.01f;
            pulseAlpha_ += pulseStep_;
            if (pulseAlpha_ < 1 || pulseAlpha_ > 192) pulseStep_ = -pulseStep_;
        }
        ringAlpha = static_cast<int>(pulseAlpha_);
    }
    if (on(0x10)) {
        whole(112.5f, 113.5f, "health_ring", kFromLeft | kFromBottom | kCentreX | kCentreY, colour, ringAlpha);
        whole(112.5f, 113.5f, "health_middle", kFromLeft | kFromBottom | kCentreX | kCentreY, kWhite, ha);
    }
    // Shield: five segments of 5 (ours: the segment size is a run-time
    // value, 25 / 5), each easing 10 % a frame toward full, part or empty.
    static const char* kShield[5] = {"shield_20", "shield_40", "shield_60", "shield_80", "shield_100"};
    const float per = 5.0f;
    const int full = static_cast<int>(s.shield / per);
    for (int i = 0; i < 5 && on(0x20); ++i) {
        const float want = i < full ? 255.0f : i == full ? std::fmod(s.shield, per) / per * 255.0f : 0.0f;
        shieldAlpha_[static_cast<std::size_t>(i)] += (want - shieldAlpha_[static_cast<std::size_t>(i)]) * std::min(1.0f, 0.1f * dt * 60);
        whole(131.5f, 193.5f, kShield[i], kFromLeft | kFromBottom | 0x12, colour,
              static_cast<int>(shieldAlpha_[static_cast<std::size_t>(i)] / 255.0f * static_cast<float>(ha)));
    }
    // Medi-packs.
    static const std::array<std::pair<float, float>, 3> kMed{{{28.5f, 86.5f}, {57.5f, 70.5f}, {92.5f, 67.5f}}};
    static const char* kMedName[3] = {"med_pack_1", "med_pack_2", "med_pack_3"};
    for (int i = 0; i < std::min(s.medpacks, 3) && on(0x40); ++i)
        whole(kMed[static_cast<std::size_t>(i)].first, kMed[static_cast<std::size_t>(i)].second, kMedName[i], kFromLeft | kFromBottom | 0x12, kWhite,
              ha);
}

// FUN_004e57f0.
void GameHud::lawMeter(const HudState& s, float dt) {
    if (s.law >= 1) {
        lawBlink_ = 1;
    } else {
        lawBlink_ += lawBlinkRate_ * dt;
        if (lawBlink_ >= 1) { lawBlink_ = 1; lawBlinkRate_ = -3; }
        if (lawBlink_ <= 0) { lawBlink_ = 0; lawBlinkRate_ = 3; }
    }
    const int a = static_cast<int>(std::lround(static_cast<float>(hudAlpha) * lawBlink_));
    if (s.elements & 0x2000) whole(92.5f, 34.5f, "justice_body", kFromRight | kFromBottom | kRight | kBottom, colour, a);
    // The needle: law 0 at 298 degrees, 100 at 62 (+124), eased half the
    // way each frame, 82 px out from the pivot.
    const float target = (std::clamp(s.law, 0.0f, 100.0f) * 0.01f * 124 + 298) * kPi / 180;
    if (!needleSet_) { needle_ = target; needleSet_ = true; }
    needle_ += (target - needle_) * std::min(1.0f, 0.5f * dt * 60);
    const float px = W_ - k_ * 113.5f, py = H_ - k_ * 113.5f;
    if (s.elements & 0x1000) rotated(px - std::cos(needle_) * 82 * k_, py - std::sin(needle_) * 82 * k_, "justice_meter_needle", needle_, kWhite, a);
}

// FUN_004e54f0.
void GameHud::crosshair(const HudState& s, float dt) {
    const int id = s.weaponId;
    if (id == 0xD || id == 3 || !(s.elements & 0x4)) return;
    if (s.onTarget) {
        crossPulse_ = 255;
    } else {
        crossClock_ += dt;
        while (crossClock_ >= 0.02f) {
            crossClock_ -= 0.02f;
            crossPulse_ += crossStep_;
            if (crossPulse_ <= 0x44) { crossPulse_ = 0x44; crossStep_ = 16; }
            if (crossPulse_ >= 255) { crossPulse_ = 255; crossStep_ = -16; }
        }
    }
    int a = static_cast<int>(std::lround(crossPulse_ / 255.0f * static_cast<float>(hudAlpha)));
    const unsigned centred = kFromCentre | kCentreX | kCentreY;
    if (id == 0x11) {
        whole(0, 37, "reticules_grenade", centred, colour, a);
        return;
    }
    const float spread = std::clamp(s.spread, 0.0f, 1.0f);
    a = std::min(255, static_cast<int>((1.2f - spread) * static_cast<float>(a)));
    if (id < 0xA) cell(0, 0, "reticals", id - 4, 6, centred, colour, a, 1 + spread);
    else if (id < 0x10) cell(0, 0, "reticals_2", id - 0xA, 6, centred, colour, a, 1 + spread);
    else cell(0, 0, "reticals_3", id == 0x16 ? 1 : id - 0x10, 2, centred, colour, a, 1 + spread);
}

// FUN_004e2910: four red arrows, 1.5 s, fading at twice the frame time.
void GameHud::damage(const HudState& s, float dt) {
    static const std::array<int, 4> kBit{2, 3, 0, 1};
    static const std::array<std::array<float, 3>, 4> kWhere{{{0, -176, 0}, {0, 176, kPi}, {-176, 0, 1.5f * kPi}, {176, 0, 0.5f * kPi}}};
    for (std::size_t i = 0; i < 4; ++i) {
        if (s.damageBits & (1u << kBit[i])) damageTimer_[i] = 1.5f;
        if (damageTimer_[i] <= 0) continue;
        const int a = std::min(255, static_cast<int>(std::lround(static_cast<float>(hudAlpha) * damageTimer_[i])));
        rotated(W_ * 0.5f + kWhere[i][0] * k_, H_ * 0.5f + kWhere[i][1] * k_, "damage_direction", kWhere[i][2], kRed, a);
        damageTimer_[i] -= 2 * dt;
    }
}

// FUN_004e6ce0: two slots, top right.
void GameHud::selector(const HudState& s) {
    const float bx = 165, by = 115;
    const int ha = hudAlpha;
    const auto on = [&](std::uint32_t bit) { return (s.elements & bit) != 0; };
    if (on(0x4000)) {
        whole(bx, by + 2.825f, "weapons_carried_frame", kFromRight | kFromTop | kBottom | kCentreX, colour, ha);
        whole(bx, by - 0.825f - 2, "weapons_carried_frame", kFlipV | kFromRight | kFromTop | 0x10 | kCentreX, colour, ha);
    }
    const bool first = s.currentSlot == 0;
    const float hy = first ? by + 0.825f : by - 0.825f;
    const unsigned hf = first ? (kFromRight | kFromTop | kBottom | kCentreX) : (kFlipV | kFromRight | kFromTop | 0x10 | kCentreX);
    if (on(0x10000)) {
        whole(bx, hy, "weapons_carried_insides", hf, kWhite, ha);
        whole(bx, hy, "weapons_carried_arrow", hf, kWhite, ha);
    }
    for (int i = 0; i < 2 && on(0x8000); ++i) {
        const int id = s.slotIds[static_cast<std::size_t>(i)];
        if (id == 0) continue;
        int c = 0;
        if (id == 0xA || id == 0x10) c = 1;
        else if (id == 0xB || id == 0x11) c = 2;
        else if (id == 0xC || id == 0xD || id == 0x16) c = 3;
        else if (id == 0xE) c = 4;
        const char* strip = id <= 0xE ? "weapons_carried_icons" : "weapons_carried_icons_2";
        const int cells = id <= 0xE ? 5 : 4;
        if (id > 0xE) c = std::min(c, 3);
        const int a = i == s.currentSlot ? ha : static_cast<int>(std::lround(static_cast<float>(ha) * 0.75f));
        cell(bx, by - 40 + 86.0f * static_cast<float>(i), strip, c, cells, kVertical | kFromRight | kFromTop | kCentreY | kCentreX, kWhite, a);
    }
}

// Queue B (centre prompts): the rect x 0.2..0.8, bottom at 0.45, centred,
// text at 1.25 x width / 1280, in hudcolour.
void GameHud::prompts(const HudState& s) {
    if (s.prompt.empty() || !font_ || !font_->loaded()) return;
    const float scale = k_ * 1.25f;
    const float wrap = W_ * 0.6f;
    font_->draw(r_, s.prompt, W_ * 0.5f, H_ * 0.45f, scale, rgba(colour, hudAlpha), ui::kTextCentre | ui::kTextBottom | ui::kTextWrap, wrap, 0.8f);
}

namespace {
// Characters in UTF-8 text (the original counts UTF-16 units).
std::size_t characters(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80 ? 1 : 0;
    return n;
}
} // namespace

void GameHud::addText(int type, const std::string& text, bool subtitles) {
    if (text.empty()) return;
    if (type == 3 && !subtitles) return;
    // max(len x 0.1 [0x5E44E4], 2 [0x5F1120]) seconds.
    const float duration = std::max(static_cast<float>(characters(text)) * 0.1f, 2.0f);
    auto push = [&](std::vector<TextLine>& q, std::size_t cap) {
        if (q.size() >= cap) q.erase(q.begin());
        q.push_back({text, clock_ + duration, true});
    };
    if (type == 0 || type == 3) push(queueA_, 4);
    else if (type == 1 || type == 2) push(queueB_, 2);
}

void GameHud::clearText() {
    queueA_.clear();
    queueB_.clear();
}

// FUN_004E1360's text part. Queue A: newest line at the bottom (y 0.9,
// 0x615CD4) of the rect x 0.2..0.8, y 0.48..0.9 (0x615CC8..0x615CD4; a
// line wholly above 0.48 is not drawn), older lines above
// it 0.01 apart, left-aligned and wrapped, at 1.25 x width / 1280 (0x5F1168);
// wrapped lines advance 0.8 of a line (the 0.8 passed to FUN_00418930).
// Queue B: centred in x 0.2..0.8, y 0.15..0.45 (0x615CD8..0x615CE4). Each line's alpha is min(time left, 1); colour hudcolour.
void GameHud::textQueues(float dt) {
    clock_ += dt;
    auto expire = [&](std::vector<TextLine>& q) {
        std::erase_if(q, [&](const TextLine& l) { return l.expiry <= clock_; });
    };
    expire(queueA_);
    expire(queueB_);
    const bool canDraw = font_ && font_->loaded();
    const float scale = k_ * 1.25f;
    float y = H_ * 0.9f;
    for (auto it = queueA_.rbegin(); it != queueA_.rend(); ++it) {
        if (it->fresh) {
            it->fresh = false;
            sound_ = 0x1786;
        }
        if (!canDraw) continue;
        const float a = std::min(it->expiry - clock_, 1.0f);
        const int alpha = static_cast<int>(std::lround(static_cast<float>(hudAlpha) * a));
        const float h = font_->draw(r_, it->text, W_ * 0.2f, y, scale, rgba(colour, alpha), ui::kTextLeft | ui::kTextBottom | ui::kTextWrap,
                                    W_ * 0.6f, 0.8f, H_ * 0.48f);
        y -= h + H_ * 0.01f;
    }
    y = H_ * 0.45f;
    for (auto it = queueB_.rbegin(); it != queueB_.rend(); ++it) {
        if (it->fresh) {
            it->fresh = false;
            if (clock_ - queueBSound_ >= 2.0f) {
                queueBSound_ = clock_;
                sound_ = 0x1786;
            }
        }
        if (!canDraw) continue;
        const float a = std::min(it->expiry - clock_, 1.0f);
        const int alpha = static_cast<int>(std::lround(static_cast<float>(hudAlpha) * a));
        const float h = font_->draw(r_, it->text, W_ * 0.5f, y, scale, rgba(colour, alpha), ui::kTextCentre | ui::kTextBottom | ui::kTextWrap,
                                    W_ * 0.6f, 0.8f, H_ * 0.15f);
        y -= h + H_ * 0.01f;
    }
}

// FUN_004E3000: the corners of the use target's box on screen (the eight
// corners of its box projected, their least and greatest x and y), each
// drawn by FUN_004E1A80 as two filled bars in hudcolour at the HUD's
// alpha: one 30 x 6 (0x5EE418, 0x5EE49C) and one 6 x 24 (0x5F173C), in
// units of width / 1280. At the top-left corner (index 0) the bars run
// right and down from the point; the right corners (1, 3) end 6 to the
// right of it, the bottom ones (2, 3) 6 below it.
void GameHud::useCorners(const HudState& s) {
    if (!s.useBox) return;
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r_, static_cast<Uint8>(colour >> 16 & 0xFF), static_cast<Uint8>(colour >> 8 & 0xFF), static_cast<Uint8>(colour & 0xFF),
                           static_cast<Uint8>(std::clamp(hudAlpha, 0, 255)));
    const float bar = 30 * k_, thick = 6 * k_, side = 24 * k_;
    const float xs[2] = {s.useX0 * W_, s.useX1 * W_}, ys[2] = {s.useY0 * H_, s.useY1 * H_};
    for (int c = 0; c < 4; ++c) {
        const bool right = c == 1 || c == 3, bottom = c == 2 || c == 3;
        const float x = xs[right ? 1 : 0], y = ys[bottom ? 1 : 0];
        const SDL_FRect across{right ? x - (bar - thick) : x, y, bar, thick};
        const SDL_FRect down{x, bottom ? y - side : y + thick, thick, side};
        SDL_RenderFillRect(r_, &across);
        SDL_RenderFillRect(r_, &down);
    }
}

// FUN_004E6330 for each marker: off screen (behind, or outside the
// ellipse r^2 = 0.16 about the centre) the pointer sits on that ellipse
// turned towards the target; on screen the diamond at the target, scaled
// 1 to 20 m then down by 0.02 a metre (0.5 from 45 m), the pointer above it
// while it is nearer than 45 m and in sight, and the distance "%3.1f m".
void GameHud::markers(const HudState& s) {
    const int ha = hudAlpha;
    for (const auto& m : s.markers) {
        float dx = m.sx - 0.5f, dy = m.sy - 0.5f;
        if (m.behind || dx * dx + dy * dy > 0.16f) {
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-5f) { dx = 0; dy = 1; } else { dx /= len; dy /= len; }
            const float px = (0.5f + dx * 0.4f) * W_, py = (0.5f + dy * 0.4f) * H_;
            float angle = std::acos(std::clamp(-dy, -1.0f, 1.0f)); // from (0, -1)
            if (dx < 0) angle = -angle;
            rotated(px, py, "objective_marker_pointer", angle + kPi, m.rgb, ha);
            continue;
        }
        float k = m.distance < 20 ? 1.0f : 1.0f - (m.distance - 20) * 0.02f;
        if (m.distance >= 45) k = 0.5f;
        k = std::max(k, 0.5f);
        const float x = m.sx * W_, y = m.sy * H_;
        if (m.distance < 45 && m.lineOfSight) whole(x, y - k_ * k * 20, "objective_marker_pointer", kPixels | kCentreX | kCentreY, m.rgb, ha, k);
        whole(x, y, "objective_marker_diamond", kPixels | kCentreX | kCentreY, m.rgb, ha, k);
        if (font_ && font_->loaded()) {
            const float sc = k_ * k * 1.5f;
            const auto c = rgba(m.rgb, ha);
            font_->draw(r_, std::format("{:3.1f} m", m.distance), x + 10 * sc, y + 10 * sc, sc, c, ui::kTextLeft);
        }
    }
}

} // namespace jddvd
