// ============================================================================
//  Anti-ruido (v0.5.16): FONDO ANCLADO
//  El ruido entre frames ("hervor") sale de trazar cada frame desde cero: algo quieto en el GIF queda armado con otras
//  formas en cada frame. Aqui lo quieto se traza UNA vez (con el metodo elegido) y cada frame solo pone un parche donde
//  la FUENTE cambia. La mascara compara fuente contra fuente (no contra el dibujo aproximado), asi que una zona quieta
//  no recibe parches nunca: hervor cero por construccion.
//  Se rellena un LayeredAnim (still + patches), asi que vista previa, cadena, anti-lag, zona, etc. son los de siempre.
// ============================================================================
#pragma once
#include "layered.hpp"
#include "lsa_methods.hpp"

namespace gdx {
namespace anti {

// Metodos cuyo resultado se calcula frame a frame (los que hierven). 1-8 (planos) y 21, 23, 24, 29.
// `methodNo` = numero de metodo tal como lo ve el usuario.
inline bool anchorable(int methodNo) { return (methodNo >= 1 && methodNo <= 8) || methodNo == 21 || methodNo == 23 || methodNo == 24 || methodNo == 29; }
inline bool stabilizable(int methodNo) { return methodNo >= 9 && methodNo <= 17; }      // estilos de tinta: se limpia la fuente

struct Source {
    int W = 0, H = 0, thr = 128;
    bool opaqueAll = true;
    double noise = 0;
    std::vector<Image> orig, fr;                 // orig = frame al raster; fr = sin dither
    Image med;                                   // fondo (mediana temporal)
    std::vector<std::vector<uint8_t>> mask;      // donde cambia cada frame respecto al fondo
};

inline Source prepare(const GifData& g, const GifPlan& plan, const Options& base, const LayeredOptions& lo, int W, int H, int threads) {
    Source S; S.W = W; S.H = H; S.thr = std::clamp(base.alphaThreshold, 1, 255);
    const int N = plan.count(), tol = std::clamp(lo.tol, 4, 120);
    auto load = [&](int i) { Image im = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H); if (base.grayscale) im = toGrayscale(im); return im; };
    lay::DenoiseCfg dc;
    { std::vector<Image> smp; for (int k : {0, N / 2, N - 1}) smp.push_back(load(std::clamp(k, 0, N - 1))); dc = lay::chooseDenoise(smp, S.thr); }
    S.noise = dc.noise;
    S.orig.resize(size_t(N)); S.fr.resize(size_t(N)); S.mask.resize(size_t(N));
    std::vector<Image> sm(static_cast<size_t>(N));
    lay::parallelFor(N, threads, [&](int i) {
        S.orig[size_t(i)] = load(i);
        S.fr[size_t(i)] = lo.denoise ? lay::applyDenoise(S.orig[size_t(i)], S.thr, dc) : S.orig[size_t(i)];
        sm[size_t(i)] = lay::blur3(S.fr[size_t(i)], S.thr);
    });
    S.med = lay::temporalMedian(S.fr, S.thr);
    {   // lo que cambia en mas de la mitad de los frames no es fondo: se rellena con el entorno
        const Image ref = lay::blur3(S.med, S.thr);
        std::vector<uint8_t> valid(size_t(W) * H, 1); size_t bad = 0;
        for (size_t p = 0; p < valid.size(); ++p) {
            if (S.med.rgba[p * 4 + 3] < S.thr) continue;
            int dev = 0; for (int i = 0; i < N; ++i) if (lay::pixDiff(&sm[size_t(i)].rgba[p * 4], &ref.rgba[p * 4], S.thr) > tol) ++dev;
            if (dev * 2 > N) { valid[p] = 0; ++bad; }
        }
        if (bad) lay::pushPull(S.med, valid);
    }
    const Image smMed = lay::blur3(S.med, S.thr);
    lay::parallelFor(N, threads, [&](int i) { S.mask[size_t(i)] = lay::changeMask(sm[size_t(i)], smMed, tol, lo.grow, S.thr); });
    for (const Image& im : S.orig) if (lay::opaqueCount(im, S.thr) != size_t(W) * H) { S.opaqueAll = false; break; }
    return S;
}

// Como lay::traceHybrid, pero los rectangulos girados NO pueden salirse de la capa: un parche que pisa una zona quieta
// vuelve a meter hervor. Misma base BSP, misma busqueda, mas la restriccion (Geo::setValid).
inline Result paintInside(const Image& layer, const Image& target, const Image* under, int budget,
                          const Options& base, double bspFrac, int quality, uint32_t seed) {
    const int W = target.w, H = target.h;
    Result out = lay::traceLayer(layer, std::max(1, int(budget * bspFrac)), base, 0);
    if (budget < int(out.shapes.size()) + 3) return out;
    std::vector<uint8_t> valid(size_t(W) * H, 0);
    for (size_t p = 0; p < valid.size(); ++p) valid[p] = layer.rgba[p * 4 + 3] >= base.alphaThreshold ? 1 : 0;
    Geo geo(target, seed);
    if (base.sizeFloor > 0.f) geo.setSizeFloor(base.sizeFloor);
    geo.setOrient(base.orient);
    geo.setValid(valid);
    auto paint = [&](int count, int z0) {
        Image c = *under;
        lay::paintOver(c, renderShapes(out.shapes, W, H));
        geo.setCanvasImage(c, 128, 128, 128);
        auto extra = geo.run(count, z0, quality, nullptr, 0.f, 0.f);
        out.shapes.insert(out.shapes.end(), extra.begin(), extra.end());
        return !extra.empty();
    };
    paint(budget - int(out.shapes.size()), 1);
    for (int round = 0; round < 2; ++round) {
        refitVisible(out.shapes, target, 255, true);
        const int freed = budget - int(out.shapes.size());
        if (freed < std::max(4, budget / 100)) break;
        int zNext = 1; for (auto const& s : out.shapes) zNext = std::max<int>(zNext, s.z + 1);
        if (zNext > 31000 || !paint(freed, zNext)) break;
    }
    refitVisible(out.shapes, target, 255, true);
    if (int(out.shapes.size()) > budget) out.shapes.resize(size_t(budget));
    confineShapes(out.shapes, W, H);
    compactZ(out.shapes, W, H);
    return out;
}

// "Detalle" que hay que dibujar dentro de una mascara (nullptr = imagen entera): los bordes cuestan objetos, lo plano casi nada.
inline double detail(const Image& im, const std::vector<uint8_t>* mask) {
    double e = 0;
    for (int y = 0; y < im.h; ++y) for (int x = 0; x < im.w; ++x) {
        if (mask && !(*mask)[size_t(y) * im.w + x]) continue;
        const uint8_t* c = im.at(x, y); const uint8_t* r = im.at(std::min(im.w - 1, x + 1), y); const uint8_t* d = im.at(x, std::min(im.h - 1, y + 1));
        int m = 0; for (int k = 0; k < 4; ++k) m = std::max({m, std::abs(int(r[k]) - c[k]), std::abs(int(d[k]) - c[k])});
        e += 0.05 + std::min(1.0, double(m) / 60.0);
    }
    return e;
}

// Traza una capa con el metodo pedido. `under` = lo que ya se ve debajo (solo 7/8 y LSA, que pintan sobre ello).
inline Result trace(int methodNo, const Image& layer, const Image& target, const Image* under, int budget,
                    const Options& base, const LayeredOptions& lo, bool opaque, int quality, uint32_t seed) {
    Result r; r.rasterW = layer.w; r.rasterH = layer.h; r.aspect = layer.h > 0 ? float(layer.w) / layer.h : 1.f;
    if (budget < 1 || lay::opaqueCount(layer, base.alphaThreshold) == 0) return r;
    if (methodNo <= 6 || (methodNo <= 8 && !under)) {      // 7/8 sin nada debajo (fondo): el metodo normal EXACTO
        Options o = base;
        o.quality = quality;
        o.budget = std::clamp(budget, 1, 80000); o.maxRaster = std::clamp(std::max(layer.w, layer.h), 32, 2048);
        o.grayscale = false; o.mainChannels = false; o.colorChannels = false; o.maxChannels = 0;
        r = convert(layer, Method(methodNo - 1), o, nullptr);
        lay::normalizeRaster(r, layer.w, layer.h);
        r.mono = false; r.colored = false; r.textRows.clear();
        return r;
    }
    if (!opaque) return lay::traceLayer(layer, budget, base, 0);
    const double bsp = methodNo == 7 ? 0.04 : methodNo == 8 ? 0.30 : std::clamp<double>(lo.bspFrac, 0.05, 1.0);
    r = under ? paintInside(layer, target, under, budget, base, bsp, quality, seed)          // parche: sin salirse de lo que cambia
              : lay::traceHybrid(layer, target, nullptr, budget, base, bsp, quality, seed);  // fondo (o frame entero)
    if (methodNo == 23 && !under && !r.shapes.empty()) {                    // 23: ademas afina cada forma
        lsa::refineShapes(r.shapes, target, under, base.alphaThreshold, std::clamp(quality, 1, 3), seed, 20000L + long(r.shapes.size()) * 300L);
        confineShapes(r.shapes, layer.w, layer.h); compactZ(r.shapes, layer.w, layer.h);
    }
    return r;
}

// ---- Memoria de formas (7 y 8 cuando no sirve el fondo fijo: camara o todo en movimiento) ----
// Cada frame parte de las formas del anterior, desplazadas lo que se movio la imagen; se descartan solo las que dejaron de encajar
// y se pinta lo que falta. Las formas "viajan" con la imagen en vez de sortearse de nuevo en cada frame.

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

// Devuelve false si hay que dibujar el frame desde cero (corte de escena: casi nada de lo anterior sirve).
static constexpr int kFree = 12;                     // % del presupuesto que se libera en cada frame
inline bool coherentFrame(const std::vector<Shape>& prev, const Image& prevImg, const Image& img, int budget, int quality,
                          uint32_t seed, float sizeFloor, float orient, std::vector<Shape>& out) {
    const int W = img.w, H = img.h;
    const size_t np = size_t(W) * H;
    int dx = 0, dy = 0;
    globalMotion(prevImg, img, dx, dy);
    double mr = 0, mg = 0, mb = 0;
    for (size_t p = 0; p < np; ++p) { mr += img.rgba[p * 4]; mg += img.rgba[p * 4 + 1]; mb += img.rgba[p * 4 + 2]; }
    Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0; bg.z = 0;
    bg.r = uint8_t(mr / np + 0.5); bg.g = uint8_t(mg / np + 0.5); bg.b = uint8_t(mb / np + 0.5);
    std::vector<Shape> sh{bg};
    for (Shape s : prev) {
        if (s.w >= W - 0.5f && s.h >= H - 0.5f) continue;                  // el fondo plano anterior
        s.cx += float(dx); s.cy += float(dy);
        if (s.cx < -0.3f * s.w || s.cy < -0.3f * s.h || s.cx > W + 0.3f * s.w || s.cy > H + 0.3f * s.h) continue;
        s.z = int16_t(std::min(32000, int(s.z) + 1));
        sh.push_back(s);
    }
    refitVisible(sh, img, 255, true);                                     // recolorea y quita lo tapado
    // error medio de lo que cada forma deja VISIBLE
    std::vector<size_t> order(sh.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sh[a].z < sh[b].z; });
    std::vector<int32_t> top(np, -1);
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
    std::vector<double> err(sh.size(), 0.0); std::vector<uint32_t> cnt(sh.size(), 0); double total = 0;
    const Image shown = renderShapes(sh, W, H);
    for (size_t p = 0; p < np; ++p) {
        double e = 0; for (int k = 0; k < 3; ++k) { const double d = double(shown.rgba[p * 4 + k]) - img.rgba[p * 4 + k]; e += d * d / 3.0; }
        total += e;
        if (top[p] >= 0) { err[size_t(top[p])] += e; ++cnt[size_t(top[p])]; }
    }
    total /= double(np);
    std::vector<char> drop(sh.size(), 0);
    size_t fitting = 1;
    for (size_t i = 1; i < sh.size(); ++i) { if (cnt[i] != 0 && err[i] / cnt[i] > 4.0 * total + 60.0) drop[i] = 1; else ++fitting; }
    if (fitting < prev.size() / 2) return false;
    // reciclar las que casi no se ven: quitarlas apenas cambia la imagen y deja presupuesto para lo que ENTRA por los bordes
    std::vector<size_t> least;
    for (size_t i = 1; i < sh.size(); ++i) if (!drop[i]) least.push_back(i);
    std::stable_sort(least.begin(), least.end(), [&](size_t a, size_t b) { return cnt[a] < cnt[b]; });
    const size_t keepMax = size_t(std::max(1, budget - std::max(1, budget * kFree / 100)));
    size_t alive = least.size() + 1;
    for (size_t i : least) { if (alive <= keepMax && cnt[i] >= 6) break; drop[i] = 1; --alive; }
    std::vector<Shape> keep;
    for (size_t i = 0; i < sh.size(); ++i) if (!drop[i]) keep.push_back(sh[i]);
    sh = std::move(keep);
    if (int(sh.size()) > budget) sh.resize(size_t(budget));
    Geo geo(img, seed);
    if (sizeFloor > 0.f) geo.setSizeFloor(sizeFloor);
    geo.setOrient(orient);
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

} // namespace anti

