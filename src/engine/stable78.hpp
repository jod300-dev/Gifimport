// ============================================================================
//  7/8 SIN HERVOR POR TOMAS (v0.5.21), sobre el pintor mejorado de geometrize.hpp
//
//  Cada frame sigue siendo un Result plano (mismos triggers y mismos objetos en pantalla), pero no se pinta de cero:
//   * Cada TOMA tiene un frame clave, pintado con mas esmero (un nivel mas de busqueda + reciclado).
//   * Los demas frames HEREDAN las formas de su clave y solo repintan donde la fuente cambio -> lo quieto no puede hervir.
//   * Si la imagen vuelve a una toma anterior (p. ej. tras un destello) se reutiliza esa misma clave.
//   * Una clave nueva tambien hereda lo que no cambio de la anterior (titulos, marcas de agua).
//   * Camara que se desplaza: las formas heredadas se corren lo mismo que la imagen.
// ============================================================================
#pragma once
#include "gifanim.hpp"
#include "layered.hpp"

namespace gdx {
namespace stab {

inline bool isBackdrop(const Shape& s, int W, int H) { return s.rot == 0.f && s.w >= W - 0.5f && s.h >= H - 0.5f; }

// forma visible en cada pixel (-1 = ninguna)
inline std::vector<int32_t> ownerMap(const std::vector<Shape>& sh, int W, int H) {
    std::vector<size_t> order(sh.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sh[a].z < sh[b].z; });
    std::vector<int32_t> top(size_t(W) * H, -1);
    for (size_t oi : order) {
        const Shape& s = sh[oi];
        const double rad = s.rot * 3.14159265358979323846 / 180.0, cs = std::cos(rad), sn = std::sin(rad), hx = s.w * 0.5, hy = s.h * 0.5;
        const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);
        const int x0 = std::max(0, int(std::floor(s.cx - ex - 0.5))), x1 = std::min(W - 1, int(std::ceil(s.cx + ex + 0.5)));
        const int y0 = std::max(0, int(std::floor(s.cy - ey - 0.5))), y1 = std::min(H - 1, int(std::ceil(s.cy + ey + 0.5)));
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const double px = x + 0.5 - s.cx, py = y + 0.5 - s.cy, lx = px * cs + py * sn, ly = -px * sn + py * cs;
            if (std::abs(lx) <= hx + 1e-4 && std::abs(ly) <= hy + 1e-4) top[size_t(y) * W + x] = int32_t(oi);
        }
    }
    return top;
}

