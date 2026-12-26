// gdx :: REAJUSTE. Cada objeto ya colocado se vuelve a mover / estirar / girar contando SOLO los pixeles donde de verdad se ve
// (no tapado por los de encima) y contra lo que hay debajo. La busqueda inicial nunca revisa lo que coloco; esto si.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "geometrize.hpp"

namespace gdx {

// under: imagen RGBA sobre la que se dibujan las formas (lienzo base). Las formas van en orden de dibujo.
inline void refineShapes(const Image& target, const Image& under, std::vector<Shape>& sh, int passes, int iters, uint32_t seed) {
    const int W = target.w, H = target.h, N = int(sh.size());
    if (N == 0) return;
    Rng rng(seed ^ 0x9e3779b9u);
    struct G { float cx, cy, w, h, rot; };
    auto spans = [&](const G& g, auto&& f) {
        const float rad = g.rot * 0.0174532925f;
        const float cs = g.rot == 0.f ? 1.f : std::cos(rad), sn = g.rot == 0.f ? 0.f : std::sin(rad);
        const float hx = g.w * 0.5f, hy = g.h * 0.5f, ey = std::abs(hx * sn) + std::abs(hy * cs);
        const int y0 = std::max(0, int(std::ceil(g.cy - ey - 0.5f))), y1 = std::min(H - 1, int(std::floor(g.cy + ey - 0.5f)));
        const bool ua = std::abs(cs) >= 1e-6f, ub = std::abs(sn) >= 1e-6f;
        const float ia = ua ? 1.f / cs : 0.f, ib = ub ? 1.f / sn : 0.f;
        for (int y = y0; y <= y1; ++y) {
            const float dy = y + 0.5f - g.cy; float lo = -1e9f, hi = 1e9f;
            if (ua) { const float m = -dy * sn * ia, h = std::abs(hx * ia); lo = m - h; hi = m + h; } else if (std::abs(dy * sn) > hx) continue;
            if (ub) { const float m = dy * cs * ib, h = std::abs(hy * ib); lo = std::max(lo, m - h); hi = std::min(hi, m + h); } else if (std::abs(dy * cs) > hy) continue;
            const int a = std::max(0, int(std::ceil(g.cx + lo - 0.5f))), b = std::min(W - 1, int(std::floor(g.cx + hi - 0.5f)));
            if (a <= b) f(y, a, b);
        }
    };
    // que formas cubren cada pixel, de abajo a arriba
    std::vector<std::vector<int32_t>> cover(size_t(W) * H);
    for (int k = 0; k < N; ++k) {
        const Shape& s = sh[size_t(k)];
        spans(G{s.cx, s.cy, s.w, s.h, s.rot}, [&](int y, int a, int b) { for (int x = a; x <= b; ++x) cover[size_t(y) * W + x].push_back(k); });
    }
    struct Sum { int n = 0, r = 0, g = 0, b = 0; int64_t tt = 0, e = 0; };
    std::vector<Sum> pre;
    for (int pass = 0; pass < passes; ++pass) {
        for (int k = N - 1; k >= 0; --k) {
            Shape& s = sh[size_t(k)];
            if (s.w >= W - 1 && s.h >= H - 1) continue;                       // fondo completo: no se mueve
            G cur{s.cx, s.cy, s.w, s.h, s.rot};
            // ventana local: la forma mas un margen
            const float rad = std::hypot(s.w, s.h) * 0.5f + 5.f;
            const int wx0 = std::max(0, int(s.cx - rad)), wx1 = std::min(W - 1, int(s.cx + rad) + 1);
            const int wy0 = std::max(0, int(s.cy - rad)), wy1 = std::min(H - 1, int(s.cy + rad) + 1);
            if (wx1 < wx0 || wy1 < wy0) continue;
            const int ww = wx1 - wx0 + 1, wh = wy1 - wy0 + 1;
            pre.assign(size_t(ww + 1) * wh, Sum{});
            for (int y = 0; y < wh; ++y) {
                Sum acc;
                for (int x = 0; x < ww; ++x) {
                    const size_t p = size_t(wy0 + y) * W + size_t(wx0 + x);
                    const std::vector<int32_t>& c = cover[p];
                    int below = -1; bool hidden = false;
                    for (auto it = c.rbegin(); it != c.rend(); ++it) {
                        if (*it > k) { hidden = true; break; }
                        if (*it < k) { below = *it; break; }
                    }
                    if (!hidden) {
                        const uint8_t* t = &target.rgba[p * 4];
                        int ur, ug, ub;
                        if (below >= 0) { const Shape& u = sh[size_t(below)]; ur = u.r; ug = u.g; ub = u.b; }
                        else { const uint8_t* u = &under.rgba[p * 4]; ur = u[0]; ug = u[1]; ub = u[2]; }
                        ++acc.n; acc.r += t[0]; acc.g += t[1]; acc.b += t[2];
                        acc.tt += t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
                        const int dr = t[0] - ur, dg = t[1] - ug, db = t[2] - ub;
                        acc.e += dr * dr + dg * dg + db * db;
                    }
                    pre[size_t(y) * (ww + 1) + size_t(x) + 1] = acc;
                }
            }
            struct Ev { double gain = 0, r = 0, g = 0, b = 0; int n = 0; };
            auto eval = [&](const G& g) {
                int64_t n = 0, r = 0, gg = 0, b = 0, tt = 0, e = 0; bool out = false;
                spans(g, [&](int y, int a, int c) {
                    if (y < wy0 || y > wy1 || a < wx0 || c > wx1) { out = true; return; }
                    const Sum& p0 = pre[size_t(y - wy0) * (ww + 1) + size_t(a - wx0)];
                    const Sum& p1 = pre[size_t(y - wy0) * (ww + 1) + size_t(c - wx0) + 1];
                    n += p1.n - p0.n; r += p1.r - p0.r; gg += p1.g - p0.g; b += p1.b - p0.b; tt += p1.tt - p0.tt; e += p1.e - p0.e;
                });
                Ev v;
                if (out || n == 0) return v;
                const double inv = 1.0 / double(n);
                v.n = int(n); v.r = r * inv; v.g = gg * inv; v.b = b * inv;
                v.gain = double(e) - (double(tt) - (double(r) * r + double(gg) * gg + double(b) * b) * inv);
                return v;
            };
            Ev best = eval(cur); G bg = cur;
            int fail = 0;
            for (int i = 0; i < iters && fail < iters / 2 + 2; ++i) {
                G c = bg;
                const int op = int(rng.below(8));
                const float r2 = c.rot * 0.0174532925f, cs = std::cos(r2), sn = std::sin(r2);
                const float step = (i < iters / 2) ? 2.0f : 0.9f;
                if (op < 4) {
                    const bool onW = op < 2; const float side = (op & 1) ? 1.f : -1.f;
                    float& len = onW ? c.w : c.h;
                    const float nl = std::max(0.9f, len + rng.gauss() * step), shift = (nl - len) * 0.5f * side;
                    len = nl;
                    if (onW) { c.cx += cs * shift; c.cy += sn * shift; } else { c.cx -= sn * shift; c.cy += cs * shift; }
                } else if (op < 6) { c.cx += rng.gauss() * step * 0.6f; c.cy += rng.gauss() * step * 0.6f; }
                else c.rot += rng.gauss() * (op == 6 ? 12.f : 3.f);
                {   // girada y fuera del lienzo: el saneado la encogeria entera (huecos en los bordes) -> no vale
                    const float r3 = c.rot * 0.0174532925f, c3 = std::abs(std::cos(r3)), s3 = std::abs(std::sin(r3));
                    if (c3 > 0.001f && s3 > 0.001f) {
                        const float ex = (c.w * c3 + c.h * s3) * 0.5f, ey = (c.w * s3 + c.h * c3) * 0.5f;
                        if (c.cx - ex < -0.1f || c.cx + ex > W + 0.1f || c.cy - ey < -0.1f || c.cy + ey > H + 0.1f) continue;
                    }
                }
                const Ev v = eval(c);
                if (v.gain > best.gain) { best = v; bg = c; fail = 0; } else ++fail;
            }
            if (best.n == 0) continue;
            const uint8_t R = uint8_t(best.r + 0.5), Gc = uint8_t(best.g + 0.5), B = uint8_t(best.b + 0.5);
            if (bg.cx != cur.cx || bg.cy != cur.cy || bg.w != cur.w || bg.h != cur.h || bg.rot != cur.rot) {
                spans(cur, [&](int y, int a, int b) { for (int x = a; x <= b; ++x) { auto& v = cover[size_t(y) * W + x]; auto it = std::find(v.begin(), v.end(), k); if (it != v.end()) v.erase(it); } });
                spans(bg, [&](int y, int a, int b) { for (int x = a; x <= b; ++x) { auto& v = cover[size_t(y) * W + x]; v.insert(std::lower_bound(v.begin(), v.end(), k), k); } });
                s.cx = bg.cx; s.cy = bg.cy; s.w = bg.w; s.h = bg.h; s.rot = bg.rot;
            }
            s.r = R; s.g = Gc; s.b = B;
        }
    }
}

} // namespace gdx
