#include "frontend/UiFont.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/SpriteAtlas.hpp"
#include "formats/image/Image.hpp"

#include <algorithm>
#include <exception>
#include <optional>
#include <utility>
#include <vector>

namespace jddvd::ui {

TextureCache::~TextureCache() {
    for (auto& [name, t] : cache_)
        if (t) SDL_DestroyTexture(t);
}

SDL_Texture* TextureCache::get(std::string_view name) {
    const auto key = asura::ResourceIndex::normalize(name);
    if (auto it = cache_.find(key); it != cache_.end()) return it->second;
    SDL_Texture* tex = nullptr;
    const asura::ResourceEntry* e = index_.find(name);
    if (!e) {
        if (byFileName_.empty())
            for (const auto& r : index_.entries())
                if (r.isTexture()) {
                    const auto n = asura::ResourceIndex::normalize(r.name);
                    byFileName_.emplace(n.substr(n.find_last_of('\\') + 1), &r);
                }
        auto file = key.substr(key.find_last_of('\\') + 1);
        auto it = byFileName_.find(file);
        if (it == byFileName_.end() && file.find('.') != std::string::npos) {
            const auto stem = file.substr(0, file.find_last_of('.'));
            for (const char* ext : {".dds", ".tga", ".bmp"})
                if ((it = byFileName_.find(stem + ext)) != byFileName_.end()) break;
        }
        if (it != byFileName_.end()) e = it->second;
    }
    std::optional<std::vector<std::byte>> data;
    if (e) data = asura::ResourceIndex::readData(*e);
    if (!data && !root_.empty()) {
        std::string rel = std::string(name);
        std::replace(rel.begin(), rel.end(), '\\', '/');
        while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
        for (const auto& candidate : {"graphics/" + rel, rel})
            if (auto p = fs::resolveCaseInsensitive(root_, candidate)) {
                data = fs::readFile(*p);
                if (data) break;
            }
    }
    {
        if (data) {
            try {
                const auto img = image::decodeAuto(*data);
                tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                        static_cast<int>(img.width), static_cast<int>(img.height));
                if (tex) {
                    SDL_UpdateTexture(tex, nullptr, img.rgba.data(), static_cast<int>(img.width * 4));
                    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                }
            } catch (const std::exception& ex) {
                log::warn("texture {}: {}", name, ex.what());
            }
        }
    }
    if (!tex) log::debug("ui: no texture '{}'", name);
    cache_.emplace(key, tex);
    return tex;
}

bool TextureCache::sprite(std::string_view name, Sprite& out) {
    auto lower = [](std::string_view v) {
        std::string l(v);
        for (auto& c : l) c = static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
        return l;
    };
    if (!atlasesRead_) {
        atlasesRead_ = true;
        std::size_t atlases = 0;
        for (const auto& e : index_.chunks()) {
            if (e.chunkTag != "TTXT") continue;
            auto data = asura::ResourceIndex::readData(e);
            if (!data) continue;
            try {
                const auto a = asura::decodeTTXT(*data);
                ++atlases;
                for (const auto& sp : a.sprites)
                    atlasCells_.emplace(lower(sp.name), AtlasCell{a.texture, sp.u0, sp.v0, sp.u1, sp.v1, sp.width, sp.height});
            } catch (const std::exception& ex) {
                log::warn("sprite atlas in {}: {}", e.container.filename().string(), ex.what());
            }
        }
        log::info("ui: {} sprites in {} atlases", atlasCells_.size(), atlases);
    }
    if (auto it = atlasCells_.find(lower(name)); it != atlasCells_.end()) {
        const auto& c = it->second;
        if (SDL_Texture* t = get(c.texture)) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(t, &tw, &th);
            out.texture = t;
            out.src = SDL_FRect{c.u0 * tw, c.v0 * th, (c.u1 - c.u0) * tw, (c.v1 - c.v0) * th};
            out.w = (c.u1 - c.u0) * c.width;
            out.h = (c.v1 - c.v0) * c.height;
            return true;
        }
    }
    SDL_Texture* t = get(name);
    if (!t) return false;
    float tw = 0, th = 0;
    SDL_GetTextureSize(t, &tw, &th);
    out.texture = t;
    out.src = SDL_FRect{0, 0, tw, th};
    out.w = tw;
    out.h = th;
    return true;
}

