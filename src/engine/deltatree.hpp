// ============================================================================
//  gdx :: Metodo 19 "Arbol de deltas"  --  codificacion predictiva con un arbol de frames
//  Sin dependencias de Geode. No modifica ningun otro metodo (reutiliza helpers de layered.hpp).
//
//  Cada frame se predice del frame MAS PARECIDO (arbol de expansion minima sobre el area que cambia entre pares de
//  frames; la raiz es el fondo). Un frame solo pinta una DELTA: lo que difiere del composite real (en lazo cerrado)
//  de su padre. Lo que se ve en el frame i es el camino  fondo -> ... -> padre -> i : las deltas se apilan encima
//  (z creciente) y solo se ocultan cuando se cambia de rama. Pintar solo el ~15-25 % del area permite gastar muchisimos
//  mas objetos por pixel que cambia.  El reparto sigue la regla del metodo 18: densidad ~ (frames que ven la capa)^0,3.
// ============================================================================
#pragma once
#include <cstdio>
#include <set>
#include "layered.hpp"
#include "lsa_methods.hpp"
#include "anchored.hpp"

namespace gdx {
namespace tree {

// ---- paleta de canales para un conjunto de capas (igual que en el metodo 18) ----
inline std::vector<std::array<uint8_t, 3>> quantizeResults(const std::vector<Result*>& rs, int K) {
    std::map<uint32_t, double> hist;
    for (auto* r : rs) for (auto& sh : r->shapes) hist[lay::colKey(sh.r, sh.g, sh.b)] += double(sh.w) * sh.h + 1.0;
    std::vector<std::array<uint8_t, 3>> out;
    if (hist.empty()) return out;
    auto pal = lay::buildPalette(hist, K);
    std::map<uint32_t, int> cache; std::vector<char> used(pal.size(), 0);
    auto nearest = [&](uint8_t r, uint8_t g, uint8_t b) {
        uint32_t k = lay::colKey(r, g, b);
        auto it = cache.find(k); if (it != cache.end()) return it->second;
        double c[3] = {double(r), double(g), double(b)}; int bi = 0; double bd = 1e300;
        for (size_t j = 0; j < pal.size(); ++j) { double pc[3] = {double(pal[j][0]), double(pal[j][1]), double(pal[j][2])}; double d = lay::colDist(c, pc); if (d < bd) { bd = d; bi = int(j); } }
        cache[k] = bi; return bi;
    };
    for (auto* r : rs) {
        for (auto& sh : r->shapes) { int bi = nearest(sh.r, sh.g, sh.b); sh.r = pal[size_t(bi)][0]; sh.g = pal[size_t(bi)][1]; sh.b = pal[size_t(bi)][2]; used[size_t(bi)] = 1; }
        r->colored = true; r->mono = false;
    }
    for (size_t j = 0; j < pal.size(); ++j) if (used[j]) out.push_back(pal[j]);
    return out;
}

// ---- horario: capas visibles en cada frame = camino raiz -> frame (solo capas con objetos) ----
struct Sched {
    std::vector<std::vector<int>> path, hide, show;       // por frame
    std::vector<int> initHide;                            // capas que no se ven en el frame 0
    std::vector<int> layerOf;                             // frame -> su propia capa (el mismo indice) o -1 si la delta esta vacia
    int nLayers = 0, nSteps = 0, groups = 0, triggers = 0;
    bool full = false;                                    // cada paso fija el estado COMPLETO (ver kFullStateMaxLayers en layered.hpp)
    std::vector<std::vector<int>> heal;                   // (!full) por paso: capas a reafirmar (ver healSets)
};

inline Sched schedule(const LayeredAnim& a) {
    Sched s; const int N = a.frames;
    s.path.assign(size_t(N), {}); s.hide.assign(size_t(N), {}); s.show.assign(size_t(N), {}); s.layerOf.assign(size_t(N), -1);
    for (int i = 0; i < N; ++i) if (!a.patches[size_t(i)].shapes.empty()) { s.layerOf[size_t(i)] = i; ++s.nLayers; }
    std::vector<char> done; done.assign(size_t(N), 0);
    std::vector<int> stack;
    for (int i = 0; i < N; ++i) {                                   // camino = camino del padre + la propia capa
        stack.clear(); int c = i;
        while (c >= 0 && !done[size_t(c)]) { stack.push_back(c); c = a.parent[size_t(c)]; }
        while (!stack.empty()) {
            int n = stack.back(); stack.pop_back();
            int p = a.parent[size_t(n)];
            if (p >= 0) s.path[size_t(n)] = s.path[size_t(p)];
            if (s.layerOf[size_t(n)] >= 0) s.path[size_t(n)].push_back(n);
            done[size_t(n)] = 1;
        }
    }
    auto diff = [](const std::vector<int>& x, const std::vector<int>& y) {       // x \ y
        std::set<int> sy(y.begin(), y.end()); std::vector<int> o;
        for (int v : x) if (!sy.count(v)) o.push_back(v);
        return o;
    };
    int acts = 0;
    for (int i = 0; i < N; ++i) {
        const std::vector<int>& prev = s.path[size_t(i == 0 ? N - 1 : i - 1)];
        s.hide[size_t(i)] = diff(prev, s.path[size_t(i)]);
        s.show[size_t(i)] = diff(s.path[size_t(i)], prev);
        int n = int(s.hide[size_t(i)].size() + s.show[size_t(i)].size());
        if (n > 0) { ++s.nSteps; acts += n; }
    }
    s.initHide = diff([&] { std::vector<int> all; for (int i = 0; i < N; ++i) if (s.layerOf[size_t(i)] >= 0) all.push_back(i); return all; }(), s.path[0]);
    const bool hasI = !s.initHide.empty();
    s.full = s.nLayers <= kFullStateMaxLayers;
    if (s.full) acts = s.nSteps * s.nLayers;                                 // cota: una Alpha por capa y paso
    else {
        std::vector<std::vector<int>> changed; changed.resize(size_t(N));
        for (int i = 0; i < N; ++i) { changed[size_t(i)] = s.hide[size_t(i)]; changed[size_t(i)].insert(changed[size_t(i)].end(), s.show[size_t(i)].begin(), s.show[size_t(i)].end()); }
        s.heal = healSets(changed, kHealWindow);
        acts = 0; for (auto& h : s.heal) acts += int(h.size());
    }
    s.groups = s.nLayers + s.nSteps + 1 + (hasI ? 1 : 0);
    s.triggers = 2 * s.nSteps + 1 + acts + int(s.initHide.size()) + 1 + (hasI ? 2 : 0) + int(a.palette.size());
    return s;
}

} // namespace tree

// ============================================================================
//  Calculo del arbol
// ============================================================================
inline LayeredAnim buildTree(const GifData& g, const GifPlan& plan, const Options& base, const LayeredOptions& lo,
                             Progress* prog, int threads) {
    LayeredAnim A; A.tree = true;
    const int N = plan.count();
    if (N < 2 || g.frames.empty()) { A.note = "Hacen falta al menos 2 frames"; return A; }
    const int thr = std::clamp(base.alphaThreshold, 1, 255);
    const int tol = std::clamp(lo.tol, 4, 120);
    const double te = std::clamp<double>(lo.timeExp, 0.0, 1.0);
    auto wt = [&](double n) { return std::pow(std::max(1.0, n), te); };

    int mr = std::clamp(base.maxRaster, 64, 1024), W, H;
    fitSize(g.w, g.h, mr, W, H);
    while (int64_t(W) * H * N > 7000000LL && mr > 64) { mr = int(mr * 0.88); fitSize(g.w, g.h, mr, W, H); }
    A.W = W; A.H = H; A.frames = N;

    std::vector<Image> orig; orig.resize(size_t(N));
    std::vector<Image> fr; fr.resize(size_t(N));
    lay::DenoiseCfg dcfg;
    if (lo.denoise && lo.denoiseMode == 1) { std::vector<Image> smp; for (int k : {0, N / 2, N - 1}) { Image im = resizeArea(g.frames[size_t(plan.idx[size_t(std::clamp(k, 0, N - 1))])], W, H); if (base.grayscale) im = toGrayscale(im); smp.push_back(std::move(im)); } dcfg = lay::chooseDenoise(smp, thr); }
    A.noise = dcfg.noise;
    lay::parallelFor(N, threads, [&](int i) {
        Image im = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
        if (base.grayscale) im = toGrayscale(im);
        fr[size_t(i)] = lo.denoise ? (lo.denoiseMode == 1 ? lay::applyDenoise(im, thr, dcfg) : lay::median3(im, thr)) : im;
        orig[size_t(i)] = std::move(im);
    });
    if (lo.posterize > 1) lay::posterizeFrames(fr, thr, lo.posterize, base.seed);
    std::vector<Image> sm; sm.resize(size_t(N));
    lay::parallelFor(N, threads, [&](int i) { sm[size_t(i)] = lay::blur3(fr[size_t(i)], thr); });
    report(prog, 0.04f);
    if (isCancelled(prog)) { A.cancelled = true; return A; }

    // --- fondo (raiz del arbol): mediana temporal; lo caotico se rellena con el entorno
    Image med = lay::temporalMedian(fr, thr);
    {
        Image smRef = lay::blur3(med, thr);
        std::vector<uint16_t> dev(size_t(W) * H, 0);
        for (int i = 0; i < N; ++i)
            for (size_t p = 0; p < dev.size(); ++p)
                if (lay::pixDiff(&sm[size_t(i)].rgba[p * 4], &smRef.rgba[p * 4], thr) > tol) ++dev[p];
        std::vector<uint8_t> valid(dev.size(), 1); size_t nBad = 0;
        for (size_t p = 0; p < dev.size(); ++p) if (med.rgba[p * 4 + 3] >= thr && int(dev[p]) * 2 > N) { valid[p] = 0; ++nBad; }
        if (nBad) lay::pushPull(med, valid);
    }
    bool opaqueAll = true;
    for (int i = 0; i < N && opaqueAll; ++i) if (lay::opaqueCount(orig[size_t(i)], thr) != size_t(W) * H) opaqueAll = false;
    const bool usePainter = lo.painter != 0 && opaqueAll;
    const int pq = std::clamp(base.quality, 0, 5);
    const double bf = std::clamp<double>(lo.bspFrac, 0.05, 1.0);

    // --- area que cambia entre cada par de frames (a baja resolucion) -> arbol de expansion minima (Prim) con raiz = fondo
    int sw, sh; fitSize(W, H, N > 120 ? 64 : 96, sw, sh);
    const double sc = double(W) * H / (double(sw) * sh);
    std::vector<Image> low; low.resize(size_t(N));
    lay::parallelFor(N, threads, [&](int i) { low[size_t(i)] = lay::blur3(resizeArea(fr[size_t(i)], sw, sh), thr); });
    const Image lowMed = lay::blur3(resizeArea(med, sw, sh), thr);
    auto diffArea = [&](const Image& a, const Image& b) {
        size_t n = 0;
        for (size_t p = 0; p < size_t(sw) * sh; ++p) if (lay::pixDiff(&a.rgba[p * 4], &b.rgba[p * 4], thr) > tol) ++n;
        return double(n) * sc;
    };
    std::vector<double> a0(size_t(N), 0.0), D(size_t(N) * N, 0.0);
    lay::parallelFor(N, threads, [&](int i) {
        a0[size_t(i)] = diffArea(low[size_t(i)], lowMed);
        for (int j = i + 1; j < N; ++j) D[size_t(i) * N + j] = D[size_t(j) * N + i] = diffArea(low[size_t(i)], low[size_t(j)]);
    });
    report(prog, 0.12f);
    A.parent.assign(size_t(N), -1);
    std::vector<int> order; order.reserve(size_t(N));
    std::vector<double> best; best.assign(size_t(N), 0.0); std::vector<char> inT; inT.assign(size_t(N), 0);
    for (int i = 0; i < N; ++i) best[size_t(i)] = a0[size_t(i)];
    for (int it = 0; it < N; ++it) {
        int pick = -1; double bv = 1e300;
        for (int k = 0; k < N; ++k) if (!inT[size_t(k)] && best[size_t(k)] < bv) { bv = best[size_t(k)]; pick = k; }
        inT[size_t(pick)] = 1; order.push_back(pick);
        for (int k = 0; k < N; ++k) {
            if (inT[size_t(k)]) continue;
            double w = D[size_t(pick) * N + k] + 1e-3 * std::abs(pick - k);          // desempate: el frame mas cercano en el tiempo
            if (w < best[size_t(k)]) { best[size_t(k)] = w; A.parent[size_t(k)] = pick; }
        }
    }
    bool opaqueTree = true;
    for (int i = 0; i < N && opaqueTree; ++i) if (lay::opaqueCount(orig[size_t(i)], thr) != size_t(W) * H) opaqueTree = false;
    if (!opaqueTree) {                       // con transparencia una delta no puede borrar lo del padre: cada frame va sobre el fondo
        for (int i = 0; i < N; ++i) { A.parent[size_t(i)] = -1; order[size_t(i)] = i; }
    }
    std::vector<int> depth; depth.assign(size_t(N), 1); std::vector<int> sub; sub.assign(size_t(N), 1);
    for (int i : order) depth[size_t(i)] = A.parent[size_t(i)] < 0 ? 1 : depth[size_t(A.parent[size_t(i)])] + 1;
    for (int k = N - 1; k >= 0; --k) { int i = order[size_t(k)]; if (A.parent[size_t(i)] >= 0) sub[size_t(A.parent[size_t(i)])] += sub[size_t(i)]; }
    int maxD = 0; for (int d : depth) maxD = std::max(maxD, d);
    A.depthMax = maxD;
    report(prog, 0.16f);
    if (isCancelled(prog)) { A.cancelled = true; return A; }

    // --- presupuesto total; reparto: densidad ~ (frames que ven la capa)^te ; fondo = W*H*wt(N), cada delta = area x wt(subarbol)
    const int trigEst = 6 * N + 16;
    const double T = std::max(40.0, std::min(double(lo.perFrame) * N, double(lo.maxTotal) - trigEst));
    A.budgetTotal = int(T);
    double contentArea = 1; for (int i = 0; i < N; ++i) contentArea = std::max(contentArea, double(lay::opaqueCount(orig[size_t(i)], thr)));   // relativo al contenido, no al lienzo
    const double reuseArea = double(std::clamp(lo.reuse, 0.f, 0.2f)) * contentArea;
    A.patches.resize(size_t(N));
    for (auto& r : A.patches) { r.rasterW = W; r.rasterH = H; r.aspect = H > 0 ? float(W) / H : 1.f; }
    std::vector<Image> comp; comp.resize(size_t(N));
    std::vector<std::vector<int>> levels; levels.resize(size_t(maxD) + 1);
    for (int i : order) levels[size_t(depth[size_t(i)])].push_back(i);

    // Un recorrido por niveles (padres antes que hijos; en paralelo dentro de cada nivel), SIEMPRE en lazo cerrado:
    // la delta de un frame es lo que difiere del composite REAL de su padre (incluido el error de aproximacion de este).
    // finalPass=false: trazado rapido (solo BSP) para MEDIR las areas reales; true: trazado final con presupuesto repartido.
    std::vector<double> area1; area1.assign(size_t(N), 0.0);
    auto runPass = [&](bool finalPass, const Image& stillComp, double dens) {
        for (auto& r : A.patches) { r.shapes.clear(); }
        for (int d = 1; d <= maxD; ++d) {
            lay::parallelFor(int(levels[size_t(d)].size()), threads, [&](int li) {
                if (isCancelled(prog)) return;
                const int i = levels[size_t(d)][size_t(li)], p = A.parent[size_t(i)];
                const Image& under = p < 0 ? stillComp : comp[size_t(p)];
                auto mask = lay::changeMask(sm[size_t(i)], lay::blur3(under, thr), tol, lo.grow, thr);
                double area = 0; for (uint8_t v : mask) area += v;
                comp[size_t(i)] = under;
                if (!finalPass) area1[size_t(i)] = area;
                if (area <= std::max(reuseArea, 1.0)) return;                      // casi igual que el padre: sin delta, cero objetos
                Image layer = lay::maskedImage(fr[size_t(i)], mask);
                if (!finalPass) {
                    int b = int(std::clamp(0.025 * area, 6.0, std::max(6.0, area / 1.5)));
                    A.patches[size_t(i)] = lay::traceLayer(layer, b, base, 0);
                } else {
                    int b = int(std::clamp(dens * std::max(area1[size_t(i)], area * 0.5) * wt(sub[size_t(i)]), 6.0, std::max(6.0, area / 1.5)));
                    A.patches[size_t(i)] = usePainter ? lay::traceHybrid(layer, fr[size_t(i)], &under, b, base, bf, pq, base.seed + 1009u + uint32_t(i))
                                                      : lay::traceLayer(layer, b, base, lo.inner);
                }
                lay::paintOver(comp[size_t(i)], renderShapes(A.patches[size_t(i)].shapes, W, H));
            });
            if (isCancelled(prog)) return;
        }
    };

    // pasada 0/1: fondo provisional (BSP) + medicion de areas reales
    {
        Image pm = med;
        Result still0 = lay::traceLayer(med, int(std::max(40.0, T * 0.3)), base, 0);
        Image C00 = pm; for (size_t q = 3; q < C00.rgba.size(); q += 4) C00.rgba[q] = 0;
        lay::paintOver(C00, renderShapes(still0.shapes, W, H));
        runPass(false, C00, 0.0);
        if (isCancelled(prog)) { A.cancelled = true; return A; }
    }
    report(prog, 0.3f);
    double Sest = double(W) * H * wt(N), Sd = 0;
    for (int i = 0; i < N; ++i) if (area1[size_t(i)] > std::max(reuseArea, 1.0)) Sd += area1[size_t(i)] * wt(sub[size_t(i)]);
    const double d0 = T / std::max(1.0, Sest + Sd);
    const int stillBudget = int(std::clamp(d0 * W * H * wt(N), 12.0, T * 0.6));
    A.still = usePainter ? lay::traceHybrid(med, med, nullptr, stillBudget, base, std::clamp<double>(lo.stillBsp, 0.05, 1.0), pq, base.seed)
                         : lay::traceLayer(med, stillBudget, base, lo.inner);
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    report(prog, 0.45f);
    Image C0 = med; for (size_t q = 3; q < C0.rgba.size(); q += 4) C0.rgba[q] = 0;
    lay::paintOver(C0, renderShapes(A.still.shapes, W, H));
    // pasada final: lo que no gasto el fondo (BSP puede quedarse corto) se reparte entre las deltas
    const double dens = std::max(0.0, T - double(A.still.shapes.size())) / std::max(1.0, Sd);
    runPass(true, C0, dens);
    if (isCancelled(prog)) { A.cancelled = true; return A; }
    report(prog, 0.9f);

    // --- colores en canales (paleta comun, el canal 1 nunca)
    A.firstChannel = std::clamp(lo.firstChannel, 2, 998);
    if (lo.channels > 0) {
        std::vector<Result*> all{&A.still};
        for (auto& r : A.patches) all.push_back(&r);
        A.palette = tree::quantizeResults(all, std::clamp(lo.channels, 2, 999 - A.firstChannel + 1));
    }
    // --- z base de cada delta: encima de todo su camino
    A.zNode.assign(size_t(N), 0);
    {
        const int zStill = lay::maxZ(A.still) + 1;
        for (int i : order) {
            const int p = A.parent[size_t(i)];
            A.zNode[size_t(i)] = p < 0 ? zStill : A.zNode[size_t(p)] + (A.patches[size_t(p)].shapes.empty() ? 0 : lay::maxZ(A.patches[size_t(p)]) + 1);
        }
        A.zRest = zStill; A.zPatch = zStill;
    }
    // --- fidelidad real de cada frame ya montado (con los colores de paleta)
    A.psnr.assign(size_t(N), 0.0);
    {
        std::vector<Image> c2; c2.resize(size_t(N));
        Image base0; base0.w = W; base0.h = H; base0.rgba.assign(size_t(W) * H * 4, 0);
        lay::paintOver(base0, renderShapes(A.still.shapes, W, H));
        for (int i : order) {
            const int p = A.parent[size_t(i)];
            c2[size_t(i)] = p < 0 ? base0 : c2[size_t(p)];
            if (!A.patches[size_t(i)].shapes.empty()) lay::paintOver(c2[size_t(i)], renderShapes(A.patches[size_t(i)].shapes, W, H));
        }
        lay::parallelFor(N, threads, [&](int i) { A.psnr[size_t(i)] = computePsnr(orig[size_t(i)], c2[size_t(i)], thr); });
    }
    double sum = 0, mn = 1e9; for (double p : A.psnr) { sum += p; mn = std::min(mn, p); }
    A.psnrAvg = sum / N; A.psnrMin = mn;
    report(prog, 1.f);
    return A;
}

// ============================================================================
//  Cadena de GD del arbol
// ============================================================================
inline std::string buildTreeString(const LayeredAnim& a, const GifPlan& plan, const GifExportParams& p, std::string* errmsg = nullptr) {
    auto fail = [&](const char* m) { if (errmsg) *errmsg = m; return std::string(); };
    if (!a.ok() || plan.count() != a.frames) return fail("No hay capas calculadas");
    const tree::Sched S = tree::schedule(a);
    if (p.baseGroup < 1 || p.baseGroup + S.groups - 1 > 9999) return fail("No quedan grupos libres suficientes (max. 9999)");
    const bool useCh = !a.palette.empty();
    if (useCh && (a.firstChannel < 2 || a.firstChannel + int(a.palette.size()) - 1 > 999)) return fail("No caben los canales de color (2..999)");
    std::map<uint32_t, int> chOf;
    for (size_t i = 0; i < a.palette.size(); ++i) chOf[lay::colKey(a.palette[i][0], a.palette[i][1], a.palette[i][2])] = a.firstChannel + int(i);
    const int N = a.frames;
    int next = p.baseGroup;
    std::vector<int> gLayer(size_t(N), 0), gStep(size_t(N), 0);
    for (int i = 0; i < N; ++i) if (S.layerOf[size_t(i)] >= 0) gLayer[size_t(i)] = next++;
    for (int i = 0; i < N; ++i) if (!S.hide[size_t(i)].empty() || !S.show[size_t(i)].empty()) gStep[size_t(i)] = next++;
    const int L = next++;
    const bool hasI = !S.initHide.empty();
    const int I = hasI ? next++ : 0;

    std::string out; out.reserve(a.objectCount() * 100 + size_t(S.triggers) * 90);
    const GdSize sz = gdImageSize(a.still, p.eo);
    // Cada capa es un LagItem (fondo y luego un parche por frame). `vis` = frames en que se ve (camino raiz -> frame); vacio = sin grupo (siempre cerca).
    std::vector<detail::LagItem> items;
    auto emit = [&](const Result& r, int group, int zTier, std::vector<char> vis) {
        if (r.shapes.empty()) return;
        detail::LagItem it; it.group = group; it.vis = std::move(vis);
        const Result* rp = &r;
        it.make = [&p, &chOf, useCh, rp, group, zTier](double dx, double dy, int extra) {
            const Result& r = *rp;
            GdExportOptions eo = p.eo;
            eo.groupStr = group > 0 ? std::to_string(group) : std::string();
            if (extra > 0) { if (!eo.groupStr.empty()) eo.groupStr += '.'; eo.groupStr += std::to_string(extra); }
            eo.originX += dx; eo.originY += dy;
            eo.zBase = p.eo.zBase + zTier; eo.monoFastPath = false;
            if (useCh) {
                ChannelMap cm = buildChannelMap(r);
                eo.channels.assign(cm.colors.size(), 0);
                for (size_t i = 0; i < cm.colors.size(); ++i) eo.channels[i] = chOf.at(lay::colKey(cm.colors[i][0], cm.colors[i][1], cm.colors[i][2]));
            }
            return toGdString(r, eo);
        };
        items.push_back(std::move(it));
    };
    auto layerVis = [&](int l) { std::vector<char> v(size_t(N), 0); for (int f = 0; f < N; ++f) v[size_t(f)] = std::find(S.path[size_t(f)].begin(), S.path[size_t(f)].end(), l) != S.path[size_t(f)].end() ? 1 : 0; return v; };
    emit(a.still, 0, 0, {});
    for (int i = 0; i < N; ++i) emit(a.patches[size_t(i)], gLayer[size_t(i)], a.zNode[size_t(i)], gLayer[size_t(i)] > 0 ? layerVis(i) : std::vector<char>());
    detail::LagCtx lagCtx;
    if (!detail::emitItems(out, items, p, plan, next, sz.w, lagCtx, errmsg)) return std::string();

    const size_t objEnd = out.size();
    detail::TrigBoard board(detail::rowLeft(p.eo.originX - sz.w * 0.5, p.trigX), p.eo.originY + sz.h * 0.5 + 90.0);
    auto posA = [&](double& x, double& y) { board.atAlpha(x, y); };
    auto posS = [&](double& x, double& y) { board.atSpawn(x, y); };
    double x, y, t = 0;
    std::vector<double> tStart(size_t(N), 0.0);
    for (int i = 0; i < N; ++i) {                               // bucle L
        tStart[size_t(i)] = t;
        if (gStep[size_t(i)] > 0) { posS(x, y); detail::addSpawn(out, p, x, y, gStep[size_t(i)], t, L); }
        t += plan.delay[size_t(i)];
    }
    for (int i = 0; i < N; ++i)                                 // segunda ejecucion (idempotente) de cada paso
        if (gStep[size_t(i)] > 0) { posS(x, y); detail::addSpawn(out, p, x, y, gStep[size_t(i)], tStart[size_t(i)] + reassertDelay(plan.delay[size_t(i)]), L); }
    posS(x, y); detail::addSpawn(out, p, x, y, L, plan.total, L);
    if (hasI) { posS(x, y); detail::addSpawn(out, p, x, y, I, 0, L); }     // autocorreccion en cada vuelta
    board.newBlock();
    for (int i = 0; i < N; ++i) {                               // pasos
        const int F = gStep[size_t(i)]; if (F <= 0) continue;
        if (S.full) {                                           // estado completo: mostrar el camino raiz -> frame y ocultar TODAS las demas capas
            std::set<int> vis(S.path[size_t(i)].begin(), S.path[size_t(i)].end());
            for (int l : S.path[size_t(i)]) { posA(x, y); detail::addAlpha(out, p, x, y, gLayer[size_t(l)], 1, F); }
            for (int l = 0; l < N; ++l) if (S.layerOf[size_t(l)] >= 0 && !vis.count(l)) { posA(x, y); detail::addAlpha(out, p, x, y, gLayer[size_t(l)], 0, F); }
            continue;
        }
        {   // muchas capas: reafirmar el estado actual de las capas tocadas en los ultimos pasos
            std::set<int> vis(S.path[size_t(i)].begin(), S.path[size_t(i)].end());
            for (int l : S.heal[size_t(i)]) if (vis.count(l)) { posA(x, y); detail::addAlpha(out, p, x, y, gLayer[size_t(l)], 1, F); }
            for (int l : S.heal[size_t(i)]) if (!vis.count(l)) { posA(x, y); detail::addAlpha(out, p, x, y, gLayer[size_t(l)], 0, F); }
        }
    }
    board.newBlock();
    if (hasI) for (int l : S.initHide) { posA(x, y); detail::addAlpha(out, p, x, y, gLayer[size_t(l)], 0, I); }
    board.newBlock();
    detail::emitLagTriggers(out, p, board, lagCtx, L);                 // anti-lag: Spawn de entrada / salida de cada parte + sus Move
    double sx = p.trigX, sy = board.nextY();
    detail::addSpawn(out, p, sx, board.rowY(), L, 0, 0);          // arranque: lanza L
    if (hasI) detail::addSpawn(out, p, sx, board.rowY() + 30.0, I, 0, 0);   // y lanza I, justo ENCIMA (los dos de arranque van apilados)
    detail::emitLagStart(out, p, board, lagCtx, sx);              // anti-lag: partes que empiezan cerca pero se colocaron lejos
    if (useCh) {
        for (size_t i = 0; i < a.palette.size(); ++i) {
            double cx, cy; detail::colorTriggerPos(int(i), p.trigX, sy, cx, cy);
            detail::addTriggerHead(out, 899, cx, cy);
            out += ",7,"; out += std::to_string(a.palette[i][0]); out += ",8,"; out += std::to_string(a.palette[i][1]);
            out += ",9,"; out += std::to_string(a.palette[i][2]);
            out += ",10,0,35,1,17,0,23,"; out += std::to_string(a.firstChannel + int(i)); out += ';';
        }
    }
    detail::triggersFirst(out, objEnd);
    if (!out.empty() && out.back() == ';') out.pop_back();
    return out;
}

inline Result treeFrameResult(const LayeredAnim& a, int f) {
    Result r; r.rasterW = a.W; r.rasterH = a.H; r.aspect = a.H > 0 ? float(a.W) / a.H : 1.f;
    if (f < 0 || f >= a.frames) return r;
    int z = 0;
    auto add = [&](const std::vector<Shape>& sh) {
        std::vector<Shape> v = sh;
        std::stable_sort(v.begin(), v.end(), [](const Shape& x, const Shape& y) { return x.z < y.z; });
        for (Shape s : v) { s.z = int16_t(std::min(z++, 32000)); r.shapes.push_back(s); }
    };
    add(a.still.shapes);
    std::vector<int> chain; for (int c = f; c >= 0; c = a.parent[size_t(c)]) chain.push_back(c);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) add(a.patches[size_t(*it)].shapes);
    r.psnr = f < int(a.psnr.size()) ? a.psnr[size_t(f)] : 0;
    return r;
}