// ---- Pulido (solo lo que se pinta UNA vez: fondo y fotogramas clave) ----
// 1) reciclar: quitar el 15 % de formas que menos aportan y volver a pintarlas donde hay mas error (1 pasada; 3 si `deep`).
// 2) afinar (1 pasada; 3 si `deep`): mover / estirar / girar cada forma para que encaje mejor. El rectangulo de fondo no se toca: no pueden salir huecos.
inline void polish(std::vector<Shape>& sh, const Image& t, int budget, uint32_t seed, int thr, bool deep, Progress* prog, int search = 4) {
    const int W = t.w, H = t.h;
    const size_t np = size_t(W) * H;
    if (sh.size() < 8 || hasTransparency(t, thr) || !isBackdrop(sh[0], W, H)) return;    // con transparencia se deja como esta
    const Shape back = sh[0];
    sh.erase(sh.begin());
    const Image under = renderShapes(std::vector<Shape>{back}, W, H);
    const int room = budget - 1;
    for (int pass = 0; pass < (deep ? 3 : 1) && !isCancelled(prog); ++pass) {
        std::stable_sort(sh.begin(), sh.end(), [](const Shape& a, const Shape& b) { return a.z < b.z; });
        std::vector<int32_t> top(np, -1), second(np, -1);
        for (size_t i = 0; i < sh.size(); ++i) {
            const Shape& s = sh[i];
            const double rad = s.rot * 3.14159265358979323846 / 180.0, cs = std::cos(rad), sn = std::sin(rad), hx = s.w * 0.5, hy = s.h * 0.5;
            const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);
            const int x0 = std::max(0, int(std::floor(s.cx - ex - 0.5))), x1 = std::min(W - 1, int(std::ceil(s.cx + ex + 0.5)));
            const int y0 = std::max(0, int(std::floor(s.cy - ey - 0.5))), y1 = std::min(H - 1, int(std::ceil(s.cy + ey + 0.5)));
            for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5 - s.cx, py = y + 0.5 - s.cy, lx = px * cs + py * sn, ly = -px * sn + py * cs;
                if (std::abs(lx) <= hx + 1e-4 && std::abs(ly) <= hy + 1e-4) { const size_t p = size_t(y) * W + x; second[p] = top[p]; top[p] = int32_t(i); }
            }
        }
        std::vector<double> gain(sh.size(), 0.0);       // cuanto empeora la imagen si se quita la forma
        for (size_t p = 0; p < np; ++p) {
            if (top[p] < 0) continue;
            const Shape& a = sh[size_t(top[p])];
            const Shape& b = second[p] < 0 ? back : sh[size_t(second[p])];
            const int ca[3] = {a.r, a.g, a.b}, cb[3] = {b.r, b.g, b.b};
            for (int k = 0; k < 3; ++k) {
                const double v = t.rgba[p * 4 + size_t(k)];
                gain[size_t(top[p])] += (cb[k] - v) * (cb[k] - v) - (ca[k] - v) * (ca[k] - v);
            }
        }
        std::vector<size_t> id;
        for (size_t i = 0; i < sh.size(); ++i) if (sh[i].z > 0) id.push_back(i);      // la base BSP (z 0) no se recicla
        std::stable_sort(id.begin(), id.end(), [&](size_t a, size_t b) { return gain[a] < gain[b]; });
        std::vector<char> del(sh.size(), 0);
        for (size_t j = 0; j < id.size() * 15 / 100; ++j) del[id[j]] = 1;
        std::vector<Shape> all{back};
        for (size_t i = 0; i < sh.size(); ++i) if (!del[i]) all.push_back(sh[i]);
        int z = 1; for (auto const& s : all) z = std::max<int>(z, s.z + 1);
        if (z > 31000 || int(all.size()) >= budget) break;
        Geo geo(t, seed + uint32_t(pass) * 7919u);
        geo.setCanvasImage(renderShapes(all, W, H), back.r, back.g, back.b);
        auto extra = geo.run(budget - int(all.size()), z, search, nullptr, 0.f, 0.f, 0.15f);      // formas chicas: las grandes taparian detalle
        all.insert(all.end(), extra.begin(), extra.end());
        refitVisible(all, t, 255, true);
        compactZ(all, W, H);
        sh.clear();
        for (auto const& s : all) if (!isBackdrop(s, W, H)) sh.push_back(s);
    }
    if (deep && !isCancelled(prog)) lsa::refineShapes(sh, t, &under, thr, 3, seed, long(sh.size()) * 400L);
    for (auto& s : sh) if (s.z < 1) s.z = 1;
    sh.insert(sh.begin(), back);
    if (int(sh.size()) > room + 1) sh.resize(size_t(room + 1));
    confineShapes(sh, W, H);
    compactZ(sh, W, H);
}

inline Result wrap(std::vector<Shape> sh, int W, int H, const Image& target, const Options& o) {
    Result r; r.rasterW = W; r.rasterH = H; r.aspect = float(W) / float(H);
    r.shapes = std::move(sh);
    if (o.mainChannels && o.maxChannels >= 2 && !r.shapes.empty()) {          // canales de color (sin HSV), como en convert()
        const int K = std::clamp(o.grayscale ? std::min(o.mainPaletteSize, 32) : o.mainPaletteSize, 2, std::max(2, o.maxChannels));
        quantizeShapesToPalette(r.shapes, K);
        r.colored = true;
    }
    r.psnr = computePsnr(target, renderShapes(r.shapes, W, H), o.alphaThreshold);
    return r;
}

