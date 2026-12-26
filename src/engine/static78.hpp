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

constexpr double kMinStatic = 0.50;     // parte de cada frame (de media) que debe coincidir con el fondo para que compense
constexpr int kBgFactor = 2;            // objetos del fondo = los de un frame x esto
constexpr int kBgMax = 4000;
constexpr float kFrameMul = 1.25f;      // busqueda inicial por objeto (el resto del tiempo lo usa el reajuste)
constexpr float kFrameStart = 0.35f;    // el lienzo ya esta casi hecho: no empezar por formas enormes
constexpr int kPasses = 2, kIters = 24;

// Valor mas repetido (con tolerancia) de cada pixel.
inline Image modeImage(const std::vector<Image>& s) {
    Image m = s[0];
    const int n = int(s.size());
    auto parecido = [](const uint8_t* a, const uint8_t* b) { return std::abs(a[0] - b[0]) <= 14 && std::abs(a[1] - b[1]) <= 14 && std::abs(a[2] - b[2]) <= 14; };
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

inline std::vector<Shape> background(const Image& bg, const std::vector<uint8_t>& weight, const Options& o, int count) {
    uint8_t mr, mg, mb;
    const Image tg = compositeOnMean(bg, o.alphaThreshold, mr, mg, mb);
    Geo geo(tg, o.seed);
    geo.setOrient(o.orient);
    geo.setBoost(true, 2.f, 2.f);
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

inline std::vector<Shape> frame(const Image& img, const Image& bg, const Image& canvas, const Options& o, uint32_t seed) {
    uint8_t mr, mg, mb;
    Image tg = compositeOnMean(img, o.alphaThreshold, mr, mg, mb);
    const std::vector<uint8_t> ch = stab::changedMask(img, bg);
    for (size_t p = 0; p < ch.size(); ++p)
        if (!ch[p]) std::memcpy(&tg.rgba[p * 4], &canvas.rgba[p * 4], 3);      // coincide con el fondo: error 0, no se toca
    Geo geo(tg, o.seed);
    geo.setOrient(o.orient);
    geo.setBoost(true, kFrameMul, kFrameMul);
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
inline std::vector<Result> convertStatic(const std::vector<Image>& frames, const std::vector<int>& idx, const Options& opt, Progress* prog, int threads) {
    const int n = int(idx.size());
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
    const Image bg = stat78::modeImage(sample);
    std::vector<int> seen(size_t(W) * H, 0);
    double same = 0;
    for (const Image& s : sample) {
        const std::vector<uint8_t> ch = stab::changedMask(s, bg);
        for (size_t p = 0; p < ch.size(); ++p) { seen[p] += !ch[p]; same += !ch[p]; }
    }
    if (same / (double(m) * W * H) < stat78::kMinStatic) return {};
    std::vector<uint8_t> weight(size_t(W) * H, 0);
    for (size_t p = 0; p < weight.size(); ++p) weight[p] = seen[p] == 0 ? 0 : uint8_t(1 + std::min(7, seen[p] * 8 / m));
    int bgCount = std::min(stat78::kBgMax, o.budget * stat78::kBgFactor);
    if (o.fixedMax >= 0) bgCount = std::min(bgCount, o.fixedMax);      // respeta el maximo total de objetos del usuario
    if (bgCount < 200) return {};
    std::vector<Shape> fixed = stat78::background(bg, weight, o, bgCount);
    for (size_t k = 0; k < fixed.size(); ++k) fixed[k].z = int16_t(std::min<size_t>(k, 32000));
    const Image canvas = renderShapes(fixed, W, H);

    auto finish = [&](Result& r) {
        r.rasterW = W; r.rasterH = H; r.aspect = float(first.w) / float(first.h);
        sanitizeResult(r);
        capLayers(r.shapes);
    };
    Result under;
    under.shapes = std::move(fixed);
    finish(under);
    const auto shared = std::make_shared<const std::vector<Shape>>(std::move(under.shapes));
    report(prog, 1.f / float(n + 1));

    std::vector<Result> out(static_cast<size_t>(n));
    std::atomic<int> next{0}, done{1};
    threads = std::clamp(threads, 1, n);
    auto worker = [&]() {
        for (;;) {
            if (isCancelled(prog)) return;
            const int i = next.fetch_add(1);
            if (i >= n) return;
            try {
                Result r;
                r.shapes = stat78::frame(img[size_t(i)], bg, canvas, o, o.seed + uint32_t(i));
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
