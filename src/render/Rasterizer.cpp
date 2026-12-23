#include "render/Rasterizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <utility>

namespace jddvd::render {

Texture makeTexture(const image::Image& img) {
    Texture t;
    t.width = static_cast<int>(img.width);
    t.height = static_cast<int>(img.height);
    const std::size_t n = static_cast<std::size_t>(img.width) * img.height;
    t.pixels.resize(n);
    std::size_t clear = 0, between = 0;
    for (std::size_t i = 0; i < n && i * 4 + 3 < img.rgba.size(); ++i) {
        const std::uint32_t r = img.rgba[i * 4], g = img.rgba[i * 4 + 1], b = img.rgba[i * 4 + 2], a = img.rgba[i * 4 + 3];
        t.pixels[i] = a << 24 | r << 16 | g << 8 | b;
        if (a < 32) ++clear;
        else if (a < 224) ++between;
    }
    // Holes, but hardly any soft alpha: a cut-out. Smooth alpha everywhere
    // is a mask for lighting effects, not transparency, and so is an alpha
    // channel that is clear almost everywhere (an unused channel, such as
    // X8R8G8B8's: ours, until the materials' own flags are traced).
    t.cutout = n > 0 && clear * 50 >= n && between * 10 < clear && clear * 20 < n * 19;
    // mip levels: each pixel the average of a 2x2 block of the level above
    t.levels.push_back({t.width, t.height, 0});
    while (n > 0 && (t.levels.back().width > 1 || t.levels.back().height > 1)) {
        const auto src = t.levels.back();
        const int w = std::max(1, src.width / 2), h = std::max(1, src.height / 2);
        const std::size_t off = t.pixels.size();
        t.pixels.resize(off + static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                std::uint32_t sum[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; ++k) {
                    const int sx = std::min(src.width - 1, x * 2 + (k & 1)), sy = std::min(src.height - 1, y * 2 + (k >> 1));
                    const std::uint32_t p = t.pixels[src.offset + static_cast<std::size_t>(sy) * static_cast<std::size_t>(src.width) + static_cast<std::size_t>(sx)];
                    for (int c = 0; c < 4; ++c) sum[c] += (p >> (c * 8)) & 0xFF;
                }
                std::uint32_t out = 0;
                for (int c = 0; c < 4; ++c) out |= ((sum[c] + 2) / 4) << (c * 8);
                t.pixels[off + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] = out;
            }
        t.levels.push_back({w, h, off});
    }
    return t;
}

namespace {

// log2 of a positive float, to about 0.09: plenty to pick a mip level.
inline float fastLog2(float x) {
    std::uint32_t bits;
    std::memcpy(&bits, &x, 4);
    const float exponent = static_cast<float>(static_cast<int>(bits >> 23 & 0xFF) - 127);
    bits = (bits & 0x007FFFFF) | 0x3F800000; // mantissa in [1, 2)
    float m;
    std::memcpy(&m, &bits, 4);
    return exponent + (m - 1.0f);
}

constexpr float kEdgeSlack = 1e-4f; // in barycentric units

inline int wrap(int i, int n, bool pow2) { return pow2 ? (i & (n - 1)) : ((i % n) + n) % n; }
inline int clampIndex(int i, int n) { return std::clamp(i, 0, n - 1); }

// Floor of x * 256 as an integer (8 bits of fraction), without a call.
inline int floorFixed8(float x) {
    const float f = x * 256.0f;
    const auto i = static_cast<int>(f);
    return static_cast<float>(i) > f ? i - 1 : i;
}

// Bilinear sample of one mip level, wrapping (or clamped); 0xAARRGGBB.
// Integer weights of 1/256, two channels at a time: the same filter as
// before at a fraction of the cost.
inline std::uint32_t sample(const Texture& t, const Texture::Level& lv, float u, float v) {
    const int fx = floorFixed8(u * static_cast<float>(lv.width) - 0.5f), fy = floorFixed8(v * static_cast<float>(lv.height) - 0.5f);
    const int ix = fx >> 8, iy = fy >> 8;
    const auto wx = static_cast<std::uint32_t>(fx & 0xFF), wy = static_cast<std::uint32_t>(fy & 0xFF);
    int x0, x1, y0, y1;
    if (t.clampEdges) {
        x0 = clampIndex(ix, lv.width); x1 = clampIndex(ix + 1, lv.width);
        y0 = clampIndex(iy, lv.height); y1 = clampIndex(iy + 1, lv.height);
    } else {
        const bool pow2 = (lv.width & (lv.width - 1)) == 0 && (lv.height & (lv.height - 1)) == 0;
        x0 = wrap(ix, lv.width, pow2); x1 = wrap(ix + 1, lv.width, pow2);
        y0 = wrap(iy, lv.height, pow2); y1 = wrap(iy + 1, lv.height, pow2);
    }
    const std::uint32_t* base = t.pixels.data() + lv.offset;
    const auto row0 = base + static_cast<std::size_t>(y0) * static_cast<std::size_t>(lv.width);
    const auto row1 = base + static_cast<std::size_t>(y1) * static_cast<std::size_t>(lv.width);
    const auto lerp = [](std::uint32_t a, std::uint32_t b, std::uint32_t w) {
        const std::uint32_t iw = 256 - w;
        const std::uint32_t rb = ((a & 0x00FF00FFu) * iw + (b & 0x00FF00FFu) * w) >> 8 & 0x00FF00FFu;
        const std::uint32_t ag = ((a >> 8 & 0x00FF00FFu) * iw + (b >> 8 & 0x00FF00FFu) * w) & 0xFF00FF00u;
        return rb | ag;
    };
    return lerp(lerp(row0[x0], row0[x1], wx), lerp(row1[x0], row1[x1], wx), wy);
}

} // namespace

void Rasterizer::resize(int width, int height) {
    width_ = std::max(width, 1);
    height_ = std::max(height, 1);
    const auto n = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    colour_.resize(n);
    depth_.resize(n);
}

void Rasterizer::setProjection(float focal, float cx, float cy, float nearZ) {
    focal_ = focal;
    cx_ = cx;
    cy_ = cy;
    nearZ_ = nearZ;
}

void Rasterizer::clear(std::uint32_t argb) {
    std::fill(colour_.begin(), colour_.end(), argb);
    std::fill(depth_.begin(), depth_.end(), 0.0f);
    tris_.clear();
    blendTris_.clear();
}

void Rasterizer::project(const Vertex& v, Screen& out) const {
    const float w = 1.0f / v.z;
    out = {cx_ + v.x * w * focal_, cy_ - v.y * w * focal_, w, v.u * w, v.v * w, v.r * w, v.g * w, v.b * w, v.sr * w, v.sg * w, v.sb * w};
}

void Rasterizer::draw(const Vertex& a, const Vertex& b, const Vertex& c, const Texture* texture) {
    // Clip in view space against the near plane and the four sides of the
    // view, each side pushed out by a guard band. Without the side planes a
    // huge triangle (the sky box, or a floor running under the camera) that
    // was cut at the near plane projects to screen coordinates in the
    // millions, and the edge functions lose all float precision: wrong
    // pixels and torn triangles at some angles.
    constexpr float kGuard = 64.0f; // pixels
    const float left = (cx_ + kGuard) / focal_, right = (static_cast<float>(width_) - cx_ + kGuard) / focal_;
    const float top = (cy_ + kGuard) / focal_, bottom = (static_cast<float>(height_) - cy_ + kGuard) / focal_;
    // plane: distance(v) = px * x + py * y + pz * z + pw >= 0 keeps v
    const float planes[5][4] = {
        {0, 0, 1, -nearZ_},  // z >= near
        {1, 0, left, 0},     // x >= -left * z
        {-1, 0, right, 0},   // x <= right * z
        {0, -1, top, 0},     // y <= top * z (screen y grows down)
        {0, 1, bottom, 0},   // y >= -bottom * z
    };
    constexpr int kMax = 9; // a triangle clipped by 5 planes has at most 8 corners
    Vertex bufA[kMax], bufB[kMax];
    Vertex* cur = bufA;
    Vertex* nxt = bufB;
    cur[0] = a;
    cur[1] = b;
    cur[2] = c;
    int n = 3;
    for (const auto& pl : planes) {
        auto dist = [&pl](const Vertex& v) { return pl[0] * v.x + pl[1] * v.y + pl[2] * v.z + pl[3]; };
        bool allIn = true;
        for (int i = 0; i < n; ++i)
            if (dist(cur[i]) < 0) { allIn = false; break; }
        if (allIn) continue;
        int m = 0;
        for (int i = 0; i < n && m + 2 <= kMax; ++i) {
            const Vertex& p0 = cur[i];
            const Vertex& p1 = cur[(i + 1) % n];
            const float d0 = dist(p0), d1 = dist(p1);
            if (d0 >= 0) nxt[m++] = p0;
            if ((d0 >= 0) != (d1 >= 0)) {
                const float f = d0 / (d0 - d1);
                auto lerp = [f](float x, float y) { return x + (y - x) * f; };
                nxt[m++] = {lerp(p0.x, p1.x), lerp(p0.y, p1.y), lerp(p0.z, p1.z), lerp(p0.u, p1.u), lerp(p0.v, p1.v),
                            lerp(p0.r, p1.r), lerp(p0.g, p1.g), lerp(p0.b, p1.b), lerp(p0.sr, p1.sr), lerp(p0.sg, p1.sg), lerp(p0.sb, p1.sb)};
            }
        }
        n = m;
        if (n < 3) return;
        std::swap(cur, nxt);
    }
    for (int i = 0; i < n; ++i) cur[i].z = std::max(cur[i].z, nearZ_); // rounding on the near cut
    const bool gloss = a.sr + a.sg + a.sb + b.sr + b.sg + b.sb + c.sr + c.sg + c.sb > 0;
    Screen s[kMax];
    for (int i = 0; i < n; ++i) project(cur[i], s[i]);
    for (int i = 1; i + 1 < n; ++i) {
        Tri t{{s[0], s[i], s[i + 1]}, texture, 0, 0, gloss};
        t.minY = std::min({t.p[0].y, t.p[1].y, t.p[2].y});
        t.maxY = std::max({t.p[0].y, t.p[1].y, t.p[2].y});
        const float minX = std::min({t.p[0].x, t.p[1].x, t.p[2].x}), maxX = std::max({t.p[0].x, t.p[1].x, t.p[2].x});
        if (t.maxY < 0 || t.minY >= static_cast<float>(height_) || maxX < 0 || minX >= static_cast<float>(width_)) continue;
        if (texture && texture->additive && texture->depthPrepass) {
            Tri d = t;
            d.depthOnly = true;
            tris_.push_back(d);
        }
        (texture && (texture->alphaBlend || texture->additive) ? blendTris_ : tris_).push_back(t);
    }
}

void Rasterizer::rasterize(const Tri& t, int rowBegin, int rowEnd) {
    const Screen &p0 = t.p[0], &p1 = t.p[1], &p2 = t.p[2];
    float area = (p1.x - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (p1.y - p0.y);
    if (std::fabs(area) < 1e-6f) return;
    const float inv = 1.0f / area;
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({p0.x, p1.x, p2.x}))));
    const int x1 = std::min(width_ - 1, static_cast<int>(std::ceil(std::max({p0.x, p1.x, p2.x}))));
    const int y0 = std::max(rowBegin, static_cast<int>(std::floor(t.minY)));
    const int y1 = std::min(rowEnd - 1, static_cast<int>(std::ceil(t.maxY)));
    if (x0 > x1 || y0 > y1) return;
    // Barycentric weights as edge functions, normalised by the area so the
    // inside test is "all three >= 0" whichever way the triangle winds.
    // e_i(x, y) = A_i * x + B_i * y + C_i.
    const float A0 = (p1.y - p2.y) * inv, B0 = (p2.x - p1.x) * inv, C0 = (p1.x * p2.y - p2.x * p1.y) * inv;
    const float A1 = (p2.y - p0.y) * inv, B1 = (p0.x - p2.x) * inv, C1 = (p2.x * p0.y - p0.x * p2.y) * inv;
    const float A2 = (p0.y - p1.y) * inv, B2 = (p1.x - p0.x) * inv, C2 = (p0.x * p1.y - p1.x * p0.y) * inv;
    const Texture* tex = t.texture && !t.texture->levels.empty() ? t.texture : nullptr;
    const bool cutout = tex && tex->cutout;
    const bool blend = tex && tex->alphaBlend;
    const bool additive = tex && tex->additive;
    // Mip level per pixel from the screen-space derivatives of the
    // perspective-correct u, v. u = U / w with U = u/w and w = 1/z both
    // linear on screen, so du/dx = (dU/dx - u * dw/dx) / w. (Taking one
    // texel-per-pixel ratio for the whole triangle went badly wrong on
    // triangles that run from beside the eye far into the distance, like
    // sky faces and long floors: they sampled the 1x1 level at some angles.)
    const int maxLevel = tex ? static_cast<int>(tex->levels.size()) - 1 : 0;
    const float dWdx = A0 * p0.w + A1 * p1.w + A2 * p2.w, dWdy = B0 * p0.w + B1 * p1.w + B2 * p2.w;
    const float dUdx = A0 * p0.uw + A1 * p1.uw + A2 * p2.uw, dUdy = B0 * p0.uw + B1 * p1.uw + B2 * p2.uw;
    const float dVdx = A0 * p0.vw + A1 * p1.vw + A2 * p2.vw, dVdy = B0 * p0.vw + B1 * p1.vw + B2 * p2.vw;
    const float dRdx = A0 * p0.rw + A1 * p1.rw + A2 * p2.rw, dGdx = A0 * p0.gw + A1 * p1.gw + A2 * p2.gw, dBdx = A0 * p0.bw + A1 * p1.bw + A2 * p2.bw;
    const float texW = tex ? static_cast<float>(tex->width) : 0.0f, texH = tex ? static_cast<float>(tex->height) : 0.0f;
    const bool gloss = t.gloss && tex;
    const float dSRdx = A0 * p0.srw + A1 * p1.srw + A2 * p2.srw, dSGdx = A0 * p0.sgw + A1 * p1.sgw + A2 * p2.sgw, dSBdx = A0 * p0.sbw + A1 * p1.sbw + A2 * p2.sbw;
    for (int y = y0; y <= y1; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        // The row's span: where all three edge functions are >= -slack
        // (each is linear in x), widened by a pixel against rounding; the
        // per-pixel test below still decides.
        float lo = static_cast<float>(x0), hi = static_cast<float>(x1);
        bool empty = false;
        for (const auto& [A, c] : {std::pair{A0, B0 * py + C0}, std::pair{A1, B1 * py + C1}, std::pair{A2, B2 * py + C2}}) {
            const float at = -kEdgeSlack - c; // A * (x + 0.5) >= at
            if (A > 1e-12f) lo = std::max(lo, at / A - 0.5f - 1.0f);
            else if (A < -1e-12f) hi = std::min(hi, at / A - 0.5f + 1.0f);
            else if (c < -kEdgeSlack) empty = true;
        }
        if (empty || lo > hi) continue;
        const int xs = std::max(x0, static_cast<int>(std::floor(lo))), xe = std::min(x1, static_cast<int>(std::ceil(hi)));
        const float px = static_cast<float>(xs) + 0.5f;
        float e0 = A0 * px + B0 * py + C0, e1 = A1 * px + B1 * py + C1, e2 = A2 * px + B2 * py + C2;
        int level = 0, levelUntil = xs;
        // The perspective-divided attributes are linear along the row: their
        // values at the span's start and their steps per pixel.
        const float W0 = e0 * p0.w + e1 * p1.w + e2 * p2.w;
        const float R0 = e0 * p0.rw + e1 * p1.rw + e2 * p2.rw, G0 = e0 * p0.gw + e1 * p1.gw + e2 * p2.gw, Bc0 = e0 * p0.bw + e1 * p1.bw + e2 * p2.bw;
        const float U0 = e0 * p0.uw + e1 * p1.uw + e2 * p2.uw, V0 = e0 * p0.vw + e1 * p1.vw + e2 * p2.vw;
        const float SR0 = e0 * p0.srw + e1 * p1.srw + e2 * p2.srw, SG0 = e0 * p0.sgw + e1 * p1.sgw + e2 * p2.sgw, SB0 = e0 * p0.sbw + e1 * p1.sbw + e2 * p2.sbw;
        std::uint32_t* crow = colour_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        float* drow = depth_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        for (int x = xs; x <= xe; ++x, e0 += A0, e1 += A1, e2 += A2) {
            // A hair of overlap: a pixel centre on an edge two triangles share
            // can round to just outside both, leaving a crack. Drawing it
            // twice is harmless (equal depth keeps the first).
            if (e0 < -kEdgeSlack || e1 < -kEdgeSlack || e2 < -kEdgeSlack) continue;
            const float k = static_cast<float>(x - xs);
            const float w = W0 + k * dWdx;
            // An additive surface after its prepass passes at equal depth
            // (the same triangle at the same pixel gives the same w).
            if (additive ? w < drow[x] : w <= drow[x]) continue;
            if (t.depthOnly) {
                drow[x] = w;
                continue;
            }
            const float z = 1.0f / w;
            float r = (R0 + k * dRdx) * z;
            float g = (G0 + k * dGdx) * z;
            float b = (Bc0 + k * dBdx) * z;
            if (tex) {
                const float u = (U0 + k * dUdx) * z;
                const float v = (V0 + k * dVdx) * z;
                // The level is worked out at the first pixel of each run of 8
                // (ours: the footprint changes slowly along a row).
                if (maxLevel > 0 && x >= levelUntil) {
                    const float ux = (dUdx - u * dWdx) * z * texW, vx = (dVdx - v * dWdx) * z * texH;
                    const float uy = (dUdy - u * dWdy) * z * texW, vy = (dVdy - v * dWdy) * z * texH;
                    const float rho2 = std::max(ux * ux + vx * vx, uy * uy + vy * vy); // texels per pixel, squared
                    level = rho2 > 1.0f ? std::min(static_cast<int>(0.5f * fastLog2(rho2)), maxLevel) : 0;
                    levelUntil = x + 8;
                }
                const std::uint32_t bits = sample(*tex, tex->levels[static_cast<std::size_t>(level)], u, v);
                const float texel[4] = {static_cast<float>(bits >> 24), static_cast<float>(bits >> 16 & 0xFF), static_cast<float>(bits >> 8 & 0xFF),
                                        static_cast<float>(bits & 0xFF)};
                if (cutout && texel[0] < 128.0f) continue;
                if (blend && texel[0] <= 10.0f) continue; // the original's alpha reference
                r *= texel[1];
                g *= texel[2];
                b *= texel[3];
                if (gloss) {
                    // + gloss x texel alpha (the model pixel shader)
                    const float a = texel[0];
                    r += (SR0 + k * dSRdx) * z * a;
                    g += (SG0 + k * dSGdx) * z * a;
                    b += (SB0 + k * dSBdx) * z * a;
                }
                if (additive) {
                    // source alpha, one (the original's blend mode 5): the
                    // texel's alpha scales what is added
                    const float a = texel[0] / 255.0f;
                    r *= a;
                    g *= a;
                    b *= a;
                    const std::uint32_t d = crow[x];
                    const auto c8 = [](float c) { return static_cast<std::uint32_t>(std::clamp(c + 0.5f, 0.0f, 255.0f)); };
                    crow[x] = 0xFF000000u | c8(r + static_cast<float>(d >> 16 & 0xFF)) << 16 | c8(g + static_cast<float>(d >> 8 & 0xFF)) << 8 |
                              c8(b + static_cast<float>(d & 0xFF));
                    continue; // no depth write
                }
                if (blend) {
                    const float a = texel[0] / 255.0f, keep = 1.0f - a;
                    const std::uint32_t d = crow[x];
                    r = r * a + static_cast<float>(d >> 16 & 0xFF) * keep;
                    g = g * a + static_cast<float>(d >> 8 & 0xFF) * keep;
                    b = b * a + static_cast<float>(d & 0xFF) * keep;
                    const auto c8 = [](float c) { return static_cast<std::uint32_t>(std::clamp(c + 0.5f, 0.0f, 255.0f)); };
                    crow[x] = 0xFF000000u | c8(r) << 16 | c8(g) << 8 | c8(b);
                    continue; // no depth write: what is behind stays visible
                }
            } else {
                r *= 255.0f;
                g *= 255.0f;
                b *= 255.0f;
            }
            drow[x] = w;
            const auto c8 = [](float c) { return static_cast<std::uint32_t>(std::clamp(c + 0.5f, 0.0f, 255.0f)); };
            crow[x] = 0xFF000000u | c8(r) << 16 | c8(g) << 8 | c8(b);
        }
    }
}

void Rasterizer::flush(int threads) {
    // Rows are dealt out in chunks of 16, round robin, so each worker owns
    // its pixels and no locking is needed; every worker walks all triangles.
    constexpr int kChunk = 16;
    threads = std::clamp(threads, 1, 32);
    auto work = [this, threads](int id) {
        for (const auto* list : {&tris_, &blendTris_}) // opaque first, then blended in queue order
            for (const auto& t : *list) {
                const int first = std::max(0, static_cast<int>(t.minY)) / kChunk;
                const int last = std::min(height_ - 1, static_cast<int>(t.maxY)) / kChunk;
                for (int c = first; c <= last; ++c)
                    if (c % threads == id) rasterize(t, c * kChunk, std::min(height_, (c + 1) * kChunk));
            }
    };
    if (threads == 1) {
        work(0);
    } else {
        std::vector<std::thread> pool;
        pool.reserve(static_cast<std::size_t>(threads - 1));
        for (int i = 1; i < threads; ++i) pool.emplace_back(work, i);
        work(0);
        for (auto& th : pool) th.join();
    }
    tris_.clear();
    blendTris_.clear();
}

} // namespace jddvd::render