// Pinta `count` rectangulos SOLO dentro de `mask`, sobre lo que ya se ve (`sh`). Los colores de `sh` no se tocan.
inline void paintInMask(std::vector<Shape>& sh, const Image& target, const std::vector<uint8_t>& mask, int budget,
                        const Options& o, int quality, uint32_t seed) {
    const bool opt_deep = o.quality >= 2;
    const int W = target.w, H = target.h;
    const size_t np = size_t(W) * H;
    std::vector<uint8_t> valid(np, 0);
    for (size_t p = 0; p < np; ++p) valid[p] = mask[p] && target.rgba[p * 4 + 3] >= o.alphaThreshold;
    int zTop = 0; for (auto const& s : sh) zTop = std::max<int>(zTop, s.z);
    // con transparencia puede quedar zona opaca sin nada debajo: primero una base BSP exacta ahi
    {
        const auto top = ownerMap(sh, W, H);
        std::vector<uint8_t> bare(np, 0); size_t n = 0;
        for (size_t p = 0; p < np; ++p) if (top[p] < 0 && target.rgba[p * 4 + 3] >= o.alphaThreshold) { bare[p] = 1; ++n; }
        if (n && int(sh.size()) < budget) {
            const Image layer = lay::maskedImage(target, bare);
            Result b = lay::traceLayer(layer, std::max(1, std::min(budget - int(sh.size()), int(n / 4) + 8)), o, 0);
            for (auto& s : b.shapes) { s.z = int16_t(zTop + 1); sh.push_back(s); }
            ++zTop;
        }
    }
    if (std::none_of(valid.begin(), valid.end(), [](uint8_t v) { return v != 0; })) return;
    const std::vector<Shape> fixed = sh;                     // lo que ya habia: ni se mueve ni cambia de color
    Geo geo(target, seed);
    geo.setOrient(o.orient);
    geo.setValid(valid);
    std::vector<Shape> mine;
    for (int round = 0; round < (opt_deep ? 3 : 1); ++round) {
        const int left = budget - int(fixed.size()) - int(mine.size());
        if (left < (round ? std::max(4, budget / 150) : 1)) break;
        std::vector<Shape> all = fixed; all.insert(all.end(), mine.begin(), mine.end());
        int z = zTop + 1; for (auto const& s : mine) z = std::max<int>(z, s.z + 1);
        if (z > 31000) break;
        geo.setCanvasImage(renderShapes(all, W, H), 128, 128, 128);
        auto extra = geo.run(left, z, quality, nullptr, 0.f, 0.f);
        if (extra.empty()) break;
        mine.insert(mine.end(), extra.begin(), extra.end());
        // recolorear y quitar lo tapado SOLO en las formas nuevas
        std::vector<Shape> both = fixed; both.insert(both.end(), mine.begin(), mine.end());
        refitVisible(both, target, 255, true);
        mine.clear();
        for (auto const& s : both) if (s.z > zTop) mine.push_back(s);
    }
    sh.insert(sh.end(), mine.begin(), mine.end());
}

// Pintado "de lujo" de UNA imagen (el fondo fijo o el primer frame): busqueda mas profunda que la del metodo normal (nivel 4-5, que
// convert() no alcanza porque topa en 3). Solo se paga una vez por GIF.
inline std::vector<Shape> paintBest(const Image& img, Method method, int budget, const Options& o, int search) {
    const int W = img.w, H = img.h, thr = std::clamp(o.alphaThreshold, 1, 255);
    uint8_t mr, mg, mb;
    const Image target = compositeOnMean(img, thr, mr, mg, mb);
    std::vector<Shape> sh;
    if (method == Method::Hybrid && !hasTransparency(img, thr)) {             // logos / colores planos: el BSP solo ya es casi exacto
        std::vector<Shape> full = treeShapes(img, budget, thr, true, nullptr);
        if (computePsnr(target, renderShapes(full, W, H), 1) >= 45.0) { for (auto& s : full) s.z = 0; return full; }
    }
    Geo geo(target, o.seed);
    geo.setOrient(o.orient);
    const bool alpha = hasTransparency(img, thr);
    if (alpha) {                                  // rectangulos girados solo dentro de la zona opaca
        std::vector<uint8_t> valid(size_t(W) * H, 0);
        for (size_t i = 0; i < valid.size(); ++i) valid[i] = img.rgba[i * 4 + 3] >= thr ? 1 : 0;
        geo.setValid(valid);
    }
    if (method == Method::Hybrid || alpha) {      // con transparencia no cabe un fondo plano: base BSP
        sh = treeShapes(img, std::max(1, int(budget * (method == Method::Hybrid ? hybridFractionFor(o) : 0.45))), thr, true, nullptr);
        for (auto& s : sh) s.z = 0;
        geo.setCanvasImage(renderShapes(sh, W, H), mr, mg, mb);
    } else {
        Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0; bg.z = 0; bg.r = mr; bg.g = mg; bg.b = mb;
        sh.push_back(bg);
        geo.setCanvasFlat(mr, mg, mb);
    }
    auto extra = geo.run(budget - int(sh.size()), 1, search, nullptr, 0.f, 0.f);
    sh.insert(sh.end(), extra.begin(), extra.end());
    for (int round = 0; round < 3; ++round) {
        refitVisible(sh, target, 255, true);
        const int freed = budget - int(sh.size());
        if (freed < std::max(6, budget / 150)) break;
        int z = 1; for (auto const& s : sh) z = std::max<int>(z, s.z + 1);
        if (z > 31000) break;
        geo.setCanvasImage(renderShapes(sh, W, H), mr, mg, mb);
        auto more = geo.run(freed, z, search, nullptr, 0.f, 0.f);
        sh.insert(sh.end(), more.begin(), more.end());
    }
    refitVisible(sh, target, 255, true);
    if (int(sh.size()) > budget) sh.resize(size_t(budget));
    confineShapes(sh, W, H);
    compactZ(sh, W, H);
    return sh;
}

