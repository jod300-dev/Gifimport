// ============================================================================
//  gdx :: ANIMACION ESTABLE para los metodos 7 y 8 (anti-hervor)
//
//  Antes cada frame se buscaba al azar por separado: hasta el fondo quieto recibia trazos distintos en cada frame (hervia).
//  Ahora:
//    1) se quita el ruido / tramado del GIF con un filtro que respeta los bordes;
//    2) se calcula UNA base: la mediana de los frames (el fondo sin lo que se mueve);
//    3) cada frame = objetos de la base donde la imagen coincide con ella (identicos en todos los frames)
//       + objetos nuevos solo donde cambia.
//    4) si en un frame casi todo se mueve (la base serviria de poco), se calcula entero, con la calidad de siempre.
// ============================================================================
#pragma once
#include <atomic>
#include <thread>
#include "engine.hpp"

namespace gdx {
namespace stab {

constexpr int kDn = 12;                 // filtro: solo promedia vecinos que difieren menos que esto
constexpr int kTol = 11;                // diferencia (suavizada) a partir de la cual un pixel "no es el de la base"
constexpr int kBad = 25;                // % de pixeles distintos que aun permite conservar un objeto de la base
constexpr double kMinReuse = 0.55;      // si un frame aprovecha menos que esto de la base, se calcula entero
constexpr double kEvals = 0.8;          // tope de busqueda en los objetos nuevos (1 = la del metodo de siempre por frame)
constexpr int kBoost = 1;               // niveles extra de busqueda cuando hay pocos objetos nuevos
constexpr double kReserve = 2.0;        // objetos reservados para lo que se mueve: fraccion movil x esto
constexpr double kMinReserve = 0.08;
constexpr double kDetailCut = 0.45;     // si se mueve mas que esta parte del detalle, no se calcula base
constexpr float kOrient = 0.6f;         // trazos a lo largo de los contornos

// Filtro sigma 3x3: promedia solo vecinos parecidos. Borra tramado y ruido sin emborronar contornos.
inline Image denoise(const Image& in) {
    Image out = in;
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            const uint8_t* c = in.at(x, y);
            int sr = 0, sg = 0, sb = 0, n = 0;
            for (int j = std::max(0, y - 1); j <= std::min(in.h - 1, y + 1); ++j)
                for (int i = std::max(0, x - 1); i <= std::min(in.w - 1, x + 1); ++i) {
                    const uint8_t* q = in.at(i, j);
                    if ((q[3] < 128) != (c[3] < 128)) continue;
                    if (std::abs(q[0] - c[0]) > kDn || std::abs(q[1] - c[1]) > kDn || std::abs(q[2] - c[2]) > kDn) continue;
                    sr += q[0]; sg += q[1]; sb += q[2]; ++n;
                }
            uint8_t* o = out.at(x, y);
            if (n) { o[0] = uint8_t((sr + n / 2) / n); o[1] = uint8_t((sg + n / 2) / n); o[2] = uint8_t((sb + n / 2) / n); }
        }
    return out;
}

// 1 = el pixel es distinto entre a y b (media 3x3 de la diferencia, mas un margen de 1 px).
inline std::vector<uint8_t> changedMask(const Image& a, const Image& b) {
    const int W = a.w, H = a.h;
    std::vector<int> d(size_t(W) * H);
    for (int i = 0; i < W * H; ++i) {
        int m = 0;
        for (int c = 0; c < 4; ++c) m = std::max(m, std::abs(int(a.rgba[size_t(i) * 4 + c]) - int(b.rgba[size_t(i) * 4 + c])));
        d[size_t(i)] = m;
    }
    std::vector<uint8_t> m(d.size(), 0), o(d.size(), 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            int s = 0, n = 0;
            for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); ++j)
                for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); ++i) { s += d[size_t(j) * W + i]; ++n; }
            m[size_t(y) * W + x] = (s > kTol * n || d[size_t(y) * W + x] > 3 * kTol) ? 1 : 0;
        }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int j = std::max(0, y - 1); j <= std::min(H - 1, y + 1); ++j)
                for (int i = std::max(0, x - 1); i <= std::min(W - 1, x + 1); ++i) o[size_t(y) * W + x] |= m[size_t(j) * W + i];
    return o;
}

