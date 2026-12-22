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
    if (methodNo <= 6) {
        Options o = base;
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

} // namespace anti

inline LayeredAnim buildAnchored(const GifData& g, const GifPlan& plan, const Options& base0, const LayeredOptions& lo,
                                 Progress* prog, int threads) {
    LayeredAnim A;
    const int N = plan.count();
    if (N < 2 || g.frames.empty()) { A.note = "Hacen falta al menos 2 frames"; return A; }
    const int m = lo.anchor;
    // 1-8: "Calidad de calculo (metodos 7 y 8)"; 21/23/24/29: "Duracion de calculo (18-29)"
    Options base = base0;
    const int quality = m <= 8 ? std::clamp(base0.quality, 0, 3) : std::clamp(lo.effort, 0, 5);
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
    for (int i = 0; i < N; ++i) {
        int best = -1;
        for (int j : keepers) {
            size_t diff = 0;
            for (size_t p = 0; p < np && double(diff) <= reuseArea; ++p)
                if ((S.mask[size_t(i)][p] || S.mask[size_t(j)][p]) && lay::pixDiff(&S.fr[size_t(i)].rgba[p * 4], &S.fr[size_t(j)].rgba[p * 4], thr) > lo.tol) ++diff;
            if (reuseArea > 0 && double(diff) <= reuseArea) { best = j; break; }
        }
        if (best >= 0) A.patchOf[size_t(i)] = best;
        else { A.patchOf[size_t(i)] = i; keepers.push_back(i); }
    }

    // presupuesto: el total es el mismo de siempre (objetos por frame x frames)
    const double T = std::max(40.0, std::min(double(lo.perFrame) * N, double(lo.maxTotal) - (4.0 * N + 8)));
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
    std::atomic<int> done{0};
    lay::parallelFor(N, threads, [&](int i) {
        if (isCancelled(prog) || A.patchOf[size_t(i)] != i) return;
        if (area[size_t(i)] > 0) {
            const Image layer = lay::maskedImage(S.fr[size_t(i)], S.mask[size_t(i)]);
            const int b = int(std::clamp(dp * need[size_t(i)], 6.0, std::max(6.0, std::min(1.5 * double(lo.perFrame), area[size_t(i)] / 1.5))));
            // la misma semilla en todos los frames: a fuente parecida, trazado parecido
            A.patches[size_t(i)] = anti::trace(m, layer, S.fr[size_t(i)], &C0, b, base, lo, S.opaqueAll, quality, base.seed + 1009u);
        }
        report(prog, 0.3f + 0.62f * float(done.fetch_add(1) + 1) / float(std::max<size_t>(1, keepers.size())));
    });
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    for (int i = 0; i < N; ++i)
        if (A.patchOf[size_t(i)] >= 0 && A.patches[size_t(A.patchOf[size_t(i)])].shapes.empty()) A.patchOf[size_t(i)] = -1;

    // RED DE SEGURIDAD: si en unos frames de muestra el metodo normal se ve claramente mejor (camara en movimiento, todo cambia),
    // no se ancla nada: cada frame va entero, igual que sin anti-ruido.
    {
        // metodos 1-8: el normal EXACTO (mismo convert() y mismo frame original que sin anti-ruido)
        auto plainFrame = [&](int i) {
            if (m > 8) return anti::trace(m, S.orig[size_t(i)], S.orig[size_t(i)], nullptr, lo.perFrame, base, lo, S.opaqueAll, quality, base.seed);
            Options o = base0; o.budget = lo.perFrame;
            Result r = convert(g.frames[size_t(plan.idx[size_t(i)])], Method(m - 1), o, nullptr);
            lay::normalizeRaster(r, W, H);
            return r;
        };
        const Image bg0 = renderShapes(A.still.shapes, W, H);
        double pa = 0, pn = 0;
        std::vector<int> smp = {0, N / 3, (2 * N) / 3};
        for (int i : smp) {
            Image comp; comp.w = W; comp.h = H; comp.rgba.assign(np * 4, 0);
            lay::paintOver(comp, bg0);
            const int j = A.patchOf[size_t(i)];
            if (j >= 0) lay::paintOver(comp, renderShapes(A.patches[size_t(j)].shapes, W, H));
            const Result plain = plainFrame(i);
            pa += computePsnr(S.orig[size_t(i)], comp, thr) / double(smp.size());
            pn += computePsnr(S.orig[size_t(i)], renderShapes(plain.shapes, W, H), thr) / double(smp.size());
        }
        if (pa < pn - 0.3) {
            A.still.shapes.clear();
            lay::parallelFor(N, threads, [&](int i) {
                A.patchOf[size_t(i)] = i;
                A.patches[size_t(i)] = plainFrame(i);
            });
            A.note = "Anti-ruido sin efecto en este GIF (se mueve demasiado): se uso el metodo normal para no perder calidad.";
        }
    }
    if (isCancelled(prog)) { A.cancelled = true; return A; }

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
    anti::Source S = anti::prepare(g, plan, b, lo, g.w, g.h, threads);
    const int W = S.W, H = S.H;
    // zona movil = union de las mascaras, con 2 px de margen
    std::vector<uint8_t> raw(size_t(W) * H, 0);
    for (auto const& m : S.mask) for (size_t p = 0; p < raw.size(); ++p) raw[p] |= m[p];
    const std::vector<uint8_t> moving = lay::cleanMask(raw, W, H, 2);
    size_t movingPx = 0; for (uint8_t v : moving) movingPx += v;

    GifData st = g;                                              // frames con lo quieto IDENTICO (tono global estable)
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