inline void globalMotion(const Image& prev, const Image& cur, int& dx, int& dy) {
    int sw, sh; fitSize(cur.w, cur.h, 96, sw, sh);
    const Image a = resizeArea(prev, sw, sh), b = resizeArea(cur, sw, sh);
    auto cost = [](const Image& p, const Image& c, int mx, int my, int step) {
        const int ax = std::abs(mx), ay = std::abs(my);
        if (ax * 2 >= c.w || ay * 2 >= c.h) return 1e300;
        double s = 0; long n = 0;
        for (int y = ay; y < c.h - ay; y += step) for (int x = ax; x < c.w - ax; x += step) {
            const uint8_t* q = c.at(x, y); const uint8_t* r = p.at(x - mx, y - my);
            for (int k = 0; k < 3; ++k) s += std::abs(int(q[k]) - r[k]);
            ++n;
        }
        return n ? s / double(n) + 0.01 * double(ax + ay) : 1e300;
    };
    int bx = 0, by = 0; double best = cost(a, b, 0, 0, 1);
    for (int y = -12; y <= 12; ++y) for (int x = -12; x <= 12; ++x) { const double c = cost(a, b, x, y, 1); if (c < best) { best = c; bx = x; by = y; } }
    const int cx = int(std::lround(double(bx) * cur.w / sw)), cy = int(std::lround(double(by) * cur.h / sh));
    dx = 0; dy = 0; best = cost(prev, cur, 0, 0, 3);
    for (int y = cy - 3; y <= cy + 3; ++y) for (int x = cx - 3; x <= cx + 3; ++x) { const double c = cost(prev, cur, x, y, 3); if (c < best) { best = c; dx = x; dy = y; } }
}

// AFINADO de lo que se mueve: cada forma nueva (las de `first` en adelante) se corre / estira / gira para encajar mejor en bordes y
// detalles. La que se saliera de la zona que cambia vuelve a como estaba (lo quieto no se toca). Devuelve las formas ya afinadas.
inline void refineMoving(std::vector<Shape>& sh, size_t first, const Image& target, const std::vector<uint8_t>& mask,
                         int alphaThr, int refineRounds, uint32_t seed) {
    const int W = target.w, H = target.h;
    if (refineRounds <= 0 || first >= sh.size()) return;
    const std::vector<Shape> fixed(sh.begin(), sh.begin() + long(first));
    std::vector<Shape> mine(sh.begin() + long(first), sh.end());
    std::vector<uint8_t> valid(size_t(W) * H, 0);
    for (size_t p = 0; p < valid.size(); ++p) valid[p] = mask[p] && target.rgba[p * 4 + 3] >= alphaThr;
    {
        std::stable_sort(mine.begin(), mine.end(), [](const Shape& a, const Shape& b) { return a.z < b.z; });   // el orden es el de pintado
        const Image below = renderShapes(fixed, W, H);
        std::vector<Shape> ref = mine;
        lsa::refineShapes(ref, target, &below, alphaThr, refineRounds, seed, long(ref.size()) * 200L);
        if (ref.size() == mine.size()) {                     // mismas formas, en el mismo orden
            for (size_t i = 0; i < ref.size(); ++i) {
                const Shape& q = ref[i];
                const double rad = q.rot * 3.14159265358979323846 / 180.0, cs = std::cos(rad), sn = std::sin(rad), hx = q.w * 0.5, hy = q.h * 0.5;
                const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);
                const int x0 = std::max(0, int(std::floor(q.cx - ex - 0.5))), x1 = std::min(W - 1, int(std::ceil(q.cx + ex + 0.5)));
                const int y0 = std::max(0, int(std::floor(q.cy - ey - 0.5))), y1 = std::min(H - 1, int(std::ceil(q.cy + ey + 0.5)));
                long in = 0, outside = 0;
                for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5 - q.cx, py = y + 0.5 - q.cy, lx = px * cs + py * sn, ly = -px * sn + py * cs;
                    if (std::abs(lx) <= hx + 1e-4 && std::abs(ly) <= hy + 1e-4) { if (valid[size_t(y) * W + x]) ++in; else ++outside; }
                }
                if (outside > std::max<long>(1, in / 50)) ref[i] = mine[i];
            }
        }
        mine.swap(ref);
    }
    sh = fixed;
    sh.insert(sh.end(), mine.begin(), mine.end());
}

