#include "frontend/Menu.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace jddvd::frontend {
namespace {
// Layout in normalised coordinates (docs/FRONTEND.md, "List page"). The
// panel and title positions are the game's; the row spacing is ours until
// the game's layout constants are read (report 26).
constexpr float kPanelX0 = 0.06f, kPanelX1 = 0.94f, kPanelY0 = 0.067f, kPanelY1 = 0.932f;
constexpr float kHeaderH = 0.087f;
constexpr float kTitleY = kPanelY0 + kHeaderH * 0.5f;
constexpr float kFirstRowY = 0.215f, kRowStep = 0.058f;
constexpr float kLabelX = 0.10f, kValueX = 0.89f, kToggleX = 0.87f;
constexpr float kItemScale = 0.77f;
constexpr float kScanInterval = 8.0f, kScanSweep = 1.5f;
} // namespace

SDL_FColor argb(std::uint32_t c) {
    return {static_cast<float>((c >> 16) & 0xFF) / 255.0f, static_cast<float>((c >> 8) & 0xFF) / 255.0f,
            static_cast<float>(c & 0xFF) / 255.0f, static_cast<float>(c >> 24) / 255.0f};
}

void Ui::text(const ui::UiFont* f, const std::string& s, float nx, float ny, float k, std::uint32_t colour, unsigned flags, float alpha,
              float wrapWidth) const {
    if (!f) return;
    auto c = argb(colour);
    c.a *= alpha;
    if (!f->loaded()) {
        // No font in the data: SDL's debug font, so the menus still work.
        const float w = static_cast<float>(s.size()) * 8.0f;
        float px = x(nx), py = y(ny);
        if (flags & ui::kTextCentre) px -= w / 2;
        else if (flags & ui::kTextRight) px -= w;
        if (flags & ui::kTextVCentre) py -= 4;
        SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
        SDL_RenderDebugText(r, px, py, s.c_str());
        return;
    }
    f->draw(r, s, x(nx), y(ny), textScale(k), c, flags, wrapWidth * area.w);
}

