#pragma once
// A software rasterizer for the level view: perspective-correct textured
// triangles with a depth buffer and alpha-tested cut-outs, drawn by several
// threads (one horizontal band of the screen each).
//
// It replaces the browser's painter's sort, which drew whole triangles back
// to front with affine textures: wrong overlaps, warped textures, and faces
// that showed through each other. Being plain C++ it runs and is tested the
// same on every platform, without shaders.

#include "formats/image/Image.hpp"

#include <cstdint>
#include <vector>

namespace jddvd::render {

// A texture in 0xAARRGGBB pixels. `cutout`: alpha holds holes (fences,
// grilles, foliage) and pixels under half alpha are not drawn. Otherwise the
// alpha channel is ignored: most of the game's textures keep a gloss or
// environment-map mask there, which must not make the surface see-through.
struct Texture {
    int width = 0, height = 0;          // level 0
    std::vector<std::uint32_t> pixels;  // every mip level, level 0 first
    struct Level { int width, height; std::size_t offset; };
    std::vector<Level> levels;          // halved down to 1x1 (box filter)
    bool cutout = false;
    // Blended by its alpha, as the original draws materials with flag 2
    // (MTRL): alpha test "greater than 10" (of 255), then source alpha over
    // what is behind, without writing depth. Drawn after every opaque
    // triangle, in the order queued: queue them back to front.
    bool alphaBlend = false;
    // Added to what is behind, scaled by the texel's alpha (no depth
    // write), drawn with the blended triangles: the original's blend mode 5
    // (source alpha, one), used by beams (docs/CUTSCENES.md, event 9) and
    // particles (docs/EFFECTS.md).
    bool additive = false;
    // With additive: a depth-only pass first (queued with the opaque
    // triangles), so only the nearest surface of the model glows, as the
    // original draws its "ethereal" models (0x569D90: blend mode 7, zero
    // and one, then mode 5, source alpha and one).
    bool depthPrepass = false;
    // Clamp at the edges instead of tiling (sky box faces: wrapping
    // bilinear filtering bleeds the opposite edge into every seam).
    bool clampEdges = false;
};

// Converts an image, builds its mip levels, and decides from its alpha
// whether it is a cut-out: at least 2% of its pixels nearly transparent and
// almost no alpha in between. Drawing filters bilinearly within the mip
// level that fits the distance, as the game's "bilinear" setting does.
Texture makeTexture(const image::Image& img);

// A corner in view space (x right, y up, z forward, in level units) with
// texture coordinates and a colour (1 = the texture as is; up to 2 brightens).
// sr, sg, sb: a gloss colour added per pixel times the texel's alpha (the
// model pixel shader's second term; 0 for everything else).
struct Vertex {
    float x = 0, y = 0, z = 0;
    float u = 0, v = 0;
    float r = 1, g = 1, b = 1;
    float sr = 0, sg = 0, sb = 0;
};

class Rasterizer {
public:
    // Frame size in pixels; contents are undefined until clear().
    void resize(int width, int height);
    [[nodiscard]] int width() const { return width_; }
    [[nodiscard]] int height() const { return height_; }
    // Projection: screen x = cx + x / z * focal, y = cy - y / z * focal.
    // Geometry nearer than nearZ is clipped.
    void setProjection(float focal, float cx, float cy, float nearZ);

    void clear(std::uint32_t argb);
    // Queues a triangle (clipped to the near plane here); nothing is drawn
    // until flush(). A null texture draws the vertex colour.
    void draw(const Vertex& a, const Vertex& b, const Vertex& c, const Texture* texture);
    // Draws every queued triangle with `threads` workers (1 = this thread).
    void flush(int threads);

    [[nodiscard]] const std::uint32_t* pixels() const { return colour_.data(); }
    // 1/z at a pixel (0 = nothing drawn), for tests.
    [[nodiscard]] float depthAt(int x, int y) const { return depth_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)]; }
    [[nodiscard]] std::size_t queued() const { return tris_.size() + blendTris_.size(); }

private:
    // A projected corner: screen position and everything else divided by z,
    // so it can be interpolated linearly on screen.
    struct Screen {
        float x, y, w; // w = 1/z
        float uw, vw, rw, gw, bw;
        float srw, sgw, sbw;
    };
    struct Tri {
        Screen p[3];
        const Texture* texture;
        float minY, maxY;
        bool gloss = false;
        bool depthOnly = false; // writes depth, no colour (the prepass)
    };
    void project(const Vertex& v, Screen& out) const;
    void rasterize(const Tri& t, int rowBegin, int rowEnd);

    int width_ = 0, height_ = 0;
    float focal_ = 1, cx_ = 0, cy_ = 0, nearZ_ = 0.05f;
    std::vector<std::uint32_t> colour_;
    std::vector<float> depth_;
    std::vector<Tri> tris_;
    std::vector<Tri> blendTris_; // alpha-blended, drawn after tris_
};

} // namespace jddvd::render