// Frame a partir de una clave: se quedan las formas que caen en lo que no cambio y se repinta solo el resto.
struct Painted {
    std::vector<Shape> shapes;
    Image ref;                       // fuente suavizada que esas formas representan
    Image src;                       // fuente original (para estimar desplazamientos)
    Method method = Method::Geometrize;
    bool flat = false;               // toma de colores planos (se pinta casi sin error)
};

inline double maskFraction(const std::vector<uint8_t>& m) {
    double a = 0; for (uint8_t v : m) a += v;
    return m.empty() ? 0.0 : a / double(m.size());
}

// `ref` corrida (dx,dy); lo que entra por el borde queda como "cambiado"
inline Image shifted(const Image& ref, const Image& cur, int dx, int dy, int thr) {
    Image moved = cur;
    for (int y = 0; y < cur.h; ++y) for (int x = 0; x < cur.w; ++x) {
        const int px = x - dx, py = y - dy; const size_t p = (size_t(y) * cur.w + x) * 4;
        if (px >= 0 && py >= 0 && px < cur.w && py < cur.h) std::copy_n(&ref.rgba[(size_t(py) * cur.w + px) * 4], 4, &moved.rgba[p]);
        else moved.rgba[p + 3] = moved.rgba[p + 3] >= thr ? 0 : 255;
    }
    return moved;
}

inline std::vector<Shape> keyShapes(const Image& img, Method method, const Options& opt, Progress* prog, int reuse) {
    const int level = effectiveQuality(opt), thr = std::clamp(opt.alphaThreshold, 1, 255), budget = std::max(1, opt.budget);
    const bool many = reuse >= 3 || opt.quality >= 2;                 // una toma que sirve a muchos frames merece mas busqueda
    const int up = many ? 3 : (reuse > 0 ? 1 : 0);
    std::vector<Shape> sh = paintBest(img, method, budget, opt, std::min(5, level + up));
    if (many) polish(sh, img, budget, opt.seed + 31u, thr, opt.quality >= 2, prog, 4);
    else polish(sh, img, budget, opt.seed + 31u, thr, false, prog, std::min(5, level + up));
    return sh;
}

