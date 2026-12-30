// ============================================================================
//  gdx :: Limpieza de ruido (comun a los metodos 7/8 y a los de capas 18+)
//  Un GIF "normal" (hecho con cualquier conversor online) trae ruido temporal (grano que cambia en cada frame) y/o tramado
//  espacial (dither). Si se traza tal cual, cada frame recibe trazos distintos para reproducir grano: es el "hervor" (boiling).
//  Aqui estan las dos piezas que lo evitan:
//    - noiseOf / Config::choose  : cuanto ruido espacial tiene una imagen y que filtro le corresponde
//    - bilateral                 : filtro bilateral (promedia vecinos parecidos en color; los contornos se mantienen)
//  Sin dependencias de Geode.
// ============================================================================
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "core.hpp"

namespace gdx {
namespace dn {

// Filtro bilateral (media ponderada por cercania espacial y de COLOR): promedia las parejas de colores de un patron de dither y casi no mezcla un contorno oscuro con su relleno.
// thr = umbral de alfa (los pixeles transparentes no cuentan). rad = radio (1..4), sigR = distancia de color, sigS = distancia espacial, iters = pasadas.
inline Image bilateral(const Image& s0, int thr, int rad, double sigR, double sigS, int iters) {
    static thread_local std::vector<float> lut; static thread_local double lastSig = -1;
    const int NL = 4096;                                                         // d2 / 48 (d2 max = 3*255^2 = 195075 -> 4064)
    if (lastSig != sigR) { lut.assign(size_t(NL), 0.f); for (int i = 0; i < NL; ++i) lut[size_t(i)] = float(std::exp(-(double(i) * 48.0) / (2.0 * sigR * sigR))); lastSig = sigR; }
    rad = std::clamp(rad, 1, 4); const int K = 2 * rad + 1; std::vector<float> sw(size_t(K) * K);
    for (int dy = -rad; dy <= rad; ++dy) for (int dx = -rad; dx <= rad; ++dx) sw[size_t(dy + rad) * K + size_t(dx + rad)] = float(std::exp(-(dx * dx + dy * dy) / (2.0 * sigS * sigS)));
    Image cur = s0, o = s0;
    for (int it = 0; it < iters; ++it) {
        for (int y = 0; y < cur.h; ++y)
            for (int x = 0; x < cur.w; ++x) {
                const uint8_t* c = cur.at(x, y); if (c[3] < thr) continue;
                float acc[3] = {0, 0, 0}, wsum = 0;
                for (int dy = -rad; dy <= rad; ++dy) {
                    const int yy = y + dy; if (yy < 0 || yy >= cur.h) continue;
                    for (int dx = -rad; dx <= rad; ++dx) {
                        const int xx = x + dx; if (xx < 0 || xx >= cur.w) continue;
                        const uint8_t* p = cur.at(xx, yy); if (p[3] < thr) continue;
                        const int d0 = int(p[0]) - c[0], d1 = int(p[1]) - c[1], d2 = int(p[2]) - c[2];
                        const float w = sw[size_t(dy + rad) * K + size_t(dx + rad)] * lut[size_t(std::min(NL - 1, (d0 * d0 + d1 * d1 + d2 * d2) / 48))];
                        acc[0] += w * p[0]; acc[1] += w * p[1]; acc[2] += w * p[2]; wsum += w;
                    }
                }
                uint8_t* q = o.at(x, y);
                for (int k = 0; k < 3; ++k) q[k] = uint8_t(std::clamp(acc[k] / wsum + 0.5f, 0.f, 255.f));
            }
        cur = o;
    }
    return o;
}

// Ruido de una imagen: media de la diferencia (canal maximo) entre pixeles vecinos que NO son un borde (<= 70).
// Pixel art limpio ~0-2; GIF de video ~3-5; GIF con dithering fuerte (los de gif-makers online) 10-40.
inline double noiseOf(const Image& s, int thr) {
    double sum = 0; size_t n = 0;
    for (int y = 0; y + 1 < s.h; ++y) for (int x = 0; x + 1 < s.w; ++x) {
        const uint8_t* a = s.at(x, y); if (a[3] < thr) continue;
        for (int k = 0; k < 2; ++k) { const uint8_t* b = k ? s.at(x, y + 1) : s.at(x + 1, y); if (b[3] < thr) continue;
            const int d = std::max({std::abs(int(a[0]) - b[0]), std::abs(int(a[1]) - b[1]), std::abs(int(a[2]) - b[2])}); if (d <= 70) { sum += d; ++n; } }
    }
    return n ? sum / double(n) : 0.0;
}

struct Config { int mode = 0; int rad = 2, iters = 1; double sigR = 26, sigS = 1.0, noise = 0; };   // mode: 0 nada, 1 bilateral

// Filtro que corresponde a un nivel de ruido medido. (Umbrales de los metodos 18+: el trazado por capas es mas fino.)
inline Config choose(double n) {
    Config c; c.noise = n;
    if (n < 2.5) { c.mode = 0; }
    else if (n < 6.0) { c.mode = 1; c.rad = 2; c.iters = 1; c.sigR = 18; c.sigS = 1.0; }
    else if (n < 18.0) { c.mode = 1; c.rad = 2; c.iters = 1; c.sigR = 34; c.sigS = 1.2; }
    else { c.mode = 1; c.rad = 3; c.iters = 2; c.sigR = 50; c.sigS = 1.5; }
    return c;
}

// Lo mismo para los metodos 7/8: el trazado con rectangulos ya suaviza solo por debajo de ~6 niveles (una foto con textura marca
// 4-5 sin ningun ruido: no hay que tocarla); por encima (dither, grano) hace falta el filtro, y mas fuerte cuanto mas ruido.
inline Config choose78(double n) {
    Config c; c.noise = n;
    if (n < 6.0) { c.mode = 0; }
    else if (n < 12.0) { c.mode = 1; c.rad = 2; c.iters = 1; c.sigR = 22; c.sigS = 1.1; }
    else if (n < 20.0) { c.mode = 1; c.rad = 2; c.iters = 2; c.sigR = 34; c.sigS = 1.2; }
    else { c.mode = 1; c.rad = 3; c.iters = 2; c.sigR = 50; c.sigS = 1.5; }
    return c;
}

inline Image apply(const Image& s, int thr, const Config& c) { return c.mode == 0 ? s : bilateral(s, thr, c.rad, c.sigR, c.sigS, c.iters); }

} // namespace dn
} // namespace gdx