// Que forma se ve en cada pixel (orden del vector = orden de dibujo). Mismo criterio de cobertura que refitVisible.
inline std::vector<int32_t> topMap(const std::vector<Shape>& sh, int W, int H) {
    std::vector<int32_t> top(size_t(W) * H, -1);
    for (size_t k = 0; k < sh.size(); ++k) {
        const Shape& s = sh[k];
        const double rad = s.rot * 3.14159265358979323846 / 180.0, cs = std::cos(rad), sn = std::sin(rad), hx = s.w * 0.5, hy = s.h * 0.5;
        const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);
        const int x0 = std::max(0, int(std::floor(s.cx - ex - 0.5))), x1 = std::min(W - 1, int(std::ceil(s.cx + ex + 0.5)));
        const int y0 = std::max(0, int(std::floor(s.cy - ey - 0.5))), y1 = std::min(H - 1, int(std::ceil(s.cy + ey + 0.5)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double dx = x + 0.5 - s.cx, dy = y + 0.5 - s.cy, lx = dx * cs + dy * sn, ly = -dx * sn + dy * cs;
                if (lx >= -hx - 1e-4 && lx < hx + 1e-4 && ly >= -hy - 1e-4 && ly < hy + 1e-4) top[size_t(y) * W + x] = int32_t(k);
            }
    }
    return top;
}

struct Base {
    Image img;                          // fondo mediano
    std::vector<Shape> shapes;          // en orden de dibujo
    std::vector<int32_t> top;
    std::vector<uint8_t> isBase;        // 1 = fondo / bloque BSP (nunca se quita: daria agujeros)
    std::vector<uint8_t> pic;           // render RGBA
};

// Mediana por canal de una muestra de frames: lo que "suele haber" en cada pixel.
inline Image medianImage(const std::vector<Image>& s) {
    Image m = s[0];
    std::vector<uint8_t> v(s.size());
    for (size_t i = 0; i < m.rgba.size(); ++i) {
        for (size_t k = 0; k < s.size(); ++k) v[k] = s[k].rgba[i];
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        m.rgba[i] = v[v.size() / 2];
    }
    return m;
}

