#include "render/Rasterizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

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
    // is a mask for lighting effects, not transparency.
    t.cutout = n > 0 && clear * 50 >= n && between * 10 < clear;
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

inline int wrap(int i, int n, bool pow2) { return pow2 ? (i & (n - 1)) : ((i % n) + n) % n; }

// Bilinear sample of one mip level, wrapping; returns 0xAARRGGBB as floats.
inline void sample(const Texture& t, const Texture::Level& lv, float u, float v, float out[4]) {
    const bool pow2 = (lv.width & (lv.width - 1)) == 0 && (lv.height & (lv.height - 1)) == 0;
    const float x = u * static_cast<float>(lv.width) - 0.5f, y = v * static_cast<float>(lv.height) - 0.5f;
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const float fx = x - fx0, fy = y - fy0;
    const int x0 = wrap(static_cast<int>(fx0), lv.width, pow2), x1 = wrap(static_cast<int>(fx0) + 1, lv.width, pow2);
    const int y0 = wrap(static_cast<int>(fy0), lv.height, pow2), y1 = wrap(static_cast<int>(fy0) + 1, lv.height, pow2);
    const std::uint32_t* base = t.pixels.data() + lv.offset;
    const auto at = [&](int px, int py) { return base[static_cast<std::size_t>(py) * static_cast<std::size_t>(lv.width) + static_cast<std::size_t>(px)]; };
    const std::uint32_t a = at(x0, y0), b = at(x1, y0), c = at(x0, y1), d = at(x1, y1);
    const float wa = (1 - fx) * (1 - fy), wb = fx * (1 - fy), wc = (1 - fx) * fy, wd = fx * fy;
    for (int k = 0; k < 4; ++k) {
        const int sh = 24 - k * 8; // A, R, G, B
        out[k] = static_cast<float>(a >> sh & 0xFF) * wa + static_cast<float>(b >> sh & 0xFF) * wb + static_cast<float>(c >> sh & 0xFF) * wc +
                 static_cast<float>(d >> sh & 0xFF) * wd;
    }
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
}

void Rasterizer::project(const Vertex& v, Screen& out) const {
    const float w = 1.0f / v.z;
    out = {cx_ + v.x * w * focal_, cy_ - v.y * w * focal_, w, v.u * w, v.v * w, v.r * w, v.g * w, v.b * w};
}

void Rasterizer::draw(const Vertex& a, const Vertex& b, const Vertex& c, const Texture* texture) {
    // Clip against the near plane: a triangle crossing it becomes one or two.
    const Vertex* in[3] = {&a, &b, &c};
    Vertex poly[4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const Vertex& p0 = *in[i];
        const Vertex& p1 = *in[(i + 1) % 3];
        const bool in0 = p0.z >= nearZ_, in1 = p1.z >= nearZ_;
        if (in0) poly[n++] = p0;
        if (in0 != in1) {
            const float f = (nearZ_ - p0.z) / (p1.z - p0.z);
            auto lerp = [f](float x, float y) { return x + (y - x) * f; };
            poly[n++] = {lerp(p0.x, p1.x), lerp(p0.y, p1.y), nearZ_, lerp(p0.u, p1.u), lerp(p0.v, p1.v),
                         lerp(p0.r, p1.r), lerp(p0.g, p1.g), lerp(p0.b, p1.b)};
        }
    }
    if (n < 3) return;
    Screen s[4];
    for (int i = 0; i < n; ++i) project(poly[i], s[i]);
    for (int i = 1; i + 1 < n; ++i) {
        Tri t{{s[0], s[i], s[i + 1]}, texture, 0, 0};
        t.minY = std::min({t.p[0].y, t.p[1].y, t.p[2].y});
        t.maxY = std::max({t.p[0].y, t.p[1].y, t.p[2].y});
        const float minX = std::min({t.p[0].x, t.p[1].x, t.p[2].x}), maxX = std::max({t.p[0].x, t.p[1].x, t.p[2].x});
        if (t.maxY < 0 || t.minY >= static_cast<float>(height_) || maxX < 0 || minX >= static_cast<float>(width_)) continue;
        tris_.push_back(t);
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
    // Mip level: texels per pixel across the triangle, scaled per pixel by
    // depth (a surface twice as far covers half the pixels each way).
    float lodBase = 0;
    const int maxLevel = tex ? static_cast<int>(tex->levels.size()) - 1 : 0;
    if (tex) {
        float uv[3][2];
        for (int k = 0; k < 3; ++k) {
            const float z = 1.0f / t.p[k].w;
            uv[k][0] = t.p[k].uw * z;
            uv[k][1] = t.p[k].vw * z;
        }
        const float texelArea = std::fabs((uv[1][0] - uv[0][0]) * (uv[2][1] - uv[0][1]) - (uv[2][0] - uv[0][0]) * (uv[1][1] - uv[0][1])) *
                                static_cast<float>(tex->width) * static_cast<float>(tex->height);
        const float zc = 3.0f / (p0.w + p1.w + p2.w);
        lodBase = texelArea > 0 ? 0.5f * fastLog2(texelArea / std::fabs(area)) - fastLog2(zc) : 0.0f;
    }
    for (int y = y0; y <= y1; ++y) {
        const float py = static_cast<float>(y) + 0.5f, px = static_cast<float>(x0) + 0.5f;
        float e0 = A0 * px + B0 * py + C0, e1 = A1 * px + B1 * py + C1, e2 = A2 * px + B2 * py + C2;
        std::uint32_t* crow = colour_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        float* drow = depth_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width_);
        for (int x = x0; x <= x1; ++x, e0 += A0, e1 += A1, e2 += A2) {
            if (e0 < 0 || e1 < 0 || e2 < 0) continue;
            const float w = e0 * p0.w + e1 * p1.w + e2 * p2.w;
            if (w <= drow[x]) continue;
            const float z = 1.0f / w;
            float r = (e0 * p0.rw + e1 * p1.rw + e2 * p2.rw) * z;
            float g = (e0 * p0.gw + e1 * p1.gw + e2 * p2.gw) * z;
            float b = (e0 * p0.bw + e1 * p1.bw + e2 * p2.bw) * z;
            if (tex) {
                const float u = (e0 * p0.uw + e1 * p1.uw + e2 * p2.uw) * z;
                const float v = (e0 * p0.vw + e1 * p1.vw + e2 * p2.vw) * z;
                const int level = std::clamp(static_cast<int>(lodBase + fastLog2(z)), 0, maxLevel);
                float texel[4];
                sample(*tex, tex->levels[static_cast<std::size_t>(level)], u, v, texel);
                if (cutout && texel[0] < 128.0f) continue;
                r *= texel[1];
                g *= texel[2];
                b *= texel[3];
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
        for (const auto& t : tris_) {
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
}

} // namespace jddvd::render
