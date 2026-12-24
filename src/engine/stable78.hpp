// ============================================================================
//  ESTABLE 7/8: sin hervor y menos calculo en los metodos 7 (rotados) y 8 (hibrido).
//
//  Cada frame sigue siendo un Result plano (mismo exportador, mismos triggers, mismos objetos en pantalla), pero:
//   * FONDO FIJO: se pinta UNA vez, con esmero, sobre la mediana temporal. Cada frame reutiliza esas MISMAS formas y solo repinta la
//     zona donde la fuente cambia -> lo quieto no puede hervir y por frame se pinta una fraccion.
//   * CAMARA / todo en movimiento: cada frame parte del anterior (desplazado lo que se movio la imagen) y repinta lo que dejo de encajar.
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

// ---- Pulido (solo lo que se pinta UNA vez: fondo y fotogramas clave) ----
// 1) reciclar: quitar el 15 % de formas que menos aportan y volver a pintarlas donde hay mas error (1 pasada; 3 si `deep`).
// 2) afinar (1 pasada; 3 si `deep`): mover / estirar / girar cada forma para que encaje mejor. El rectangulo de fondo no se toca: no pueden salir huecos.
inline void polish(std::vector<Shape>& sh, const Image& t, int budget, uint32_t seed, int thr, bool deep, Progress* prog) {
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
        geo.setStartSize(0.15f);                        // rellenar con formas chicas: las grandes taparian detalle
        geo.setCanvasImage(renderShapes(all, W, H), back.r, back.g, back.b);
        auto extra = geo.run(budget - int(all.size()), z, 4, nullptr, 0.f, 0.f);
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
    for (int round = 0; round < 3; ++round) {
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

} // namespace stab
} // namespace gdx

