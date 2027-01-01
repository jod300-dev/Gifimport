// ============================================================================
//  gdx :: FONDO FIJO (metodos 7 y 8). Cuando el fondo del GIF no se mueve, se dibuja UNA sola vez, sin grupo y debajo de todo, y
//  los objetos de cada frame se gastan enteros en lo que cambia. Despues de colocar, cada objeto se reajusta (refine.hpp).
//    fondo  = en cada pixel, el valor que mas se repite entre los frames; con mas objetos donde de verdad llega a verse
//    frame  = busqueda sobre el fondo ya dibujado; lo que coincide con el queda intacto (identico en todos los frames)
// ============================================================================
#pragma once
#include <memory>
#include "stable78.hpp"
#include "refine.hpp"

namespace gdx {
namespace stat78 {

// Parte de cada frame (de media) que debe coincidir con el fondo para que compense el modo de fondo fijo. Antes 0,50: un GIF de 800x600
// con dos personajes grandes saltando (38 % quieto) se quedaba sin fondo fijo y el fondo hervia (2,26 de cambio donde el GIF no cambia).
// Con 0,30 ese GIF usa el fondo fijo: +0,8 dB a la resolucion real y un 34 % menos de hervor. Por debajo de ~0,25 no compensa (long.gif:
// 99 dB dibujando cada frame entero frente a 70 con fondo fijo), y entre 0,30 y 0,50 solo cambia ese tipo de GIF, siempre a mejor.
constexpr double kMinStatic = 0.30;
constexpr int kBgFactor = 2;            // objetos del fondo = los de un frame x esto
constexpr int kBgMax = 4000;
constexpr float kFrameMul = 1.25f;      // busqueda inicial por objeto (el resto del tiempo lo usa el reajuste)
constexpr float kFrameStart = 0.35f;    // el lienzo ya esta casi hecho: no empezar por formas enormes
constexpr int kPasses = 2, kIters = 24;
constexpr double kHybridPerfect = 45.0;  // metodo 8, fondo: si la base de bloques (BSP) ya llega a este PSNR, se queda (misma regla que sin fondo fijo)
constexpr double kHybridFrame = 48.0;    // metodo 8, frame: igual, pero mas exigente (los bloques cambian de forma entre frames: solo si son casi exactos)
constexpr int kHybridMaxMiss = 3;        // metodo 8: tras tantos frames seguidos sin conseguirlo, se deja de intentar (el GIF no es de colores planos)

// Valor mas repetido (con tolerancia) de cada pixel. Con ruido temporal la tolerancia sube (stab::NoiseCfg::modeTol): asi se
// promedian casi todos los frames quietos y el grano baja en la raiz del numero de frames.
inline Image modeImage(const std::vector<Image>& s, int tol = 14) {
    Image m = s[0];
    const int n = int(s.size());
    auto parecido = [tol](const uint8_t* a, const uint8_t* b) { return std::abs(a[0] - b[0]) <= tol && std::abs(a[1] - b[1]) <= tol && std::abs(a[2] - b[2]) <= tol; };
    for (size_t p = 0; p < m.rgba.size(); p += 4) {
        int best = 0, bc = -1;
        for (int a = 0; a < n && bc <= n / 2; ++a) {
            int c = 0;
            for (int b = 0; b < n; ++b) c += parecido(&s[size_t(a)].rgba[p], &s[size_t(b)].rgba[p]);
            if (c > bc) { bc = c; best = a; }
        }
        int sum[3] = {0, 0, 0}, c = 0;
        for (int b = 0; b < n; ++b)
            if (parecido(&s[size_t(best)].rgba[p], &s[size_t(b)].rgba[p])) { for (int k = 0; k < 3; ++k) sum[k] += s[size_t(b)].rgba[p + size_t(k)]; ++c; }
        for (int k = 0; k < 3; ++k) m.rgba[p + size_t(k)] = uint8_t((sum[k] + c / 2) / c);
        m.rgba[p + 3] = 255;
    }
    return m;
}

// Color de cada forma = media de lo que se ve de ella; las que no se ven se quitan.
inline std::vector<Shape> recolor(const std::vector<Shape>& sh, const Image& tg) {
    const std::vector<int32_t> top = stab::topMap(sh, tg.w, tg.h);
    std::vector<int64_t> r(sh.size(), 0), g(sh.size(), 0), b(sh.size(), 0), n(sh.size(), 0);
    for (size_t p = 0; p < top.size(); ++p) {
        const int32_t k = top[p];
        if (k < 0) continue;
        ++n[size_t(k)]; r[size_t(k)] += tg.rgba[p * 4]; g[size_t(k)] += tg.rgba[p * 4 + 1]; b[size_t(k)] += tg.rgba[p * 4 + 2];
    }
    std::vector<Shape> out;
    out.reserve(sh.size());
    for (size_t k = 0; k < sh.size(); ++k) {
        if (!n[k]) continue;
        Shape s = sh[k];
        s.r = uint8_t((r[k] + n[k] / 2) / n[k]); s.g = uint8_t((g[k] + n[k] / 2) / n[k]); s.b = uint8_t((b[k] + n[k] / 2) / n[k]);
        out.push_back(s);
    }
    return out;
}

inline std::vector<Shape> background(const Image& bg, const std::vector<uint8_t>& weight, const Options& o, int count, bool hybrid = false) {
    uint8_t mr, mg, mb;
    const Image tg = compositeOnMean(bg, o.alphaThreshold, mr, mg, mb);
    if (hybrid) {                                                 // 8: primero la base de bloques con todo el presupuesto; en un dibujo de
        std::vector<Shape> bsp = treeShapes(bg, count, o.alphaThreshold, true, nullptr);   // colores planos ya es exacta (y cuesta ~2 ms)
        for (auto& s : bsp) s.z = 0;
        if (!bsp.empty() && computePsnr(tg, renderShapes(bsp, bg.w, bg.h), o.alphaThreshold) >= kHybridPerfect) return bsp;
    }
    Geo geo(tg, o.seed);
    geo.setOrient(o.orient);
    geo.setBoost(true, 2.f, 2.f);
    geo.setEarlyExit(true);                        // dibujo plano: el fondo queda perfecto con menos objetos; el resto del presupuesto no se evalua
    geo.setWeights(weight);
    geo.setCanvasFlat(mr, mg, mb);
    std::vector<Shape> sh = geo.run(std::max(1, count - 1), 1, effectiveQuality(o), nullptr, 0.f, 0.f);
    Shape full{};
    full.cx = bg.w * 0.5f; full.cy = bg.h * 0.5f; full.w = float(bg.w); full.h = float(bg.h); full.r = mr; full.g = mg; full.b = mb; full.z = 0;
    sh.insert(sh.begin(), full);
    Image none = tg;
    std::fill(none.rgba.begin(), none.rgba.end(), uint8_t(0));
    refineShapes(tg, none, sh, kPasses, kIters, o.seed);
    return recolor(sh, tg);
}

inline std::vector<Shape> frame(const Image& img, const Image& bg, const Image& canvas, const Options& o, uint32_t seed, const stab::NoiseCfg& nc = stab::NoiseCfg{}, bool hybrid = false, bool* usedBlocks = nullptr) {
    if (usedBlocks) *usedBlocks = false;
    uint8_t mr, mg, mb;
    const std::vector<uint8_t> ch = stab::changedMask(img, bg, nc);
    size_t changed = 0; for (uint8_t v : ch) changed += v;
    if (!changed) return {};                                                   // frame identico al fondo: ningun objeto (y no hierve)
    // Objetivo de lo que cambia: con ruido espacial (dither, grano) se limpia con el filtro bilateral; con un GIF limpio, tal cual.
    Image clean = img;
    // El filtro solo con grano TEMPORAL (nc.strict): un tramado fijo no hierve, y filtrarlo borraba el detalle suave del fondo.
    const dn::Config cf = nc.strict ? dn::choose78(dn::noiseOf(img, o.alphaThreshold)) : dn::Config{};
    if (cf.mode) clean = dn::apply(img, o.alphaThreshold, cf);
    Image tg = compositeOnMean(clean, o.alphaThreshold, mr, mg, mb);
    for (size_t p = 0; p < ch.size(); ++p)
        if (!ch[p]) std::memcpy(&tg.rgba[p * 4], &canvas.rgba[p * 4], 3);      // coincide con el fondo: error 0, no se toca
    if (hybrid) {                                                 // 8: bloques BSP solo donde cambia (cuesta unos ms). Si con menos de la
        Image holes = tg;                                          // mitad del presupuesto ya son casi perfectos (partes moviles de color plano),
        for (size_t p = 0; p < ch.size(); ++p) holes.rgba[p * 4 + 3] = ch[p] ? 255 : 0;   // se quedan y no hace falta la busqueda
        std::vector<Shape> blocks = treeShapes(holes, std::max(1, std::max(1, o.budget) / 2), o.alphaThreshold, true, nullptr);
        if (!blocks.empty()) {
            Image all = canvas;
            const Image own = renderShapes(blocks, img.w, img.h);
            for (size_t p = 0; p < all.rgba.size(); p += 4) if (own.rgba[p + 3]) std::memcpy(&all.rgba[p], &own.rgba[p], 3);
            if (computePsnr(tg, all, o.alphaThreshold) >= kHybridFrame) {
                for (size_t k = 0; k < blocks.size(); ++k) blocks[k].z = int16_t(std::min<size_t>(k + 1, 32000));
                if (usedBlocks) *usedBlocks = true;
                return blocks;
            }
        }
    }
    Geo geo(tg, o.seed);
    geo.setOrient(o.orient);
    geo.setBoost(true, kFrameMul, kFrameMul);
    geo.setEarlyExit(true);                        // poco movimiento = el presupuesto por frame sobra: no seguir evaluando
    geo.setStart(kFrameStart);
    geo.setCanvasImage(canvas, mr, mg, mb);
    const int q = effectiveQuality(o), budget = std::max(1, o.budget);
    std::vector<Shape> sh = geo.run(budget, 1, q, nullptr, 0.f, 0.f);
    refineShapes(tg, canvas, sh, kPasses, kIters, seed);
    sh = recolor(sh, tg);      // ojo: recolor solo ve las formas propias; el fondo no tapa nada
    const int freed = budget - int(sh.size());
    if (freed > budget / 100) {                                                 // lo que quedo tapado se vuelve a gastar
        Image cur = canvas;
        const Image own = renderShapes(sh, img.w, img.h);
        for (size_t p = 0; p < cur.rgba.size(); p += 4)
            if (own.rgba[p + 3]) std::memcpy(&cur.rgba[p], &own.rgba[p], 3);
        geo.setCanvasImage(cur, mr, mg, mb);
        std::vector<Shape> extra = geo.run(freed, 2, q, nullptr, 0.f, 0.f);
        sh.insert(sh.end(), extra.begin(), extra.end());
        refineShapes(tg, canvas, sh, 1, kIters, seed + 99u);
        sh = recolor(sh, tg);
    }
    for (size_t k = 0; k < sh.size(); ++k) sh[k].z = int16_t(std::min<size_t>(k + 1, 32000));
    return sh;
}

} // namespace stat78

// Devuelve un Result por frame (todos con el mismo `fixed`), o vacio si el GIF no tiene fondo quieto.
inline std::vector<Result> convertStatic(const std::vector<Image>& frames, const std::vector<int>& idx, Method method, const Options& opt, Progress* prog, int threads) {
    const int n = int(idx.size());
    const bool hybrid = method == Method::Hybrid;                  // 8: base BSP donde ya es casi perfecta; 7: solo rectangulos girados
    if (n < 3 || opt.budget < 200) return {};
    const Image& first = frames[size_t(idx[0])];
    for (int f : idx)
        if (hasTransparency(frames[size_t(f)], opt.alphaThreshold)) return {};
    Options o = opt;
    o.budget = std::clamp(o.budget, 1, 80000);
    int W = 0, H = 0;
    { Image probe; probe.w = first.w; probe.h = first.h; geoRasterSize(probe, o, true, W, H); }
    std::vector<Image> img(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        img[size_t(i)] = stab::denoise(resizeArea(frames[size_t(idx[size_t(i)])], W, H));
        if (o.grayscale) img[size_t(i)] = toGrayscale(img[size_t(i)]);
    }
    std::vector<Image> sample;
    const int m = std::min(n, 25);
    for (int k = 0; k < m; ++k) sample.push_back(img[size_t(int64_t(k) * n / m)]);
    // ruido temporal: de el sale la tolerancia con la que un pixel cuenta como "distinto del fondo" (ver stab::analyzeNoise)
    stab::NoiseCfg nc = stab::analyzeNoise(sample);
    if (!nc.strict) {                                              // sin grano: si con la tolerancia de siempre ya no es quieto, no hace falta
        std::vector<Image> sub;                                    // la moda temporal (prueba barata: 8 frames frente a su mediana)
        for (int k = 0; k < 8; ++k) sub.push_back(sample[size_t(int64_t(k) * m / 8)]);
        const Image med = stab::medianImage(sub);
        double same0 = 0;
        for (const Image& s : sub) for (uint8_t v : stab::changedMask(s, med)) same0 += !v;
        if (same0 / (double(sub.size()) * W * H) < stat78::kMinStatic - 0.05) return {};
    }
    Image bg = stat78::modeImage(sample, nc.modeTol);
    if (nc.strict) {   // ruido espacial del fondo: filtro bilateral solo si ademas hay grano temporal
        const dn::Config cb = dn::choose78(dn::noiseOf(bg, o.alphaThreshold));
        if (cb.mode) bg = dn::apply(bg, o.alphaThreshold, cb);
    }
    std::vector<int> seen(size_t(W) * H, 0);
    double same = 0;
    std::vector<int> acc(size_t(W) * H, 0);                        // diferencia media de cada pixel con el fondo -> mapa local del grano
    for (const Image& s : sample) {
        if (nc.strict) for (size_t p = 0; p < acc.size(); ++p) {
            int m = 0;
            for (int k = 0; k < 3; ++k) m = std::max(m, std::abs(int(s.rgba[p * 4 + k]) - int(bg.rgba[p * 4 + k])));
            acc[p] += m;
        }
        const std::vector<uint8_t> ch = stab::changedMask(s, bg, nc);
        for (size_t p = 0; p < ch.size(); ++p) { seen[p] += !ch[p]; same += !ch[p]; }
    }
    if (same / (double(m) * W * H) < stat78::kMinStatic) return {};
    if (nc.strict) {                                              // donde el grano es mas fuerte, la tolerancia sube (ver stab::NoiseCfg::local)
        std::vector<int> mean(acc.size());
        for (size_t p = 0; p < acc.size(); ++p) mean[p] = (acc[p] + m / 2) / m;
        nc.localMap = stab::boxMean(mean, W, H, 3);
        for (double& v : nc.localMap) v = std::max(0.0, v - 3.0);   // los primeros niveles son cuantizacion, no grano
        nc.local = &nc.localMap;
    }
    std::vector<uint8_t> weight(size_t(W) * H, 0);
    for (size_t p = 0; p < weight.size(); ++p) weight[p] = seen[p] == 0 ? 0 : uint8_t(1 + std::min(7, seen[p] * 8 / m));
    int bgCount = std::min(stat78::kBgMax, o.budget * stat78::kBgFactor);
    if (o.fixedMax >= 0) bgCount = std::min(bgCount, o.fixedMax);      // respeta el maximo total de objetos del usuario
    if (bgCount < 200) return {};
    std::vector<Shape> fixed = stat78::background(bg, weight, o, bgCount, hybrid);
    for (size_t k = 0; k < fixed.size(); ++k) fixed[k].z = int16_t(std::min<size_t>(k, 32000));
    const Image canvas = renderShapes(fixed, W, H);

    auto finish = [&](Result& r) {
        r.rasterW = W; r.rasterH = H; r.aspect = float(first.w) / float(first.h);
        sanitizeResult(r);
        capLayers(r.shapes, 64, W, H);             // solo quita formas de las que ningun pixel depende (ver capLayers)
    };
    Result under;
    under.shapes = std::move(fixed);
    finish(under);
    const auto shared = std::make_shared<const std::vector<Shape>>(std::move(under.shapes));
    report(prog, 1.f / float(n + 1));

    std::vector<Result> out(static_cast<size_t>(n));
    std::atomic<int> next{0}, done{1}, bspMiss{0};
    threads = std::clamp(threads, 1, n);
    auto worker = [&]() {
        for (;;) {
            if (isCancelled(prog)) return;
            const int i = next.fetch_add(1);
            if (i >= n) return;
            try {
                Result r;
                bool usedBlocks = false;
                const bool tryBlocks = hybrid && bspMiss.load() < stat78::kHybridMaxMiss;   // 8: si nunca sale, no se sigue intentando
                r.shapes = stat78::frame(img[size_t(i)], bg, canvas, o, o.seed + uint32_t(i), nc, tryBlocks, &usedBlocks);
                if (tryBlocks) bspMiss.store(usedBlocks ? 0 : bspMiss.load() + 1);
                finish(r);
                r.fixed = shared;
                std::vector<Shape> all = *shared;
                for (auto& s : all) s.z = 0;
                all.insert(all.end(), r.shapes.begin(), r.shapes.end());
                std::stable_sort(all.begin(), all.end(), [](const Shape& a, const Shape& b) { return a.z < b.z; });
                r.psnr = computePsnr(img[size_t(i)], renderShapes(all, W, H), o.alphaThreshold);
                out[size_t(i)] = std::move(r);
            } catch (...) {
                out[size_t(i)] = Result{};
            }
            report(prog, float(done.fetch_add(1) + 1) / float(n + 1));
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    return out;
}

} // namespace gdx