std::u32string decodeUtf8(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        int extra = 0;
        char32_t cp = 0;
        if (c < 0x80) { cp = c; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { out.push_back(0xFFFD); ++i; continue; }
        if (i + static_cast<std::size_t>(extra) >= s.size()) { // truncated sequence
            out.push_back(0xFFFD);
            break;
        }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const auto cc = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { out.push_back(0xFFFD); ++i; continue; }
        out.push_back(cp);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}

bool UiFont::load(const asura::Font& font, TextureCache& textures) {
    font_ = font;
    texture_ = textures.get(font.texture);
    if (!texture_) log::warn("font {}: texture {} not found", font.name, font.texture);
    return texture_ != nullptr;
}

const asura::Glyph* UiFont::glyph(char32_t c, unsigned flags) const {
    if ((flags & kTextUpper) && c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c == 0 || c < font_.firstChar || c > font_.lastChar) return nullptr;
    const auto i = static_cast<std::size_t>(c - font_.firstChar);
    return i < font_.glyphs.size() ? &font_.glyphs[i] : nullptr;
}

float UiFont::lineWidth(std::u32string_view line, float scale, unsigned flags) const {
    float w = 0;
    for (char32_t c : line)
        if (const auto* g = glyph(c, flags)) w += g->width * scale;
    return w;
}

namespace {
// Splits on '\n' and, with a width, at the last space that still fits.
std::vector<std::u32string> layoutLines(const std::u32string& text, float maxWidth,
                                        const auto& widthOf) {
    std::vector<std::u32string> lines;
    std::u32string cur;
    auto flush = [&] { lines.push_back(cur); cur.clear(); };
    for (char32_t c : text) {
        if (c == U'\n') { flush(); continue; }
        cur.push_back(c);
        if (maxWidth > 0 && widthOf(cur) > maxWidth) {
            const auto sp = cur.find_last_of(U" -");
            if (sp != std::u32string::npos && sp > 0) {
                std::u32string rest = cur.substr(sp + 1);
                cur.resize(cur[sp] == U'-' ? sp + 1 : sp);
                flush();
                cur = std::move(rest);
            } else if (cur.size() > 1) {
                const char32_t last = cur.back();
                cur.pop_back();
                flush();
                cur.push_back(last);
            }
        }
    }
    lines.push_back(cur);
    return lines;
}
} // namespace

float UiFont::measure(std::string_view utf8, float scale, unsigned flags) const {
    float w = 0;
    for (const auto& line : layoutLines(decodeUtf8(utf8), 0, [](const std::u32string&) { return 0.0f; }))
        w = std::max(w, lineWidth(line, scale, flags));
    return w;
}

float UiFont::height(std::string_view utf8, float scale, unsigned flags, float wrapWidth, float lineStep) const {
    const auto lines = layoutLines(decodeUtf8(utf8), (flags & kTextWrap) ? wrapWidth : 0,
                                   [&](const std::u32string& s) { return lineWidth(s, scale, flags); });
    return lineHeight(scale) * (1.0f + lineStep * static_cast<float>(lines.size() - 1));
}

float UiFont::draw(SDL_Renderer* r, std::string_view utf8, float x, float y, float scale, SDL_FColor colour,
                   unsigned flags, float wrapWidth, float lineStep, float clipTop) const {
    const float lh = lineHeight(scale);
    const auto lines = layoutLines(decodeUtf8(utf8), (flags & kTextWrap) ? wrapWidth : 0,
                                   [&](const std::u32string& s) { return lineWidth(s, scale, flags); });
    const float total = lh * (1.0f + lineStep * static_cast<float>(lines.size() - 1));
    if (flags & kTextBottom) y -= total;
    else if (flags & kTextVCentre) y -= total * 0.5f;
    if (!texture_ || font_.textureWidth == 0 || font_.textureHeight == 0) return total;

    std::vector<SDL_Vertex> verts;
    std::vector<int> idx;
    const float tw = static_cast<float>(font_.textureWidth), th = static_cast<float>(font_.textureHeight);
    for (const auto& line : lines) {
        if (y + lh < clipTop) {
            y += lh * lineStep;
            continue;
        }
        float pen = x;
        const float w = lineWidth(line, scale, flags);
        if (flags & kTextCentre) pen -= w * 0.5f;
        else if (flags & kTextRight) pen -= w;
        for (char32_t c : line) {
            const auto* g = glyph(c, flags);
            if (!g) continue;
            const float gw = g->width * scale;
            const float u0 = g->u, v0 = g->v, u1 = g->u + g->width / tw, v1 = g->v + font_.lineHeight / th;
            const int base = static_cast<int>(verts.size());
            verts.push_back({{pen, y}, colour, {u0, v0}});
            verts.push_back({{pen + gw, y}, colour, {u1, v0}});
            verts.push_back({{pen + gw, y + lh}, colour, {u1, v1}});
            verts.push_back({{pen, y + lh}, colour, {u0, v1}});
            for (int k : {0, 1, 2, 0, 2, 3}) idx.push_back(base + k);
            pen += gw;
        }
        y += lh * lineStep;
    }
    if (!verts.empty())
        SDL_RenderGeometry(r, texture_, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
    return total;
}

} // namespace jddvd::ui