inline std::vector<Shape> deltaShapes(const Painted& key, const Image& img, const Image& sm, const Options& opt) {
    const int W = img.w, H = img.h, budget = std::max(1, opt.budget);
    const int thr = std::clamp(opt.alphaThreshold, 1, 255), level = effectiveQuality(opt);
    const size_t np = size_t(W) * H;
    std::vector<Shape> base = key.shapes;
    Image ref = key.ref;

    std::vector<uint8_t> mask = lay::changeMask(sm, ref, 20, 2, thr);
    double frac = maskFraction(mask);
    // camara: si desplazar la clave explica buena parte del cambio, se desplazan sus formas
    if (frac > 0.2) {
        int dx = 0, dy = 0;
        globalMotion(key.src, img, dx, dy);
        if (dx || dy) {
            Image moved = shifted(ref, sm, dx, dy, thr);
            std::vector<uint8_t> m2 = lay::changeMask(sm, moved, 20, 2, thr);
            const double f2 = maskFraction(m2);
            if (f2 < frac * 0.7) {
                mask = std::move(m2); frac = f2; ref = std::move(moved);
                for (auto& s : base) if (!isBackdrop(s, W, H)) { s.cx += float(dx); s.cy += float(dy); }
                confineShapes(base, W, H);
            }
        }
    }
    if (frac < 0.001) return base;                                     // frame identico: exactamente las mismas formas
    if (frac > (key.flat ? 0.20 : 0.35)) {      // planos (anime): repintar rinde mas; con textura: heredar                            // cambio casi todo: heredar ensucia, se pinta de cero
        std::vector<Shape> fresh = paintBest(img, key.method, budget, opt, std::min(5, level + 1));
        polish(fresh, img, budget, opt.seed + 31u, thr, false, nullptr, std::min(5, level + 1));
        return fresh;
    }

    const bool opaque = lay::opaqueCount(img, thr) == np;
    if (opaque && (base.empty() || !isBackdrop(base[0], W, H))) {      // 8: fondo liso debajo, asi nunca quedan huecos
        for (auto& s : base) s.z = int16_t(std::min(32000, int(s.z) + 1));
        double m[3] = {0, 0, 0};
        for (size_t p = 0; p < np; ++p) for (int k = 0; k < 3; ++k) m[k] += img.rgba[p * 4 + k];
        Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0; bg.z = 0;
        bg.r = uint8_t(m[0] / np + 0.5); bg.g = uint8_t(m[1] / np + 0.5); bg.b = uint8_t(m[2] / np + 0.5);
        base.insert(base.begin(), bg);
    }
    const auto top = ownerMap(base, W, H);
    std::vector<uint32_t> seen(base.size(), 0), inside(base.size(), 0);
    std::vector<char> drop(base.size(), 0);
    for (size_t p = 0; p < np; ++p) if (top[p] >= 0) {
        ++seen[size_t(top[p])];
        if (mask[p]) ++inside[size_t(top[p])];
        if (img.rgba[p * 4 + 3] < thr) drop[size_t(top[p])] = 1;       // ahi este frame es transparente
    }
    size_t kept = 0;
    for (size_t i = 0; i < base.size(); ++i) {
        const bool bg = opaque && i == 0;
        if (!bg && (seen[i] == 0 || inside[i] * 10 >= seen[i] * 6)) drop[i] = 1;     // casi toda en lo que cambia
        if (!drop[i]) ++kept;
    }
    // presupuesto para lo nuevo: segun lo que cambio en AREA o en DETALLE (un subtitulo nuevo es poca area y muchos bordes);
    // si no alcanza se reciclan las formas que menos se ven
    double edgesIn = 0, edgesAll = 0;
    for (int y = 0; y + 1 < H; ++y) for (int x = 0; x + 1 < W; ++x) {
        const uint8_t* c = img.at(x, y); const uint8_t* r = img.at(x + 1, y); const uint8_t* d = img.at(x, y + 1);
        int v = 0; for (int k = 0; k < 3; ++k) v = std::max({v, std::abs(int(r[k]) - c[k]), std::abs(int(d[k]) - c[k])});
        if (v > 24) { ++edgesAll; if (mask[size_t(y) * W + x]) ++edgesIn; }
    }
    const double share = std::max(frac * 1.1, edgesAll > 0 ? edgesIn / edgesAll : 0.0);
    const size_t need = size_t(double(budget) * std::clamp(share, 0.04, 0.9));
    if (size_t(budget) - std::min(kept, size_t(budget)) < need) {
        std::vector<size_t> order;
        for (size_t i = opaque ? 1 : 0; i < base.size(); ++i) if (!drop[i]) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return seen[a] < seen[b]; });
        for (size_t i : order) {
            if (size_t(budget) - std::min(kept, size_t(budget)) >= need) break;
            drop[i] = 1; --kept;
        }
    }
    for (size_t p = 0; p < np; ++p) if (top[p] >= 0 && drop[size_t(top[p])]) mask[p] = 1;
    std::vector<Shape> sh;
    for (size_t i = 0; i < base.size(); ++i) if (!drop[i]) sh.push_back(base[i]);
    const size_t first = sh.size();
    paintInMask(sh, img, mask, budget, opt, level, opt.seed + 1009u);
    if (int(sh.size()) > budget) sh.resize(size_t(budget));
    const int rounds = opt.quality >= 2 ? 2 : 0;                        // afinado: solo en Alto / Maximo
    refineMoving(sh, first, img, mask, thr, rounds, opt.seed + 1009u);
    confineShapes(sh, W, H);
    compactZ(sh, W, H);
    return sh;
}

} // namespace stab