inline LayeredAnim buildAnchored(const GifData& g, const GifPlan& plan, const Options& base0, const LayeredOptions& lo,
                                 Progress* prog, int threads) {
    LayeredAnim A;
    const int N = plan.count();
    if (N < 2 || g.frames.empty()) { A.note = "Hacen falta al menos 2 frames"; return A; }
    const int m = lo.anchor;
    // 1-8: "Calidad de calculo (metodos 7 y 8)"; 21/23/24/29: "Duracion de calculo (18-29)"
    Options base = base0;
    // 7/8 como minimo en "Alta": a 1000 objetos gana varios dB y cuesta decimas de segundo por frame
    const int quality = (m == 7 || m == 8) ? std::clamp(std::max(base0.quality, 2), 0, 5) : m <= 8 ? std::clamp(base0.quality, 0, 3) : std::clamp(lo.effort, 0, 5);
    base.quality = quality; base.edgeWeight = 0.f; base.sizeFloor = lo.sizeFloor; base.orient = lo.orient;

    int mr = std::clamp(base.maxRaster, 64, 1024), W, H;
    fitSize(g.w, g.h, mr, W, H);
    while (int64_t(W) * H * N > 9000000LL && mr > 64) { mr = int(mr * 0.88); fitSize(g.w, g.h, mr, W, H); }
    A.W = W; A.H = H; A.frames = N;
    anti::Source S = anti::prepare(g, plan, base, lo, W, H, threads);
    A.noise = S.noise;
    report(prog, 0.08f);
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    const int thr = S.thr;
    const size_t np = size_t(W) * H;

    A.restOf.assign(size_t(N), -1);
    A.patchOf.assign(size_t(N), -1);
    std::vector<double> area(size_t(N), 0.0);
    double meanArea = 0;
    for (int i = 0; i < N; ++i) { for (uint8_t v : S.mask[size_t(i)]) area[size_t(i)] += v; meanArea += area[size_t(i)] / N; }
    // reutilizar el parche de un frame identico (pausas, idas y vueltas)
    std::vector<int> keepers;
    const double reuseArea = double(std::clamp(lo.reuse, 0.f, 0.2f)) * double(np);
    int sw, sh; fitSize(W, H, 96, sw, sh);
    std::vector<Image> low(static_cast<size_t>(N));
    lay::parallelFor(N, threads, [&](int i) { low[size_t(i)] = resizeArea(S.fr[size_t(i)], sw, sh); });
    const double scale = double(np) / (double(sw) * sh);
    for (int i = 0; i < N; ++i) {
        int best = -1;
        for (int j : keepers) {
            size_t coarse = 0;
            for (size_t p = 0; p < size_t(sw) * sh; ++p) if (lay::pixDiff(&low[size_t(i)].rgba[p * 4], &low[size_t(j)].rgba[p * 4], thr) > lo.tol) ++coarse;
            if (double(coarse) * scale > 4.0 * reuseArea) continue;          // claramente distintos
            size_t diff = 0;
            for (size_t p = 0; p < np && double(diff) <= reuseArea; ++p)
                if ((S.mask[size_t(i)][p] || S.mask[size_t(j)][p]) && lay::pixDiff(&S.fr[size_t(i)].rgba[p * 4], &S.fr[size_t(j)].rgba[p * 4], thr) > lo.tol) ++diff;
            if (reuseArea > 0 && double(diff) <= reuseArea) { best = j; break; }
        }
        if (best >= 0) A.patchOf[size_t(i)] = best;
        else { A.patchOf[size_t(i)] = i; keepers.push_back(i); }
    }

    // presupuesto: el total es el mismo de siempre (objetos por frame x frames)
    const double T = std::max(40.0, std::min(double(lo.perFrame) * N, double(lo.maxTotal) - lay::triggerReserve(N, N) - std::max(0, lo.channels)));
    A.budgetTotal = int(T);
    std::vector<double> need(size_t(N), 0.0);
    double sumNeed = 0;
    for (int i : keepers) if (area[size_t(i)] > 0) { need[size_t(i)] = anti::detail(S.fr[size_t(i)], &S.mask[size_t(i)]); sumNeed += need[size_t(i)]; }
    const double needBg = anti::detail(S.med, nullptr) * std::pow(double(N), 0.3);                   // el fondo se ve en todos los frames
    const double cap = std::min(0.6 * T, std::max(1.0, double(lo.anchorBg)) * double(lo.perFrame));   // tope de objetos visibles
    const int stillBudget = int(std::clamp(T * needBg / std::max(1.0, needBg + sumNeed), std::min(cap, 0.5 * double(lo.perFrame)), cap));
    A.still = anti::trace(m, S.med, S.med, nullptr, stillBudget, base, lo, S.opaqueAll, quality, base.seed);
    A.still.rasterW = W; A.still.rasterH = H; A.still.aspect = float(W) / float(H);
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    report(prog, 0.3f);

    Image C0 = S.med; for (size_t p = 3; p < C0.rgba.size(); p += 4) C0.rgba[p] = 0;
    lay::paintOver(C0, renderShapes(A.still.shapes, W, H));

    A.patches.resize(size_t(N));
    for (auto& r : A.patches) { r.rasterW = W; r.rasterH = H; r.aspect = float(W) / float(H); }
    const double dp = std::max(0.0, T - double(A.still.shapes.size())) / std::max(1.0, sumNeed);
    auto tracePatch = [&](int i) {
        if (area[size_t(i)] <= 0) return;
        const Image layer = lay::maskedImage(S.fr[size_t(i)], S.mask[size_t(i)]);
        const int bud = int(std::clamp(dp * need[size_t(i)], 6.0, std::max(6.0, std::min(1.5 * double(lo.perFrame), area[size_t(i)] / 1.5))));
        // la misma semilla en todos los frames: a fuente parecida, trazado parecido
        A.patches[size_t(i)] = anti::trace(m, layer, S.fr[size_t(i)], &C0, bud, base, lo, S.opaqueAll, quality, base.seed + 1009u);
    };
    // metodos 1-8: el normal EXACTO (mismo convert() y mismo frame original que sin anti-ruido)
    auto plainFrame = [&](int i) {
        if (m > 8) return anti::trace(m, S.orig[size_t(i)], S.orig[size_t(i)], nullptr, lo.perFrame, base, lo, S.opaqueAll, quality, base.seed);
        Options o = base0; o.budget = lo.perFrame; if (m == 7 || m == 8) o.quality = quality;
        Result r = convert(g.frames[size_t(plan.idx[size_t(i)])], Method(m - 1), o, nullptr);
        lay::normalizeRaster(r, W, H);
        return r;
    };

    // RED DE SEGURIDAD: se trazan primero unos frames de muestra. Si el metodo normal se ve claramente mejor (camara en movimiento,
    // todo cambia) no se ancla nada y no se pierde tiempo trazando parches que se iban a tirar.
    std::vector<int> smp;
    for (int i : {0, N / 3, (2 * N) / 3}) { const int j = A.patchOf[size_t(i)]; if (std::find(smp.begin(), smp.end(), j) == smp.end()) smp.push_back(j); }
    std::vector<Result> plain(smp.size());
    std::vector<double> pa(smp.size(), 0.0), pn(smp.size(), 0.0);
    const Image bg0 = renderShapes(A.still.shapes, W, H);
    lay::parallelFor(int(smp.size()), threads, [&](int k) {
        if (isCancelled(prog)) return;
        const int i = smp[size_t(k)];
        tracePatch(i);
        Image comp; comp.w = W; comp.h = H; comp.rgba.assign(np * 4, 0);
        lay::paintOver(comp, bg0);
        lay::paintOver(comp, renderShapes(A.patches[size_t(i)].shapes, W, H));
        plain[size_t(k)] = plainFrame(i);
        pa[size_t(k)] = computePsnr(S.orig[size_t(i)], comp, thr);
        pn[size_t(k)] = computePsnr(S.orig[size_t(i)], renderShapes(plain[size_t(k)].shapes, W, H), thr);
    });
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    double sa = 0, sn = 0;
    for (size_t k = 0; k < smp.size(); ++k) { sa += pa[k] / double(smp.size()); sn += pn[k] / double(smp.size()); }
    const bool fallback = sa < sn - 0.3;
    report(prog, 0.45f);

    std::vector<int> todo;
    const bool memory = fallback && (m == 7 || m == 8) && S.opaqueAll;
    if (fallback) {
        A.still.shapes.clear();
        for (int i = 0; i < N; ++i) A.patchOf[size_t(i)] = i;
        for (size_t k = 0; k < smp.size(); ++k) A.patches[size_t(smp[k])] = std::move(plain[k]);
        for (int i = 0; i < N; ++i) if (std::find(smp.begin(), smp.end(), i) == smp.end()) todo.push_back(i);
        A.note = "Anti-ruido sin efecto en este GIF (se mueve demasiado): se uso el metodo normal para no perder calidad.";
    } else {
        for (int i : keepers) if (std::find(smp.begin(), smp.end(), i) == smp.end()) todo.push_back(i);
    }
    if (memory) {                               // en orden: cada frame parte del anterior
        int rejected = 0;
        for (int i = 1; i < N; ++i) {
            if (isCancelled(prog)) break;
            std::vector<Shape> sh;
            bool ok = rejected < 3 && anti::coherentFrame(A.patches[size_t(i) - 1].shapes, S.orig[size_t(i) - 1], S.orig[size_t(i)], lo.perFrame,
                                                         quality, base.seed + uint32_t(i), base0.sizeFloor, base0.orient, sh);
            // la calidad manda: si arrastrar las formas sale claramente peor que dibujar de cero, se dibuja de cero
            if (ok && computePsnr(S.orig[size_t(i)], renderShapes(sh, W, H), thr) < sn - 1.5) { ok = false; ++rejected; }
            else if (ok) rejected = 0;
            if (ok) { Result& r = A.patches[size_t(i)]; r.rasterW = W; r.rasterH = H; r.aspect = float(W) / float(H); r.shapes = std::move(sh); }
            else A.patches[size_t(i)] = plainFrame(i);
            report(prog, 0.45f + 0.5f * float(i) / float(N));
        }
        todo.clear();
        A.note = "Camara o mucho movimiento: las formas se arrastran de un frame al siguiente para que hierva menos.";
    }
    std::atomic<int> done{0};
    lay::parallelFor(int(todo.size()), threads, [&](int k) {
        if (isCancelled(prog)) return;
        const int i = todo[size_t(k)];
        if (fallback) A.patches[size_t(i)] = plainFrame(i); else tracePatch(i);
        report(prog, 0.45f + 0.5f * float(done.fetch_add(1) + 1) / float(std::max<size_t>(1, todo.size())));
    });
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    for (int i = 0; i < N; ++i)
        if (A.patchOf[size_t(i)] >= 0 && A.patches[size_t(A.patchOf[size_t(i)])].shapes.empty()) A.patchOf[size_t(i)] = -1;

    // colores en canales: una paleta comun para el fondo y los parches (el canal 1 nunca)
    A.firstChannel = std::clamp(lo.firstChannel, 2, 998);
    if (lo.channels > 0) {
        const int K = std::clamp(lo.channels, 2, 999 - A.firstChannel + 1);
        std::map<uint32_t, double> hist;
        auto addHist = [&](const Result& r) { for (auto& sh : r.shapes) hist[lay::colKey(sh.r, sh.g, sh.b)] += double(sh.w) * sh.h + 1.0; };
        addHist(A.still); for (auto& r : A.patches) addHist(r);
        const auto pal = lay::buildPalette(hist, K);
        std::vector<char> used(pal.size(), 0);
        auto remap = [&](Result& r) {
            for (auto& sh : r.shapes) {
                const double c[3] = {double(sh.r), double(sh.g), double(sh.b)}; size_t bi = 0; double bd = 1e300;
                for (size_t j = 0; j < pal.size(); ++j) { const double pc[3] = {double(pal[j][0]), double(pal[j][1]), double(pal[j][2])}; const double d = lay::colDist(c, pc); if (d < bd) { bd = d; bi = j; } }
                sh.r = pal[bi][0]; sh.g = pal[bi][1]; sh.b = pal[bi][2]; used[bi] = 1;
            }
            r.colored = true; r.mono = false;
        };
        remap(A.still); for (auto& r : A.patches) remap(r);
        for (size_t j = 0; j < pal.size(); ++j) if (used[j]) A.palette.push_back(pal[j]);
    }

    A.psnr.assign(size_t(N), 0.0);
    const Image bg = renderShapes(A.still.shapes, W, H);
    lay::parallelFor(N, threads, [&](int i) {
        Image comp; comp.w = W; comp.h = H; comp.rgba.assign(np * 4, 0);
        lay::paintOver(comp, bg);
        const int j = A.patchOf[size_t(i)];
        if (j >= 0) lay::paintOver(comp, renderShapes(A.patches[size_t(j)].shapes, W, H));
        A.psnr[size_t(i)] = computePsnr(S.orig[size_t(i)], comp, thr);
    });
    A.zRest = lay::maxZ(A.still) + 1; A.zPatch = A.zRest + 1;
    double sum = 0, mn = 1e9;
    for (double p : A.psnr) { sum += p; mn = std::min(mn, p); }
    A.psnrAvg = sum / N; A.psnrMin = mn;
    report(prog, 1.f);
    return A;
}