namespace gdx {
namespace stab {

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

// Camara: frame a partir del anterior. false = dibujar de cero (corte de escena).
inline bool followFrame(const std::vector<Shape>& prev, const Image& prevImg, const Image& img, const Options& o,
                        int quality, uint32_t seed, std::vector<Shape>& out) {
    const int W = img.w, H = img.h, budget = o.budget;
    const size_t np = size_t(W) * H;
    int dx = 0, dy = 0;
    globalMotion(prevImg, img, dx, dy);
    double m[3] = {0, 0, 0};
    for (size_t p = 0; p < np; ++p) for (int k = 0; k < 3; ++k) m[k] += img.rgba[p * 4 + k];
    Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0; bg.z = 0;
    bg.r = uint8_t(m[0] / np + 0.5); bg.g = uint8_t(m[1] / np + 0.5); bg.b = uint8_t(m[2] / np + 0.5);
    std::vector<Shape> sh{bg};
    for (Shape s : prev) {
        if (isBackdrop(s, W, H)) continue;
        s.cx += float(dx); s.cy += float(dy);
        if (s.cx < -0.3f * s.w || s.cy < -0.3f * s.h || s.cx > W + 0.3f * s.w || s.cy > H + 0.3f * s.h) continue;
        s.z = int16_t(std::min(32000, int(s.z) + 1));
        sh.push_back(s);
    }
    refitVisible(sh, img, 255, true);
    const auto top = ownerMap(sh, W, H);
    std::vector<double> err(sh.size(), 0.0); std::vector<uint32_t> cnt(sh.size(), 0); double total = 0;
    const Image shown = renderShapes(sh, W, H);
    for (size_t p = 0; p < np; ++p) {
        double e = 0; for (int k = 0; k < 3; ++k) { const double d = double(shown.rgba[p * 4 + k]) - img.rgba[p * 4 + k]; e += d * d / 3.0; }
        total += e;
        if (top[p] >= 0) { err[size_t(top[p])] += e; ++cnt[size_t(top[p])]; }
    }
    total /= double(np);
    std::vector<char> drop(sh.size(), 0);
    std::vector<size_t> least;
    for (size_t i = 1; i < sh.size(); ++i) {
        if (cnt[i] != 0 && err[i] / cnt[i] > 4.0 * total + 60.0) drop[i] = 1; else least.push_back(i);
    }
    if (least.size() + 1 < prev.size() / 2) return false;
    std::stable_sort(least.begin(), least.end(), [&](size_t a, size_t b) { return cnt[a] < cnt[b]; });
    const size_t keepMax = size_t(std::max(1, budget - std::max(1, budget * 12 / 100)));     // 12 % libre para lo que entra
    size_t alive = least.size() + 1;
    for (size_t i : least) { if (alive <= keepMax && cnt[i] >= 6) break; drop[i] = 1; --alive; }
    std::vector<Shape> keep;
    for (size_t i = 0; i < sh.size(); ++i) if (!drop[i]) keep.push_back(sh[i]);
    sh = std::move(keep);
    Geo geo(img, seed);
    geo.setOrient(o.orient);
    for (int round = 0; round < 2 && int(sh.size()) < budget; ++round) {
        int z = 1; for (auto const& s : sh) z = std::max<int>(z, s.z + 1);
        if (z > 31000) break;
        geo.setCanvasImage(renderShapes(sh, W, H), bg.r, bg.g, bg.b);
        auto extra = geo.run(budget - int(sh.size()), z, quality, nullptr, 0.f, 0.f);
        sh.insert(sh.end(), extra.begin(), extra.end());
        refitVisible(sh, img, 255, true);
    }
    confineShapes(sh, W, H);
    compactZ(sh, W, H);
    out = std::move(sh);
    return true;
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

} // namespace stab

// Sustituye a convertFrames() en los metodos 7/8. `firstOnly` = vista previa.
//
// REGLA DE TIEMPO (v0.5.20): no tardar mas que la 0.5.15.
//   * Vista previa = UN frame, igual que la 0.5.15 (mas una pasada de reciclado, que cuesta centesimas).
//   * Cada frame busca al MISMO nivel que la 0.5.15; solo el fondo (una vez) y los frames arrastrados buscan un nivel mas.
//   * Si en un frame de prueba sale peor que la 0.5.15 (anime, colores planos), se calcula como en la 0.5.15.
//   * Las mascaras de movimiento se calculan a baja resolucion.
//   * Camara en movimiento: el GIF se parte en tramos que se calculan en paralelo con tus hilos.
//   * "Calidad de calculo" Alto/Maximo activa el pulido y afinado extra (mas lento).
inline std::vector<Result> convertStable(const GifData& g, const GifPlan& plan, Method method, const Options& opt,
                                         Progress* prog, int threads, bool firstOnly = false) {
    const int N = plan.count();
    if (N < 2 || (method != Method::Geometrize && method != Method::Hybrid)) return convertFrames(g, plan, method, opt, prog, threads);
    const int thr = std::clamp(opt.alphaThreshold, 1, 255), budget = std::max(1, opt.budget);
    const bool deep = opt.quality >= 2;
    const int level = effectiveQuality(opt);                        // el nivel de busqueda que usaria la 0.5.15

    int W, H; geoRasterSize(g.frames[size_t(plan.idx[0])], opt, true, W, H);
    while (int64_t(W) * H * N > 24000000LL && std::max(W, H) > 96) { W = std::max(1, W * 9 / 10); H = std::max(1, H * 9 / 10); }
    const size_t np = size_t(W) * H;
    auto load = [&](int i) {
        Image im = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
        return opt.grayscale ? toGrayscale(im) : im;
    };

    if (firstOnly) {                                                // vista previa: un solo frame
        const Image im = load(0);
        std::vector<Shape> sh = stab::paintBest(im, method, budget, opt, level);
        stab::polish(sh, im, budget, opt.seed + 31u, thr, false, prog);
        report(prog, 1.f);
        return {stab::wrap(std::move(sh), W, H, im, opt)};
    }

    std::vector<Image> img(static_cast<size_t>(N)), low(static_cast<size_t>(N));
    int lw, lh; fitSize(W, H, std::min(192, std::max(W, H)), lw, lh);
    lay::parallelFor(N, threads, [&](int i) {
        img[size_t(i)] = load(i);
        low[size_t(i)] = lay::blur3(resizeArea(img[size_t(i)], lw, lh), thr);
    });
    if (isCancelled(prog)) return {};
    // fondo = mediana temporal; mascara (a baja resolucion) = donde cada frame difiere de el
    const Image lowMed = lay::temporalMedian(low, thr);
    std::vector<std::vector<uint8_t>> mask(static_cast<size_t>(N));
    std::vector<double> area(static_cast<size_t>(N), 0.0);
    lay::parallelFor(N, threads, [&](int i) {
        const std::vector<uint8_t> m = lay::changeMask(low[size_t(i)], lowMed, 24, std::max(1, (4 * lw + W / 2) / W), thr);      // 4 px de margen en el original
        std::vector<uint8_t> full(np, 0);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) full[size_t(y) * W + x] = m[size_t(y * lh / H) * lw + size_t(x * lw / W)];
        double a = 0; for (uint8_t v : m) a += v;
        area[size_t(i)] = a / double(m.size());
        mask[size_t(i)] = std::move(full);
    });
    double meanArea = 0; for (double a : area) meanArea += a / N;
    report(prog, 0.05f);