// ============================================================================
//  Punto de entrada unico para la ventana: metodo 18 (rests + parches) o 19 (arbol de deltas)
// ============================================================================
inline const char* treeName() { return "19. Arbol de deltas (prediccion)"; }
inline const char* treeDesc() {
    return "Cada frame se predice del frame mas parecido y solo pinta lo que cambia (arbol de expansion minima). "
           "Maxima nitidez con los mismos objetos. 'Objetos por frame' x frames = total.";
}

// Tope DURO de objetos (objetos + triggers + Color triggers <= maxTotal). Los repartos de capas son estimaciones y pueden pasarse
// unos pocos %: si pasa, se recortan los ULTIMOS objetos (los mas finos) de los rests/parches (nunca el fondo ni la ultima forma de una capa).
inline int animTriggerCount(const LayeredAnim& a);
inline void capAnim(LayeredAnim& A, int maxTotal) {
    if (!A.ok()) return;
    for (int pass = 0; pass < 4; ++pass) {
        const long total = long(A.objectCount()) + long(animTriggerCount(A));
        if (total <= maxTotal) return;
        long excess = total - maxTotal;
        std::vector<Result*> layers;
        long trimmable = 0;
        for (auto& r : A.rests) if (r.shapes.size() > 1) { layers.push_back(&r); trimmable += long(r.shapes.size()) - 1; }
        for (auto& r : A.patches) if (r.shapes.size() > 1) { layers.push_back(&r); trimmable += long(r.shapes.size()) - 1; }
        if (trimmable <= 0) {                                         // solo queda el fondo: se recorta (lo mas fino primero)
            if (!A.still.shapes.empty()) {
                long keep = std::max<long>(1, long(A.still.shapes.size()) - excess);
                A.still.shapes.resize(size_t(keep));
            }
            break;
        }
        const double f = std::min(1.0, double(excess) / double(trimmable) + 0.002);
        for (Result* r : layers) {
            long cut = long(std::ceil(double(long(r->shapes.size()) - 1) * f));
            r->shapes.resize(size_t(std::max<long>(1, long(r->shapes.size()) - cut)));
        }
        A.note += A.note.empty() ? "Recortado al tope de objetos." : " Recortado al tope de objetos.";
    }
}