// Calcula el frame `img` sobre la base. Devuelve false si no compensa (casi todo se mueve): entonces se calcula entero.
inline bool overBase(const Base& B, const Image& img, const Options& o, bool hybrid, bool alpha, Progress* prog, std::vector<Shape>& out) {
    const int W = img.w, H = img.h, N = W * H, budget = std::max(1, o.budget);
    if (B.shapes.empty()) return false;
    const std::vector<uint8_t> ch0 = changedMask(img, B.img);       // distinto de la base
    std::vector<uint8_t> valid(size_t(N), 1);
    if (alpha) for (int i = 0; i < N; ++i) valid[size_t(i)] = img.rgba[size_t(i) * 4 + 3] >= o.alphaThreshold ? 1 : 0;

    auto coversHole = [&](const Shape& s) {
        if (!alpha) return false;
        std::vector<Shape> one{s};
        const std::vector<int32_t> t = topMap(one, W, H);
        for (int i = 0; i < N; ++i) if (t[size_t(i)] >= 0 && !valid[size_t(i)]) return true;
        return false;
    };

    // ---- 1) objetos del frame 0 que siguen valiendo (identicos, mismo color) ----
    std::vector<uint32_t> vis(B.shapes.size(), 0), bad(B.shapes.size(), 0);
    for (int i = 0; i < N; ++i) { const int32_t k = B.top[size_t(i)]; if (k >= 0) { ++vis[size_t(k)]; bad[size_t(k)] += ch0[size_t(i)]; } }
    std::vector<Shape> keep; keep.reserve(size_t(budget));
    for (size_t k = 0; k < B.shapes.size(); ++k) {
        const bool stays = B.isBase[k] || (vis[k] > 0 && bad[k] * 100 <= vis[k] * uint32_t(kBad));
        if (stays && !(alpha && bad[k] > 0 && coversHole(B.shapes[k]))) keep.push_back(B.shapes[k]);
    }
    const size_t fromBase = keep.size();
    {   // objetos de la base que se ven y cambian de sitio: si son pocos los aprovechables y hay mucho movimiento, frame completo
        size_t cnt = 0; for (uint8_t v : ch0) cnt += v;
        size_t all = 0, kept = 0;
        for (size_t k = 0; k < B.shapes.size(); ++k) if (!B.isBase[k]) ++all;
        for (size_t k = 0; k < keep.size(); ++k) if (keep[k].z > 0) ++kept;
        if (cnt * 20 > size_t(N) && double(kept) < kMinReuse * double(all)) return false;
    }

    uint8_t mr, mg, mb;
    const Image target = compositeOnMean(img, o.alphaThreshold, mr, mg, mb);
    Image canvas = renderShapes(keep, W, H);

    // Donde nada cambio respecto al frame 0 y se ve lo mismo que entonces: el objetivo es lo que YA hay (error 0, no se toca).
    // Donde nada cambio respecto al frame anterior: se reponen sus objetos tal cual.
    std::vector<uint8_t> frozen(size_t(N), 0);
    Image goal = target;
    std::vector<uint8_t> weight(size_t(N), 1);
    for (int i = 0; i < N; ++i) {
        const size_t p = size_t(i) * 4;
        if (!ch0[size_t(i)] && canvas.rgba[p + 3] > 0 && canvas.rgba[p] == B.pic[p] && canvas.rgba[p + 1] == B.pic[p + 1] && canvas.rgba[p + 2] == B.pic[p + 2]) {
            frozen[size_t(i)] = 1; weight[size_t(i)] = 5;
            goal.rgba[p] = canvas.rgba[p]; goal.rgba[p + 1] = canvas.rgba[p + 1]; goal.rgba[p + 2] = canvas.rgba[p + 2];
        }
    }

    Geo geo(goal, o.seed);
    geo.setOrient(o.orient);
    geo.setBoost(true, 2.f, 2.f);                  // aqui hay que calcular muchos menos objetos: sobra tiempo
    geo.setWeights(weight);
    if (alpha) geo.setValid(valid);
    geo.setCanvasImage(canvas, mr, mg, mb);

    // ---- 3) huecos (solo con transparencia o en el metodo 8): bloques BSP donde queda error ----
    int freeN = budget - int(keep.size());
    canvas = renderShapes(keep, W, H);
    if ((hybrid || alpha) && freeN > 20) {
        Image holes = img; int need = 0;
        for (int i = 0; i < N; ++i) {
            const size_t p = size_t(i) * 4;
            int err = 0;
            for (int c = 0; c < 3; ++c) err = std::max(err, std::abs(int(canvas.rgba[p + size_t(c)]) - int(goal.rgba[p + size_t(c)])));
            const bool on = valid[size_t(i)] && !frozen[size_t(i)] && (canvas.rgba[p + 3] == 0 || err > 56);
            holes.rgba[p + 3] = on ? 255 : 0; need += on;
        }
        const int b1 = std::min(freeN * 3 / 10, need / 6);
        if (b1 >= 4) {
            std::vector<Shape> blocks = treeShapes(holes, b1, o.alphaThreshold, true, nullptr);
            for (auto& s : blocks) { s.z = 0; keep.push_back(s); }
            canvas = renderShapes(keep, W, H);
            geo.setCanvasImage(canvas, mr, mg, mb);
        }
    }

    // ---- 4) objetos nuevos. Menos que calcular = mas candidatos por objeto, sin pasar del coste de antes ----
    // tope de calculo por frame: como mucho EV veces las evaluaciones que hacia el metodo antiguo (presupuesto x (M + K))
    static const double kCost[6] = {48, 96, 192, 384, 768, 1536};
    const int q0 = effectiveQuality(o);
    double evals = budget * kCost[q0] * kEvals;
    auto fill = [&](int count) {
        count = std::min(count, int(evals / kCost[q0]));
        if (count < 1) return;
        int q = q0;
        while (q < std::min(4, q0 + kBoost) && count * kCost[q + 1] <= evals * 0.8) ++q;
        evals -= count * kCost[q];
        auto extra = geo.run(count, 1, q, nullptr, 0.f, 0.f);
        keep.insert(keep.end(), extra.begin(), extra.end());
    };
    fill(budget - int(keep.size()));

    // lo que quedo totalmente tapado se quita y ese presupuesto se vuelve a gastar (hasta 3 rondas)
    size_t nBase = fromBase;
    for (int round = 0; round < 3 && !isCancelled(prog); ++round) {
        const std::vector<int32_t> t = topMap(keep, W, H);
        std::vector<char> seen(keep.size(), 0);
        for (int32_t k : t) if (k >= 0) seen[size_t(k)] = 1;
        std::vector<Shape> alive; alive.reserve(keep.size());
        size_t nb = 0;
        for (size_t k = 0; k < keep.size(); ++k) {
            const bool isBg = k < nBase && keep[k].w >= W - 1 && keep[k].h >= H - 1;
            if (!seen[k] && !isBg) continue;
            if (k < nBase) ++nb;
            alive.push_back(keep[k]);
        }
        const int freed = budget - int(alive.size());
        keep = std::move(alive); nBase = nb;
        if (freed < std::max(8, budget / 100)) break;
        canvas = renderShapes(keep, W, H);
        geo.setCanvasImage(canvas, mr, mg, mb);
        fill(freed);
    }

    // ---- 5) color final: solo cambian los objetos que tocan pixeles no congelados; los tapados se quitan ----
    for (size_t i = 0; i < keep.size(); ++i) keep[i].z = 0;
    const std::vector<int32_t> top = topMap(keep, W, H);
    std::vector<double> sr(keep.size(), 0), sg(keep.size(), 0), sb(keep.size(), 0);
    std::vector<uint32_t> n(keep.size(), 0), cnt(keep.size(), 0), live(keep.size(), 0);
    for (int i = 0; i < N; ++i) {
        const int32_t k = top[size_t(i)]; if (k < 0) continue;
        ++n[size_t(k)];
        if (!frozen[size_t(i)] && valid[size_t(i)]) {
            const size_t p = size_t(i) * 4;
            ++live[size_t(k)]; sr[size_t(k)] += target.rgba[p]; sg[size_t(k)] += target.rgba[p + 1]; sb[size_t(k)] += target.rgba[p + 2];
        }
    }
    out.clear(); out.reserve(keep.size());
    for (size_t k = 0; k < keep.size(); ++k) {
        Shape s = keep[k];
        const bool isBg = k < nBase && s.w >= W - 1 && s.h >= H - 1;
        if (n[k] == 0 && !isBg) continue;
        if (!isBg && live[k] * 2 > n[k]) {                       // mayoria de sus pixeles cambiaron: color nuevo
            const int R = int(sr[k] / live[k] + 0.5), G = int(sg[k] / live[k] + 0.5), Bl = int(sb[k] / live[k] + 0.5);
            if (std::abs(R - s.r) > 6 || std::abs(G - s.g) > 6 || std::abs(Bl - s.b) > 6) { s.r = uint8_t(R); s.g = uint8_t(G); s.b = uint8_t(Bl); }
        }
        out.push_back(s);
    }
    for (size_t i = 0; i < out.size(); ++i) out[i].z = int16_t(std::min<size_t>(i + 1, 32000));
    return true;
}

} // namespace stab