// Estilos de tinta (9-17). No tienen "papel" con el que un parche pueda tapar el fondo, asi que no van por capas: cada frame
// sigue siendo un Result plano (mismos canales negro / blanco), pero en las zonas que NUNCA se mueven todos los frames llevan
// exactamente las mismas formas (las del fondo). Solo la zona en movimiento usa las formas propias del frame.
inline std::vector<Result> convertInkStable(const GifData& g, const GifPlan& plan, Method method, const Options& opt,
                                            Progress* prog, int threads, int tol) {
    const int N = plan.count();
    if (N < 2) return convertFrames(g, plan, method, opt, prog, threads);
    LayeredOptions lo; lo.tol = tol;
    Options b = opt; b.grayscale = false;
    int mr = std::clamp(opt.maxRaster, 64, 400), W, H;                  // los estilos de tinta no pasan de 400 px
    fitSize(g.w, g.h, mr, W, H);
    while (int64_t(W) * H * N > 9000000LL && mr > 64) { mr = int(mr * 0.88); fitSize(g.w, g.h, mr, W, H); }
    anti::Source S = anti::prepare(g, plan, b, lo, W, H, threads);
    // zona movil = union de las mascaras, con 2 px de margen
    std::vector<uint8_t> raw(size_t(W) * H, 0);
    for (auto const& m : S.mask) for (size_t p = 0; p < raw.size(); ++p) raw[p] |= m[p];
    const std::vector<uint8_t> moving = lay::cleanMask(raw, W, H, 2);
    size_t movingPx = 0; for (uint8_t v : moving) movingPx += v;

    GifData st = g;                                              // frames con lo quieto IDENTICO (tono global estable)
    st.w = W; st.h = H;
    for (auto& f : st.frames) f = Image{};                       // solo se rellenan los del plan (ahorra memoria)
    for (int i = 0; i < N; ++i) {
        Image im = S.fr[size_t(i)];
        for (size_t p = 0; p < moving.size(); ++p)
            if (!S.mask[size_t(i)][p] && S.med.rgba[p * 4 + 3] >= S.thr && im.rgba[p * 4 + 3] >= S.thr)
                for (int k = 0; k < 3; ++k) im.rgba[p * 4 + size_t(k)] = S.med.rgba[p * 4 + size_t(k)];
        st.frames[size_t(plan.idx[size_t(i)])] = std::move(im);
    }
    std::vector<Result> out = convertFrames(st, plan, method, opt, prog, threads);
    if (isCancelled(prog) || movingPx * 4 > size_t(W) * H * 3) return out;      // casi todo se mueve: no hay nada que fijar

    Result still = convert(S.med, method, opt, nullptr);
    // 13 y 14 pueden elegir una resolucion distinta en cada frame: todo se lleva a las mismas coordenadas antes de mezclar
    lay::normalizeRaster(still, W, H);
    for (auto& r : out) if (!r.shapes.empty()) lay::normalizeRaster(r, W, H);
    auto isMoving = [&](const Shape& s) {
        const int x = std::clamp(int(s.cx), 0, W - 1), y = std::clamp(int(s.cy), 0, H - 1);
        return moving[size_t(y) * W + size_t(x)] != 0;
    };
    for (auto& r : out) {
        if (r.shapes.empty()) continue;
        std::vector<Shape> mine, fixed;
        for (const Shape& s : r.shapes) if (isMoving(s)) mine.push_back(s);
        for (const Shape& s : still.shapes) if (!isMoving(s)) fixed.push_back(s);
        const size_t cap = size_t(std::max(0, opt.budget));
        if (fixed.size() > cap) fixed.resize(cap);
        if (fixed.size() + mine.size() > cap) mine.resize(cap - fixed.size());
        fixed.insert(fixed.end(), mine.begin(), mine.end());
        r.shapes = std::move(fixed);
    }
    return out;
}

} // namespace gdx