    std::vector<Result> out(static_cast<size_t>(N));
    std::atomic<int> done{0};
    // RED DE SEGURIDAD: cuanto rinde la 0.5.15 en un frame de muestra. Si el modo estable sale claramente peor ahi, se usa la 0.5.15.
    auto plainPsnr = [&](int i) {
        Result r = convert(g.frames[size_t(plan.idx[size_t(i)])], method, opt, nullptr);
        lay::normalizeRaster(r, W, H);
        return computePsnr(img[size_t(i)], renderShapes(r.shapes, W, H), thr);
    };

    if (meanArea > 0.45) {                                              // ---- camara / casi todo se mueve ----
        // un tramo por hilo: cada tramo empieza con un frame nuevo y los siguientes arrastran sus formas
        {
            const int p = std::max(1, N / 2);
            std::vector<Shape> key, sh; double ref = 0;
            lay::parallelFor(2, threads, [&](int k) { if (k == 0) key = stab::paintBest(img[size_t(p) - 1], method, budget, opt, level); else ref = plainPsnr(p); });
            if (stab::followFrame(key, img[size_t(p) - 1], img[size_t(p)], opt, std::min(5, level + 1), opt.seed + uint32_t(p), sh)
                && computePsnr(img[size_t(p)], renderShapes(sh, W, H), thr) < ref - 0.8)
                return convertFrames(g, plan, method, opt, prog, threads);
        }
        const int parts = std::clamp(std::min(threads, N / 6), 1, 8);
        lay::parallelFor(parts, threads, [&](int k) {
            const int first = N * k / parts, last = N * (k + 1) / parts;
            std::vector<Shape> prev;
            double keyPsnr = 0; int rejected = 0;
            for (int i = first; i < last; ++i) {
                if (isCancelled(prog)) return;
                std::vector<Shape> sh;
                bool ok = i > first && rejected < 4 && stab::followFrame(prev, img[size_t(i) - 1], img[size_t(i)], opt, std::min(5, level + 1), opt.seed + uint32_t(i), sh);
                if (ok && computePsnr(img[size_t(i)], renderShapes(sh, W, H), thr) < keyPsnr - 1.5) { ok = false; ++rejected; }
                if (!ok) {
                    sh = stab::paintBest(img[size_t(i)], method, budget, opt, level);
                    keyPsnr = computePsnr(img[size_t(i)], renderShapes(sh, W, H), thr);      // referencia ANTES de pulir
                    stab::polish(sh, img[size_t(i)], budget, opt.seed + 31u, thr, deep, prog);
                    if (rejected < 4) rejected = 0;
                }
                prev = sh;
                out[size_t(i)] = stab::wrap(std::move(sh), W, H, img[size_t(i)], opt);
                report(prog, 0.05f + 0.95f * float(done.fetch_add(1) + 1) / float(N));
            }
        });
        return out;
    }