// Sustituye a convertFrames() en los metodos 7/8. `firstOnly` = vista previa (identica al primer frame final).
inline std::vector<Result> convertStable(const GifData& g, const GifPlan& plan, Method method, const Options& opt,
                                         Progress* prog, int threads, bool firstOnly = false) {
    const int N = plan.count();
    if (N < 2 || (method != Method::Geometrize && method != Method::Hybrid)) return convertFrames(g, plan, method, opt, prog, threads);
    const int thr = std::clamp(opt.alphaThreshold, 1, 255);
    int W, H; geoRasterSize(g.frames[size_t(plan.idx[0])], opt, true, W, H);
    while (int64_t(W) * H * N > 24000000LL && std::max(W, H) > 96) { W = std::max(1, W * 9 / 10); H = std::max(1, H * 9 / 10); }
    auto load = [&](int i) {
        Image im = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
        return opt.grayscale ? toGrayscale(im) : im;
    };
    if (firstOnly) {                                     // vista previa rapida (el frame final sale algo mejor: se pinta con mas esmero)
        const Image im = load(0);
        std::vector<Shape> sh = stab::paintBest(im, method, std::max(1, opt.budget), opt, effectiveQuality(opt));
        report(prog, 1.f);
        return {stab::wrap(std::move(sh), W, H, im, opt)};
    }

    std::vector<Image> img(static_cast<size_t>(N)), sm(static_cast<size_t>(N));
    lay::parallelFor(N, threads, [&](int i) { img[size_t(i)] = load(i); sm[size_t(i)] = lay::blur3(img[size_t(i)], thr); });
    if (isCancelled(prog)) return {};

    // a que clave (toma) pertenece cada frame: la que menos difiere; si ninguna se parece, el frame abre una toma nueva
    std::vector<int> keys{0}, owner(static_cast<size_t>(N), 0), uses(static_cast<size_t>(N), 0);
    for (int i = 1; i < N; ++i) {
        double best = 2.0; int bk = 0;
        for (int k : keys) {
            const double f = stab::maskFraction(lay::changeMask(sm[size_t(i)], sm[size_t(k)], 20, 0, thr));
            if (f < best) { best = f; bk = k; }
        }
        if (best > 0.45) {                                     // camara: ¿la toma anterior corrida explica la imagen?
            int dx = 0, dy = 0;
            const int last = keys.back();
            stab::globalMotion(img[size_t(last)], img[size_t(i)], dx, dy);
            if (dx || dy) {
                const Image moved = stab::shifted(sm[size_t(last)], sm[size_t(i)], dx, dy, thr);
                const double f = stab::maskFraction(lay::changeMask(sm[size_t(i)], moved, 20, 0, thr));
                if (f < 0.45) { best = f; bk = last; }
            }
        }
        if (best > 0.45) { keys.push_back(i); owner[size_t(i)] = i; }
        else { owner[size_t(i)] = bk; ++uses[size_t(bk)]; }
    }
    report(prog, 0.05f);

    std::vector<Result> out(static_cast<size_t>(N));
    std::vector<stab::Painted> key(static_cast<size_t>(N));
    std::atomic<int> done{0};
    auto finish = [&](int i, std::vector<Shape> sh) {
        out[size_t(i)] = stab::wrap(std::move(sh), W, H, img[size_t(i)], opt);
        report(prog, 0.05f + 0.95f * float(done.fetch_add(1) + 1) / float(N));
    };
    lay::parallelFor(int(keys.size()), threads, [&](int j) {
        if (isCancelled(prog)) return;
        const int k = keys[size_t(j)];
        stab::Painted& P = key[size_t(k)];
        P.src = img[size_t(k)]; P.ref = sm[size_t(k)]; P.method = method;
        // una clave que reutilizan varios frames merece mas busqueda: se paga una vez
        P.shapes = stab::keyShapes(img[size_t(k)], method, opt, prog, uses[size_t(k)]);
        P.flat = computePsnr(img[size_t(k)], renderShapes(P.shapes, W, H), thr) > 31.0;
        finish(k, P.shapes);
    });
    if (isCancelled(prog)) return out;

    std::vector<int> rest;
    for (int i = 0; i < N; ++i) if (owner[size_t(i)] != i) rest.push_back(i);
    lay::parallelFor(int(rest.size()), threads, [&](int j) {
        if (isCancelled(prog)) return;
        const int i = rest[size_t(j)];
        finish(i, stab::deltaShapes(key[size_t(owner[size_t(i)])], img[size_t(i)], sm[size_t(i)], opt));
    });
    return out;
}

} // namespace gdx