bool Ui::sprite(const std::string& name, float nx, float ny, float kx, float ky, std::uint32_t colour, float alpha, SDL_FlipMode flip) const {
    ui::TextureCache::Sprite sp;
    if (!textures || !textures->sprite(name, sp)) return false;
    SDL_Texture* t = sp.texture;
    const float w = sp.w * spriteScale() * kx, h = sp.h * spriteScale() * ky;
    const SDL_FRect dst{x(nx) - w / 2, y(ny) - h / 2, w, h};
    const auto c = argb(colour);
    SDL_SetTextureColorModFloat(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaModFloat(t, c.a * alpha);
    SDL_RenderTextureRotated(r, t, &sp.src, &dst, 0.0, nullptr, flip);
    return true;
}

bool Ui::stretch(const std::string& name, float nx0, float ny0, float nx1, float ny1, std::uint32_t colour, float alpha) const {
    ui::TextureCache::Sprite sp;
    if (!textures || !textures->sprite(name, sp)) return false;
    SDL_Texture* t = sp.texture;
    const SDL_FRect dst{x(nx0), y(ny0), x(nx1) - x(nx0), y(ny1) - y(ny0)};
    const auto c = argb(colour);
    SDL_SetTextureColorModFloat(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaModFloat(t, c.a * alpha);
    SDL_RenderTexture(r, t, &sp.src, &dst);
    return true;
}

void Ui::fill(float nx0, float ny0, float nx1, float ny1, SDL_FColor c) const {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
    const SDL_FRect rect{x(nx0), y(ny0), x(nx1) - x(nx0), y(ny1) - y(ny0)};
    SDL_RenderFillRect(r, &rect);
}

void Ui::brackets(float nx0, float ny0, float nx1, float ny1, std::uint32_t colour, float alpha) const {
    auto c = argb(colour);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a * alpha);
    const float x0 = x(nx0), x1 = x(nx1), y0 = y(ny0), y1 = y(ny1);
    const float len = std::min({area.w * 0.02f, (x1 - x0) / 3, (y1 - y0) / 2});
    for (float o = 0; o < 2; ++o) {
        SDL_RenderLine(r, x0 + o, y0 + o, x0 + len, y0 + o);
        SDL_RenderLine(r, x0 + o, y0 + o, x0 + o, y0 + len);
        SDL_RenderLine(r, x1 - o, y0 + o, x1 - len, y0 + o);
        SDL_RenderLine(r, x1 - o, y0 + o, x1 - o, y0 + len);
        SDL_RenderLine(r, x0 + o, y1 - o, x0 + len, y1 - o);
        SDL_RenderLine(r, x0 + o, y1 - o, x0 + o, y1 - len);
        SDL_RenderLine(r, x1 - o, y1 - o, x1 - len, y1 - o);
        SDL_RenderLine(r, x1 - o, y1 - o, x1 - o, y1 - len);
    }
}

Page& MenuSystem::add(int id) {
    auto& p = pages_[id];
    p = std::make_unique<Page>();
    p->id = id;
    return *p;
}

Page* MenuSystem::page(int id) {
    auto it = pages_.find(id);
    return it == pages_.end() ? nullptr : it->second.get();
}

void MenuSystem::open(int id, bool asChild) {
    Page* p = page(id);
    if (!p) return;
    if (p != current_) p->parent = asChild ? current_ : (current_ ? current_->parent : nullptr);
    if (!current_) {
        current_ = p;
        if (p->onOpen) p->onOpen();
        p->focus = 0;
        p->scroll = 0;
        moveFocus(*p, 0);
        phase_ = Phase::In;
        t_ = 0;
        sound(sound::kOpen, 0.5f);
        return;
    }
    next_ = p;
    phase_ = Phase::Out;
}

void MenuSystem::back() {
    if (!current_ || transitioning()) return;
    if (current_->onBack) {
        sound(sound::kBack, 0.7f);
        current_->onBack();
        return;
    }
    if (!current_->parent) return;
    sound(sound::kBack, 0.7f);
    next_ = current_->parent;
    phase_ = Phase::Out;
}

void MenuSystem::closeAll() {
    next_ = nullptr;
    if (current_) phase_ = Phase::Out;
}

void MenuSystem::refresh() {
    if (!current_) return;
    const int n = static_cast<int>(rows(*current_).size());
    current_->focus = std::clamp(current_->focus, 0, std::max(0, n - 1));
    current_->scroll = std::clamp(current_->scroll, 0, std::max(0, n - kVisibleRows));
}

void MenuSystem::editText(const std::string& prompt, std::string* target, std::size_t maxLength, std::function<void()> done) {
    edit_ = {prompt, target, *target, maxLength, std::move(done)};
}

std::vector<const Item*> MenuSystem::rows(const Page& p) const {
    std::vector<const Item*> out;
    for (const auto& it : p.items) out.push_back(&it);
    if (!(p.layout & Page::kNoBackRow)) out.push_back(&backItem_);
    return out;
}

void MenuSystem::moveFocus(Page& p, int dir) {
    const auto r = rows(p);
    const int n = static_cast<int>(r.size());
    if (n == 0) return;
    int f = std::clamp(p.focus, 0, n - 1);
    if (dir == 0) {
        // Land on the first enabled row at or after the focus.
        while (f < n - 1 && !r[static_cast<std::size_t>(f)]->enabled) ++f;
    } else {
        int g = f + dir;
        while (g >= 0 && g < n && !r[static_cast<std::size_t>(g)]->enabled) g += dir;
        if (g < 0 || g >= n) return; // no wrap
        f = g;
    }
    p.focus = f;
    const int oldScroll = p.scroll;
    if (f < p.scroll) p.scroll = f;
    if (f >= p.scroll + kVisibleRows) p.scroll = f - kVisibleRows + 1;
    if (p.scroll != oldScroll) sound(sound::kScroll, 1.0f);
}

void MenuSystem::activate(Page& p, int row, int dir) {
    const auto r = rows(p);
    if (row < 0 || row >= static_cast<int>(r.size())) return;
    Item* it = const_cast<Item*>(r[static_cast<std::size_t>(row)]);
    if (!it->enabled) return;
    if (it->back) {
        if (dir == 0) back();
        return;
    }
    switch (it->type) {
    case Widget::Button:
        if (dir == 0 && it->action) it->action();
        break;
    case Widget::Toggle:
        if (it->flag) {
            *it->flag = !*it->flag;
            sound(sound::kChange, 1.0f);
            if (it->action) it->action();
        }
        break;
    case Widget::Value:
    case Widget::List: {
        if (!it->get || !it->set) break;
        const int cur = it->get();
        int v = cur + (dir == 0 ? 1 : dir);
        if (v > it->max) v = it->wrap ? 0 : it->max;
        if (v < 0) v = it->wrap ? it->max : 0;
        if (v != cur) {
            it->set(v);
            sound(sound::kChange, 1.0f);
            if (it->action) it->action();
        }
        break;
    }
    case Widget::TextEntry:
        if (dir == 0 && it->text) editText(it->prompt.empty() ? it->label : it->prompt, it->text, it->maxLength, it->action);
        break;
    }
}

void MenuSystem::key(SDL_Keycode k) {
    if (editing()) {
        if (k == SDLK_BACKSPACE && !edit_.buffer.empty()) {
            // drop one UTF-8 character
            std::size_t n = edit_.buffer.size() - 1;
            while (n > 0 && (static_cast<unsigned char>(edit_.buffer[n]) & 0xC0) == 0x80) --n;
            edit_.buffer.resize(n);
        } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
            *edit_.target = edit_.buffer;
            auto done = std::move(edit_.done);
            edit_ = {};
            sound(sound::kChange, 1.0f);
            if (done) done();
        } else if (k == SDLK_ESCAPE) {
            edit_ = {};
            sound(sound::kBack, 0.7f);
        }
        return;
    }
    if (!current_ || transitioning()) return;
    Page& p = *current_;
    if (p.key && p.key(k)) return;
    switch (k) {
    case SDLK_UP: moveFocus(p, -1); break;
    case SDLK_DOWN: moveFocus(p, 1); break;
    case SDLK_LEFT: activate(p, p.focus, -1); break;
    case SDLK_RIGHT: activate(p, p.focus, 1); break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE: activate(p, p.focus, 0); break;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE:
        if (p.backAllowed) back();
        break;
    default: break;
    }
}