// Convierte los frames `idx` (metodos 7 / 8) con coherencia entre frames. Devuelve un Result por frame, o vacio si no conviene
// (entonces el que llama usa la conversion frame a frame).
inline std::vector<Result> convertStable(const std::vector<Image>& frames, const std::vector<int>& idx, Method method, const Options& opt,
                                         Progress* prog, int threads) {
    const int n = int(idx.size());
    std::vector<Result> out(static_cast<size_t>(n));
    if (n == 0) return {};
    const Image& first = frames[size_t(idx[0])];
    const bool hybrid = method == Method::Hybrid;
    Options o = opt; o.stable78 = false;
    if (o.orient <= 0.f) o.orient = stab::kOrient;            // acabado mas limpio y natural
    o.budget = std::clamp(o.budget, 1, 80000);

    // recorte comun a todos los frames (GIF con transparencia: no malgastar resolucion en el vacio)
    int x0 = first.w, y0 = first.h, x1 = -1, y1 = -1;
    bool alpha = false;
    for (int f : idx) {
        const Image& im = frames[size_t(f)];
        if (hasTransparency(im, o.alphaThreshold)) alpha = true;
        int a, b, c, d;
        opaqueBounds(im, o.alphaThreshold, a, b, c, d);
        if (c >= 0) { x0 = std::min(x0, a); y0 = std::min(y0, b); x1 = std::max(x1, c); y1 = std::max(y1, d); }
    }
    if (!alpha || x1 < 0) { x0 = 0; y0 = 0; x1 = first.w - 1; y1 = first.h - 1; }
    const int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    // metodo 8 con transparencia, o muy pocos objetos: salia peor que calcular cada frame -> vacio = camino de siempre
    if ((hybrid && alpha) || o.budget < 200) return {};

    int W = 0, H = 0;
    { Image probe; probe.w = cw; probe.h = ch; geoRasterSize(probe, o, true, W, H); }
    auto prepare = [&](int k) {
        const Image& src = frames[size_t(idx[size_t(k)])];
        Image crop; crop.w = cw; crop.h = ch; crop.rgba.resize(size_t(cw) * ch * 4);
        for (int y = 0; y < ch; ++y) std::memcpy(crop.at(0, y), src.at(x0, y0 + y), size_t(cw) * 4);
        Image r = stab::denoise(resizeArea(crop, W, H));
        if (o.grayscale) r = toGrayscale(r);
        return r;
    };
    auto finish = [&](Result& r) {                     // del raster recortado al lienzo completo
        r.aspect = float(first.w) / float(first.h);
        const double kx = double(cw) / W, ky = double(ch) / H;
        const double natural = std::max(W * double(first.w) / cw, H * double(first.h) / ch);
        const double sc = natural > 1536.0 ? 1536.0 / natural : 1.0;
        const int RW = std::max(1, int(std::lround(first.w / kx * sc))), RH = std::max(1, int(std::lround(first.h / ky * sc)));
        const double fx = double(RW) / first.w, fy = double(RH) / first.h;
        for (auto& s : r.shapes) {
            s.cx = float((x0 + s.cx * kx) * fx); s.cy = float((y0 + s.cy * ky) * fy);
            s.w = float(s.w * kx * fx);          s.h = float(s.h * ky * fy);
        }
        r.rasterW = RW; r.rasterH = RH;
        sanitizeResult(r);
        capLayers(r.shapes);
    };
    auto psnrOf = [&](const Image& img, const std::vector<Shape>& sh) { return computePsnr(img, renderShapes(sh, W, H), o.alphaThreshold); };

    // base: mediana de hasta 25 frames repartidos
    stab::Base B;
    double moving = 0, detailMoving = 0;
    {
        const int m = std::min(n, 25);
        std::vector<Image> sample;
        sample.reserve(size_t(m));
        for (int k = 0; k < m; ++k) sample.push_back(prepare(int(int64_t(k) * n / m)));
        B.img = stab::medianImage(sample);
        for (const Image& im : sample) for (uint8_t v : stab::changedMask(im, B.img)) moving += v;
        moving /= double(sample.size()) * W * H;
        // cuanto del DETALLE (bordes) se mueve: si es casi todo, una base no sirve y no se gasta tiempo en calcularla
        double all = 0, mov = 0;
        for (const Image& im : sample) {
            const std::vector<uint8_t> ch = stab::changedMask(im, B.img);
            for (int y = 0; y + 1 < H; ++y)
                for (int x = 0; x + 1 < W; ++x) {
                    const uint8_t *p = im.at(x, y), *r = im.at(x + 1, y), *d = im.at(x, y + 1);
                    const int g = std::abs(p[1] - r[1]) + std::abs(p[1] - d[1]);
                    all += g; if (ch[size_t(y) * W + x]) mov += g;
                }
        }
        detailMoving = all > 0 ? mov / all : 0.0;
    }
    // la base no gasta todo: se reserva sitio para lo que se mueve (mas cuanto mas se mueve)
    Options ob = o;
    ob.deepSearch = true;
    ob.budget = std::max(1, int(o.budget * (1.0 - std::clamp(moving * stab::kReserve, stab::kMinReserve, 0.4))));
    if (detailMoving <= stab::kDetailCut) B.shapes = convertCore(B.img, method, ob, nullptr).shapes;
    std::stable_sort(B.shapes.begin(), B.shapes.end(), [](const Shape& a, const Shape& b) { return a.z < b.z; });
    if (hybrid && std::all_of(B.shapes.begin(), B.shapes.end(), [](const Shape& s) { return s.z == 0; })) B.shapes.clear();
    B.top = stab::topMap(B.shapes, W, H);
    B.isBase.assign(B.shapes.size(), 0);
    if (!alpha) for (size_t k = 0; k < B.shapes.size(); ++k) B.isBase[k] = B.shapes[k].z == 0 ? 1 : 0;
    B.pic = renderShapes(B.shapes, W, H).rgba;
    report(prog, 0.5f / float(n));

    std::atomic<int> next{0}, done{0};
    threads = std::clamp(threads, 1, n);
    auto worker = [&]() {
        for (;;) {
            if (isCancelled(prog)) return;
            const int i = next.fetch_add(1);
            if (i >= n) return;
            try {
                const Image img = prepare(i);
                Result r;
                r.rasterW = W; r.rasterH = H; r.hadAlpha = alpha;
                if (!stab::overBase(B, img, o, hybrid, alpha, prog, r.shapes)) r.shapes = convertCore(img, method, o, nullptr).shapes;
                r.psnr = psnrOf(img, r.shapes);
                finish(r);
                out[size_t(i)] = std::move(r);
            } catch (...) {
                out[size_t(i)] = Result{};
            }
            report(prog, float(done.fetch_add(1) + 1) / float(n));
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    return out;
}

} // namespace gdx
