#pragma once
// The front end's menu system, rebuilt from the behaviour of Dredd.exe's
// (docs/FRONTEND.md): list pages of at most 11 rows with an automatic Back
// row, five widget types (button, toggle, text entry, numeric value, list of
// names), a parent per page for Back, 0.75 s transitions with a sweeping
// line, the dark panel with corner brackets, and the same colours and
// interface sounds.

#include "frontend/UiFont.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace jddvd::frontend {

// Colours from the original (ARGB in the game; SDL_FColor here).
SDL_FColor argb(std::uint32_t c);
constexpr std::uint32_t kItemColour = 0xFF4DC7FF;     // normal rows and titles
constexpr std::uint32_t kFocusColour = 0xFFFFFFFF;    // the focused row
constexpr std::uint32_t kDisabledColour = 0x99888888; // greyed rows
constexpr std::uint32_t kKeyNameColour = 0xFFF1FD35;  // key names on the bindings page

// Interface sounds (ids in the game's sound banks) and their volumes.
namespace sound {
constexpr std::uint32_t kBack = 0x7D1, kChange = 0x7D3, kAmbience = 0x7D4, kOpen = 0x7D5, kStart = 0x7D7, kScroll = 0xFF2;
}

// Drawing context: the 4:3 area the menus are laid out in (normalised
// coordinates 0..1 map onto it), the two fonts and the textures.
struct Ui {
    SDL_Renderer* r = nullptr;
    ui::TextureCache* textures = nullptr;
    const ui::UiFont* itemFont = nullptr;  // Dredd1_28
    const ui::UiFont* titleFont = nullptr; // Dredd1_24_Outline
    SDL_FRect area{};
    float time = 0;
    [[nodiscard]] float x(float nx) const { return area.x + nx * area.w; }
    [[nodiscard]] float y(float ny) const { return area.y + ny * area.h; }
    // Text scale: the game scales text with the screen width (x 0.001).
    [[nodiscard]] float textScale(float k = 1.0f) const { return area.w * 0.001f * k; }
    // Sprite size: texture pixels at 640 wide, scaled with the screen.
    [[nodiscard]] float spriteScale() const { return area.w / 640.0f; }
    void text(const ui::UiFont* f, const std::string& s, float nx, float ny, float k, std::uint32_t colour, unsigned flags, float alpha = 1.0f,
              float wrapWidth = 0) const;
    // A texture centred on (nx, ny), at scale `k` of its natural size; false
    // when the game data has no such texture.
    bool sprite(const std::string& name, float nx, float ny, float kx, float ky, std::uint32_t colour, float alpha = 1.0f,
                SDL_FlipMode flip = SDL_FLIP_NONE) const;
    // A texture stretched over a rectangle.
    bool stretch(const std::string& name, float nx0, float ny0, float nx1, float ny1, std::uint32_t colour, float alpha = 1.0f) const;
    void fill(float nx0, float ny0, float nx1, float ny1, SDL_FColor c) const;
    void brackets(float nx0, float ny0, float nx1, float ny1, std::uint32_t colour, float alpha) const;
};

enum class Widget { Button, Toggle, TextEntry, Value, List };

struct Item {
    std::string label;
    Widget type = Widget::Button;
    bool enabled = true;
    std::function<void()> action;            // button: activate; others: after the value changed
    bool* flag = nullptr;                    // toggle
    std::function<int()> get;                // value/list: current index
    std::function<void(int)> set;            // value/list: store an index
    int max = 0;                             // value/list: highest index
    bool wrap = false;
    std::function<std::string(int)> valueText; // value/list: text for an index
    std::string* text = nullptr;             // text entry
    std::size_t maxLength = 32;
    std::string prompt;                      // text entry popup title
    std::function<std::string()> rightText;  // drawn right-aligned (key names)
    std::uint32_t rightColour = kKeyNameColour;
    bool back = false;                       // the automatic Back row
};

struct Page {
    enum Layout : unsigned { kValueColumn = 1, kNoBackRow = 2 };
    int id = -1;
    std::string title;
    std::vector<Item> items;
    unsigned layout = 0;
    bool backAllowed = true;                       // Escape goes back
    std::function<void()> onOpen;                  // before the page is shown
    std::function<void()> onBack;                  // instead of returning to the parent
    // Custom pages (level select, credits, title): drawn instead of / after
    // the list, and given keys first (return true when used).
    std::function<void(const Ui&, float alpha)> draw;
    std::function<bool(SDL_Keycode)> key;
    bool listHidden = false;                       // draw() replaces the panel and rows
    // state
    Page* parent = nullptr;
    int focus = 0, scroll = 0;
};

class MenuSystem {
public:
    static constexpr int kVisibleRows = 11;
    static constexpr float kTransition = 0.75f;

    std::function<void(std::uint32_t id, float volume)> playSound;
    std::string backLabel = "Back";

    Page& add(int id);
    Page* page(int id);
    // Goes to page `id` after the current one has transitioned out; Back on
    // it returns to the current page (with `asChild`), else to its parent's.
    void open(int id, bool asChild = true);
    void back();
    void closeAll();
    [[nodiscard]] Page* current() const { return current_; }
    [[nodiscard]] bool active() const { return current_ != nullptr || next_ != nullptr; }
    [[nodiscard]] bool transitioning() const { return phase_ != Phase::Idle; }
    // Rebuilds the rows of the current page (after its data changed).
    void refresh();

    // Text entry popup over the current page.
    void editText(const std::string& prompt, std::string* target, std::size_t maxLength, std::function<void()> done);
    [[nodiscard]] bool editing() const { return edit_.target != nullptr; }

    void handleEvent(const SDL_Event& e, const Ui& ui);
    void update(float dt);
    void render(const Ui& ui) const;

private:
    enum class Phase { Idle, Out, In };
    [[nodiscard]] std::vector<const Item*> rows(const Page& p) const;
    void activate(Page& p, int row, int dir);
    void moveFocus(Page& p, int dir);
    void key(SDL_Keycode k);
    void sound(std::uint32_t id, float volume) const { if (playSound) playSound(id, volume); }
    [[nodiscard]] int rowAt(const Ui& ui, float px, float py) const;
    void renderList(const Ui& ui, const Page& p, float alpha) const;
    void renderEdit(const Ui& ui) const;
    [[nodiscard]] float rowY(int visibleIndex) const;

    std::map<int, std::unique_ptr<Page>> pages_;
    Page* current_ = nullptr;
    Page* next_ = nullptr;
    Phase phase_ = Phase::Idle;
    float t_ = 0;      // transition progress 0..1
    float idle_ = 0;   // time since the last scan-line sweep
    Item backItem_;
    struct Edit {
        std::string prompt;
        std::string* target = nullptr;
        std::string buffer;
        std::size_t maxLength = 0;
        std::function<void()> done;
    } edit_;
    float mouseX_ = -1, mouseY_ = -1;
};

} // namespace jddvd::frontend