float MenuSystem::rowY(int visibleIndex) const { return kFirstRowY + kRowStep * static_cast<float>(visibleIndex); }

int MenuSystem::rowAt(const Ui& ui, float px, float py) const {
    if (!current_ || current_->listHidden) return -1;
    const float ny = (py - ui.area.y) / ui.area.h, nx = (px - ui.area.x) / ui.area.w;
    if (nx < kPanelX0 || nx > kPanelX1) return -1;
    const auto r = rows(*current_);
    for (int i = 0; i < kVisibleRows; ++i) {
        const int row = current_->scroll + i;
        if (row >= static_cast<int>(r.size())) break;
        if (std::fabs(ny - rowY(i)) < kRowStep * 0.5f) return row;
    }
    return -1;
}

void MenuSystem::handleEvent(const SDL_Event& e, const Ui& ui) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        key(e.key.key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (editing()) {
            for (const char* s = e.text.text; *s; ++s) {
                if (ui::decodeUtf8(edit_.buffer).size() >= edit_.maxLength) break;
                edit_.buffer.push_back(*s);
            }
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        mouseX_ = e.motion.x;
        mouseY_ = e.motion.y;
        if (!editing() && current_ && !transitioning()) {
            const int row = rowAt(ui, mouseX_, mouseY_);
            const auto r = rows(*current_);
            if (row >= 0 && r[static_cast<std::size_t>(row)]->enabled) current_->focus = row;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (editing() || !current_ || transitioning()) break;
        if (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT) {
            const int row = rowAt(ui, e.button.x, e.button.y);
            if (row < 0) break;
            const auto r = rows(*current_);
            const Item* it = r[static_cast<std::size_t>(row)];
            int dir = 0;
            if (it->type == Widget::Value || it->type == Widget::List) {
                // the - and + buttons sit either side of the value
                const float nx = (e.button.x - ui.area.x) / ui.area.w;
                dir = (e.button.button == SDL_BUTTON_RIGHT || nx < 0.75f) ? -1 : 1;
            }
            activate(*current_, row, dir);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (current_ && !editing()) {
            const int n = static_cast<int>(rows(*current_).size());
            const int old = current_->scroll;
            current_->scroll = std::clamp(current_->scroll - (e.wheel.y > 0 ? 1 : e.wheel.y < 0 ? -1 : 0), 0, std::max(0, n - kVisibleRows));
            if (old != current_->scroll) sound(sound::kScroll, 1.0f);
        }
        break;
    default: break;
    }
}

void MenuSystem::update(float dt) {
    backItem_.label = backLabel;
    backItem_.back = true;
    idle_ += dt;
    if (phase_ == Phase::In) {
        t_ = std::min(1.0f, t_ + dt / kTransition);
        if (t_ >= 1.0f) phase_ = Phase::Idle;
    } else if (phase_ == Phase::Out) {
        t_ = std::max(0.0f, t_ - dt / kTransition);
        if (t_ <= 0.0f) {
            current_ = next_;
            next_ = nullptr;
            if (current_) {
                if (current_->onOpen) current_->onOpen();
                refresh();
                moveFocus(*current_, 0);
                phase_ = Phase::In;
                sound(sound::kOpen, 0.5f);
            } else {
                phase_ = Phase::Idle;
            }
        }
    }
    if (idle_ > kScanInterval + kScanSweep) idle_ = 0;
}

void MenuSystem::renderList(const Ui& ui, const Page& p, float alpha) const {
    ui.fill(kPanelX0, kPanelY0, kPanelX1, kPanelY1, {0.0f, 0.02f, 0.05f, 0.62f * alpha});
    auto head = argb(kItemColour);
    head.a = 0.16f * alpha;
    ui.fill(kPanelX0, kPanelY0, kPanelX1, kPanelY0 + kHeaderH, head);
    ui.brackets(kPanelX0, kPanelY0, kPanelX1, kPanelY1, kItemColour, alpha);
    ui.text(ui.titleFont, p.title, 0.5f, kTitleY, 1.0f, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);

    const auto r = rows(p);
    const bool valueColumn = p.layout & Page::kValueColumn;
    for (int i = 0; i < kVisibleRows; ++i) {
        const int row = p.scroll + i;
        if (row >= static_cast<int>(r.size())) break;
        const Item& it = *r[static_cast<std::size_t>(row)];
        const bool focused = row == p.focus;
        const std::uint32_t colour = !it.enabled ? kDisabledColour : focused ? kFocusColour : kItemColour;
        const float y = rowY(i);
        const bool left = valueColumn && !it.back;
        const float lx = left ? kLabelX : 0.5f;
        ui.text(ui.itemFont, it.label, lx, y, kItemScale, colour, (left ? ui::kTextLeft : ui::kTextCentre) | ui::kTextVCentre, alpha);
        float x0 = lx, x1 = lx;
        if (ui.itemFont && ui.itemFont->loaded()) {
            const float w = ui.itemFont->measure(it.label, ui.textScale(kItemScale)) / ui.area.w;
            if (left) x1 = lx + w;
            else { x0 = lx - w / 2; x1 = lx + w / 2; }
        }
        // values
        if (it.type == Widget::Toggle && it.flag) {
            const bool on = *it.flag;
            if (!ui.sprite(on ? "option_on.tga" : "option_off.tga", kToggleX, y, 1.0f, 1.0f, 0xFFFFFFFF, alpha))
                ui.text(ui.itemFont, on ? "[X]" : "[ ]", kValueX, y, kItemScale, colour, ui::kTextRight | ui::kTextVCentre, alpha);
            x1 = std::max(x1, kValueX);
        } else if ((it.type == Widget::Value || it.type == Widget::List) && it.get && it.valueText) {
            const std::string v = it.valueText(it.get());
            ui.text(ui.itemFont, v, kValueX, y, kItemScale, focused ? kFocusColour : 0xFFFFFFFF, ui::kTextRight | ui::kTextVCentre, alpha);
            if (focused && it.enabled) {
                float vw = 0.1f;
                if (ui.itemFont && ui.itemFont->loaded()) vw = ui.itemFont->measure(v, ui.textScale(kItemScale)) / ui.area.w;
                if (!ui.sprite("bird-button_-.tga", kValueX - vw - 0.025f, y, 1.0f, 1.36f, kItemColour, alpha))
                    ui.text(ui.itemFont, "<", kValueX - vw - 0.02f, y, kItemScale, kItemColour, ui::kTextRight | ui::kTextVCentre, alpha);
                if (!ui.sprite("bird-button_+.tga", kValueX + 0.025f, y, 1.0f, 1.36f, kItemColour, alpha))
                    ui.text(ui.itemFont, ">", kValueX + 0.01f, y, kItemScale, kItemColour, ui::kTextLeft | ui::kTextVCentre, alpha);
            }
            x1 = std::max(x1, kValueX);
        } else if (it.type == Widget::TextEntry && it.text && valueColumn) {
            ui.text(ui.itemFont, *it.text, kValueX, y, kItemScale, 0xFFFFFFFF, ui::kTextRight | ui::kTextVCentre, alpha);
            x1 = std::max(x1, kValueX);
        }
        if (it.rightText) {
            ui.text(ui.itemFont, it.rightText(), 0.887f, y, kItemScale, it.rightColour, ui::kTextRight | ui::kTextVCentre, alpha);
            x1 = std::max(x1, 0.887f);
        }
        if (focused && it.enabled) ui.brackets(x0 - 0.015f, y - kRowStep * 0.45f, x1 + 0.015f, y + kRowStep * 0.45f, kItemColour, alpha);
    }
    // scroll indicators
    if (p.scroll > 0 && !ui.sprite("bird-Arrow.tga", 0.5f, rowY(0) - kRowStep * 0.8f, 1.0f, 1.0f, kItemColour, alpha))
        ui.text(ui.itemFont, "^", 0.5f, rowY(0) - kRowStep * 0.8f, kItemScale, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
    if (p.scroll + kVisibleRows < static_cast<int>(r.size()) &&
        !ui.sprite("bird-Arrow.tga", 0.5f, rowY(kVisibleRows) - kRowStep * 0.2f, 1.0f, 1.0f, kItemColour, alpha, SDL_FLIP_VERTICAL))
        ui.text(ui.itemFont, "v", 0.5f, rowY(kVisibleRows) - kRowStep * 0.2f, kItemScale, kItemColour, ui::kTextCentre | ui::kTextVCentre, alpha);
}

void MenuSystem::renderEdit(const Ui& ui) const {
    ui.fill(0, 0, 1, 1, {0, 0, 0, 0.4f});
    if (!ui.sprite("large_box.tga", 0.5f, 0.525f, 1.5f, 2.04f, 0xBBFFFFFF)) {
        ui.fill(0.2f, 0.42f, 0.8f, 0.63f, {0.0f, 0.03f, 0.07f, 0.9f});
        ui.brackets(0.2f, 0.42f, 0.8f, 0.63f, kItemColour, 1.0f);
    }
    ui.sprite("text_entry_insert.tga", 0.5f, 0.57f, 1.5f, 2.04f, 0xBBFFFFFF);
    ui.text(ui.titleFont, edit_.prompt, 0.5f, 0.47f, 1.0f, kItemColour, ui::kTextCentre | ui::kTextVCentre);
    const bool caret = std::fmod(ui.time, 1.0f) < 0.5f;
    // keep the end of a long name visible: clip to 0.245..0.755
    const float scale = ui.textScale(kItemScale);
    std::string shown = edit_.buffer;
    if (ui.itemFont && ui.itemFont->loaded())
        while (!shown.empty() && ui.itemFont->measure(shown + "|", scale) > 0.51f * ui.area.w) {
            std::size_t cut = 1;
            while (cut < shown.size() && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) ++cut;
            shown.erase(0, cut);
        }
    ui.text(ui.itemFont, shown + (caret ? "|" : ""), 0.245f, 0.545f, kItemScale, kItemColour, ui::kTextLeft | ui::kTextVCentre);
}

void MenuSystem::render(const Ui& ui) const {
    if (current_) {
        const float alpha = phase_ == Phase::Idle ? 1.0f : t_;
        if (!current_->listHidden) renderList(ui, *current_, alpha);
        if (current_->draw) current_->draw(ui, alpha);
    }
    // the transition line sweeps the screen while a page comes and goes; the
    // scan line sweeps it now and then when idle
    if (phase_ != Phase::Idle) {
        if (!ui.stretch("transition_line.tga", -0.025f, t_ - 0.012f, 1.025f, t_ + 0.012f, 0xFFFFFFFF))
            ui.fill(0, t_ - 0.002f, 1, t_ + 0.002f, {1, 1, 1, 0.6f});
    } else if (current_ && idle_ > kScanInterval) {
        const float sy = (idle_ - kScanInterval) / kScanSweep;
        if (!ui.stretch("scan_line.tga", 0.0f, sy - 0.01f, 1.0f, sy + 0.01f, 0x80FFFFFF))
            ui.fill(0, sy - 0.001f, 1, sy + 0.001f, {0.3f, 0.78f, 1.0f, 0.25f});
    }
    if (editing()) renderEdit(ui);
}

} // namespace jddvd::frontend
