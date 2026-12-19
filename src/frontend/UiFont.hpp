#pragma once
// Bitmap text in the style of the original front end.
//
// Behaviour taken from Dredd.exe (docs/FRONTEND.md, "Text"):
// - a glyph is a quad one full line tall: width = glyph.width * scale,
//   height = lineHeight * scale; texture rectangle from (u, v) to
//   (u + width / texW, v + lineHeight / texH), with texW/texH the font's
//   nominal size (512) whatever the size of the texture itself;
// - the pen advances by the glyph width (plus a spacing that is 0 in every
//   case we can check);
// - characters without a glyph are skipped (no quad, no advance);
// - menus scale text with the screen: scale = screen width * 0.001.

#include "formats/asura/Chunks.hpp"
#include "formats/asura/ResourceIndex.hpp"

#include <SDL3/SDL.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace jddvd::ui {

// Text flags, numbered as in the original (only the ones we use).
enum TextFlags : unsigned {
    kTextLeft = 0,
    kTextCentre = 0x4,
    kTextRight = 0x8,
    kTextBottom = 0x20,
    kTextVCentre = 0x40,
    kTextWrap = 0x80,     // wrap to the width passed to draw()
    kTextUpper = 0x200,
};

// Textures by resource name, uploaded once.
class TextureCache {
public:
    TextureCache(SDL_Renderer* renderer, const asura::ResourceIndex& index) : renderer_(renderer), index_(index) {}
    ~TextureCache();
    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    // nullptr when the game data has no such texture (the caller draws a
    // stand-in). Looks up the resource by name, then by file name alone
    // (the menus name their sprites without a folder), then as a loose
    // file under the data folder.
    SDL_Texture* get(std::string_view name);
    // A named sprite: a sprite of a TTXT atlas (the menus' sprites, such as
    // "bird-Arrow-left.tga", are cells of graphics/frontend/menus.asr's
    // atlas, which the original finds by the name's hash, 0x46B2E0), else a
    // whole texture of that name. `src` is the cell in pixels; w and h its
    // size on the original's reference screen.
    struct Sprite {
        SDL_Texture* texture = nullptr;
        SDL_FRect src{};
        float w = 0, h = 0;
    };
    bool sprite(std::string_view name, Sprite& out);
    void setDataRoot(std::filesystem::path root) { root_ = std::move(root); }
    [[nodiscard]] SDL_Renderer* renderer() const { return renderer_; }
    [[nodiscard]] const asura::ResourceIndex& index() const { return index_; }

private:
    SDL_Renderer* renderer_;
    const asura::ResourceIndex& index_;
    std::filesystem::path root_;
    std::unordered_map<std::string, SDL_Texture*> cache_;
    std::unordered_map<std::string, const asura::ResourceEntry*> byFileName_; // built on first use
    struct AtlasCell {
        std::string texture;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0, width = 0, height = 0;
    };
    std::unordered_map<std::string, AtlasCell> atlasCells_; // lower-case sprite name -> cell
    bool atlasesRead_ = false;
};

class UiFont {
public:
    UiFont() = default;
    // The FONT chunk and its texture page from the game data.
    bool load(const asura::Font& font, TextureCache& textures);
    [[nodiscard]] bool loaded() const { return texture_ != nullptr; }

    [[nodiscard]] float lineHeight(float scale) const { return font_.lineHeight * scale; }
    // Width of the widest line of `utf8`, in pixels.
    [[nodiscard]] float measure(std::string_view utf8, float scale, unsigned flags = 0) const;
    // The height draw() would return, drawing nothing.
    [[nodiscard]] float height(std::string_view utf8, float scale, unsigned flags = 0, float wrapWidth = 0, float lineStep = 1.0f) const;
    // Draws at pixel position (x, y), aligned by `flags`. `wrapWidth` > 0
    // with kTextWrap breaks lines at spaces. Each line after the first
    // starts `lineStep` line heights below the one before (the original's
    // FUN_00418930 takes this as a parameter: 0.8 for the HUD text queues,
    // 1 elsewhere). A line wholly above `clipTop` is not drawn (the
    // original draws only the lines that reach into its text rectangle).
    // Returns the height laid out: one line height plus a step for each
    // further line.
    float draw(SDL_Renderer* r, std::string_view utf8, float x, float y, float scale, SDL_FColor colour,
               unsigned flags = 0, float wrapWidth = 0, float lineStep = 1.0f, float clipTop = -1e30f) const;

private:
    [[nodiscard]] const asura::Glyph* glyph(char32_t c, unsigned flags) const;
    [[nodiscard]] float lineWidth(std::u32string_view line, float scale, unsigned flags) const;

    asura::Font font_;
    SDL_Texture* texture_ = nullptr;
};

// UTF-8 to code points (invalid bytes become U+FFFD).
std::u32string decodeUtf8(std::string_view s);

} // namespace jddvd::ui