inline LayeredAnim buildAnim(const GifData& g, const GifPlan& plan, const Options& base0, const LayeredOptions& lo0, Progress* prog, int threads) {
    LayeredOptions lo = lo0;
    if (lo.classic) { lo.denoiseMode = 0; lo.edgeWeight = 0.f; lo.sizeFloor = 0.f; lo.orient = 0.f; lo.posterize = 0; }   // clasico = 0.5.5: sin ninguno de los ajustes nuevos del pintor
    if (lo.posterize < 0) lo.posterize = lo.perFrame <= 1200 ? std::clamp(14 + lo.perFrame / 60, 14, 34) : 0;      // auto: colores planos solo cuando hay pocos objetos (con muchos se pierde detalle de degradado)          // como la 0.5.5: mediana 3x3, sin pesos
    Options base = base0; base.quality = lo.classic ? std::clamp(std::max(base0.quality, 1), 0, 3) : std::clamp(lo.effort, 0, 5); base.edgeWeight = lo.edgeWeight; base.sizeFloor = lo.sizeFloor; base.orient = lo.orient;                  // 18-29: la duracion de calculo la fija su propio ajuste
    if (lo.anchor > 0) {                                     // anti-ruido. Nunca se recorta: quitar objetos de un parche BSP deja huecos
        LayeredOptions al = lo;
        for (int attempt = 0; ; ++attempt) {
            LayeredAnim an = buildAnchored(g, plan, base0, al, prog, threads);
            if (!an.ok() || attempt >= 2) { capAnim(an, lo.maxTotal); return an; }
            const long total = long(an.objectCount()) + long(animTriggerCount(an));
            if (total <= lo.maxTotal) return an;
            al.perFrame = std::max(20, int(double(al.perFrame) * 0.93 * double(lo.maxTotal) / double(total)));
        }
    }
    if (lo.method > 0) return buildLsaAnim(g, plan, base, lo, prog, threads);          // metodos 20-29 (cierre y tope de objetos incluidos)
    LayeredAnim A = lo.tree ? buildTree(g, plan, base, lo, prog, threads) : buildLayered(g, plan, base, lo, prog, threads);
    capAnim(A, lo.maxTotal);
    return A;
}
inline Result animFrameResult(const LayeredAnim& a, int f) {
    if (a.lsa) { const lsa::Sched S = lsa::schedule(*a.lsa); return lsa::frameResult(*a.lsa, S, std::clamp(f, 0, a.lsa->frames - 1)); }
    return a.tree ? treeFrameResult(a, f) : layeredFrameResult(a, f);
}
inline int animTriggerCount(const LayeredAnim& a) { if (a.lsa) return lsaTriggerCount(*a.lsa); return a.tree ? tree::schedule(a).triggers : layeredTriggerCount(a); }
inline int animGroupCount(const LayeredAnim& a) { if (a.lsa) return lsaGroupCount(*a.lsa); return a.tree ? tree::schedule(a).groups : layeredGroupCount(a); }
inline std::string buildAnimString(const LayeredAnim& a, const GifPlan& plan, const GifExportParams& p, std::string* err = nullptr) {
    if (a.lsa) return buildLsaString(*a.lsa, plan, p, err);
    return a.tree ? buildTreeString(a, plan, p, err) : buildLayeredString(a, plan, p, err);
}

} // namespace gdx