    // ---- fondo fijo ----
    const Image med = lay::temporalMedian(img, thr);
    // parte del presupuesto reservada a lo que se mueve, segun cuanto detalle tiene
    auto detail = [&](const Image& im, const std::vector<uint8_t>* m) {
        double e = 0;
        for (int y = 0; y < H; y += 2) for (int x = 0; x < W; x += 2) {
            if (m && !(*m)[size_t(y) * W + x]) continue;
            const uint8_t* c = im.at(x, y); const uint8_t* r = im.at(std::min(W - 1, x + 2), y); const uint8_t* d = im.at(x, std::min(H - 1, y + 2));
            int v = 0; for (int k = 0; k < 4; ++k) v = std::max({v, std::abs(int(r[k]) - c[k]), std::abs(int(d[k]) - c[k])});
            e += 0.05 + std::min(1.0, double(v) / 60.0);
        }
        return e;
    };
    double mine = 0; for (int i = 0; i < N; ++i) mine += detail(img[size_t(i)], &mask[size_t(i)]) / N;
    const double share = std::clamp(mine / std::max(1.0, mine + detail(med, nullptr)) * 1.3, 0.06, 0.5);
    const int bgBudget = std::max(1, int(std::lround(budget * (1.0 - share))));
    const bool opaque = lay::opaqueCount(med, thr) == np;
    const int probe = int(std::max_element(area.begin(), area.end()) - area.begin());        // el frame con mas movimiento
    std::vector<Shape> still;
    double probeRef = 0;
    lay::parallelFor(2, threads, [&](int k) {            // a la vez: el fondo y la referencia de la red de seguridad
        if (k == 0) still = stab::paintBest(med, method, bgBudget, opt, std::min(5, level + 1));         // una sola vez: un nivel mas
        else probeRef = plainPsnr(probe);
    });
    if (opaque && (still.empty() || !stab::isBackdrop(still[0], W, H))) {   // 8: fondo liso debajo, asi nunca quedan huecos
        for (auto& s : still) s.z = int16_t(std::min(32000, int(s.z) + 1));
        double m[3] = {0, 0, 0};
        for (size_t p = 0; p < np; ++p) for (int k = 0; k < 3; ++k) m[k] += med.rgba[p * 4 + k];
        Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0; bg.z = 0;
        bg.r = uint8_t(m[0] / np + 0.5); bg.g = uint8_t(m[1] / np + 0.5); bg.b = uint8_t(m[2] / np + 0.5);
        still.insert(still.begin(), bg);
    }
    stab::polish(still, med, bgBudget, opt.seed + 31u, thr, deep, prog);
    const auto top = stab::ownerMap(still, W, H);
    std::vector<uint32_t> seen(still.size(), 0);
    for (int32_t t : top) if (t >= 0) ++seen[size_t(t)];
    report(prog, 0.15f);

    auto frame = [&](int i) {
        std::vector<uint8_t> m = mask[size_t(i)];
        const Image& target = img[size_t(i)];
        std::vector<uint32_t> inside(still.size(), 0);
        std::vector<char> drop(still.size(), 0);
        for (size_t p = 0; p < np; ++p) if (top[p] >= 0) {
            if (m[p]) ++inside[size_t(top[p])];
            if (target.rgba[p * 4 + 3] < thr) drop[size_t(top[p])] = 1;              // ahi este frame es transparente
        }
        for (size_t s = 0; s < still.size(); ++s) {
            if (opaque && s == 0) continue;
            if (seen[s] == 0 || inside[s] * 10 >= seen[s] * 6) drop[s] = 1;        // casi toda en la zona que cambia
        }
        for (size_t p = 0; p < np; ++p) if (top[p] >= 0 && drop[size_t(top[p])]) m[p] = 1;
        std::vector<Shape> sh;
        for (size_t s = 0; s < still.size(); ++s) if (!drop[s]) sh.push_back(still[s]);
        const size_t first = sh.size();
        stab::paintInMask(sh, target, m, budget, opt, level, opt.seed + 1009u);
        if (int(sh.size()) > budget) sh.resize(size_t(budget));
        if (deep) stab::refineMoving(sh, first, target, m, thr, 2, opt.seed + 1009u);
        confineShapes(sh, W, H);
        compactZ(sh, W, H);
        return sh;
    };
    std::vector<Shape> probeShapes = frame(probe);
    if (computePsnr(img[size_t(probe)], renderShapes(probeShapes, W, H), thr) < probeRef - 0.3)
        return convertFrames(g, plan, method, opt, prog, threads);

    lay::parallelFor(N, threads, [&](int i) {
        if (isCancelled(prog)) return;
        std::vector<Shape> sh = i == probe ? probeShapes : frame(i);
        out[size_t(i)] = stab::wrap(std::move(sh), W, H, img[size_t(i)], opt);
        report(prog, 0.15f + 0.85f * float(done.fetch_add(1) + 1) / float(N));
    });
    return out;
}

} // namespace gdx
