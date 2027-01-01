// Comparacion de los metodos 7/8 del GIF Importer con el conversor de gdart (zeronvi, gdart-main) sobre los MISMOS GIF.
// Ambos resultados se rasterizan a la resolucion ORIGINAL del GIF (lo que se veria en GD) y se mide el PSNR contra el frame original.
//
//   compare_gdart <gif> ours  <metodo 7|8> <objetos/frame> [hilos]        (env QUALITY=0..3 RASTER=384 como bench78)
//   compare_gdart <gif> gdart <detail> <colors> <simplify> <shapes 0|1> <aim>   (aim 0 = tantas formas como rectangulos)
//
// Salida (tabulador): motor  frames  raster  objetos/frame  PSNR_nativo  PSNR_raster  ms
// env: DUMP=<dir> vuelca t<i>.ppm (GIF) y r<i>.ppm (render) a resolucion nativa; MAXFRAMES=n limita los frames medidos.
//
// Compilacion (el nucleo de gdart se compila aparte; Converter.cpp necesita la copia adaptda a GCC por _BitInt):
//   g++ -std=c++2b -O2 -pthread -I<gdart/src> -I scratch/build/gdart_compat -I<mod>/src/engine -I<mod>/include \
//       scripts/compare_gdart.cpp scratch/build/gdart_{Converter,Shapes,PixelArt}.o -o scratch/build/compare_gdart
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "gifanim.hpp"
#include "Converter.hpp"
#include "Shapes.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
using namespace gdx;

static void writePpm(const std::string& p, int W, int H, const std::vector<uint8_t>& rgb) {
    std::ofstream f(p, std::ios::binary); f << "P6\n" << W << " " << H << "\n255\n";
    for (size_t k = 0; k < rgb.size(); ++k) f.put(char(rgb[k]));
}
static std::vector<uint8_t> toRgb(const Image& im) {
    std::vector<uint8_t> o(size_t(im.w) * im.h * 3);
    for (size_t k = 0; k < size_t(im.w) * im.h; ++k) { o[k * 3] = im.rgba[k * 4]; o[k * 3 + 1] = im.rgba[k * 4 + 1]; o[k * 3 + 2] = im.rgba[k * 4 + 2]; }
    return o;
}
static double psnrRgb(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double e = 0; const size_t n = a.size() / 3;
    for (size_t k = 0; k < n; ++k) for (int c = 0; c < 3; ++c) { const double d = double(a[k * 3 + c]) - b[k * 3 + c]; e += d * d; }
    return e <= 0 ? 99.0 : 10 * std::log10(255.0 * 255.0 / (e / double(n * 3)));
}
// nearest-neighbour upscale of an RGB buffer
static std::vector<uint8_t> upscale(const std::vector<uint8_t>& src, int w, int h, int W, int H) {
    std::vector<uint8_t> o(size_t(W) * H * 3);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const int sx = std::min(w - 1, x * w / W), sy = std::min(h - 1, y * h / H);
        for (int c = 0; c < 3; ++c) o[(size_t(y) * W + x) * 3 + c] = src[(size_t(sy) * w + sx) * 3 + c];
    }
    return o;
}

// bilinear upscale of an RGB buffer
static std::vector<uint8_t> upscaleLinear(const std::vector<uint8_t>& src, int w, int h, int W, int H) {
    std::vector<uint8_t> o(size_t(W) * H * 3);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const double fx = (x + 0.5) * w / W - 0.5, fy = (y + 0.5) * h / H - 0.5;
        const int x0 = std::clamp(int(std::floor(fx)), 0, w - 1), y0 = std::clamp(int(std::floor(fy)), 0, h - 1), x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
        const double tx = std::clamp(fx - x0, 0.0, 1.0), ty = std::clamp(fy - y0, 0.0, 1.0);
        for (int c = 0; c < 3; ++c) {
            const double a = src[(size_t(y0) * w + x0) * 3 + c], b = src[(size_t(y0) * w + x1) * 3 + c], d = src[(size_t(y1) * w + x0) * 3 + c], e = src[(size_t(y1) * w + x1) * 3 + c];
            o[(size_t(y) * W + x) * 3 + c] = uint8_t(std::clamp((a * (1 - tx) + b * tx) * (1 - ty) + (d * (1 - tx) + e * tx) * ty + 0.5, 0.0, 255.0));
        }
    }
    return o;
}

// ---- rasterizador de las formas de gdart (Solid/Fade/Corner/Inner) a cualquier escala, con 2x2 muestras por pixel ----
static int gVariant = 0;   // diagnostico: 1 = w,h como semiejes, 2 = giro al reves, 3 = orden inverso, 4 = u/v cambiados
static std::vector<uint8_t> paintShapes(const std::vector<pix::Shape>& shapes, int rw, int rh, int W, int H, int ss) {
    std::vector<float> acc(size_t(W) * H * 3, 0.f), cov(size_t(W) * H, 0.f);
    std::vector<size_t> order(shapes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return gVariant == 3 ? shapes[a].layer > shapes[b].layer : shapes[a].layer < shapes[b].layer; });
    const double sx = double(rw) / W, sy = double(rh) / H;   // pixel nativo -> pixel del resultado
    for (size_t oi : order) {
        const pix::Shape& s = shapes[oi];
        const pix::Color col = pix::colorOf(s.tone);
        const double th = (gVariant == 2 ? -s.turn : s.turn) * 3.14159265358979323846 / 180.0, cs = std::cos(th), sn = std::sin(th);
        const double hx = (gVariant == 1 ? s.w : s.w * 0.5), hy = (gVariant == 1 ? s.h : s.h * 0.5);
        const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);   // en pixeles del resultado
        const int x0 = std::max(0, int(std::floor((s.x - ex) / sx)) - 1), x1 = std::min(W - 1, int(std::ceil((s.x + ex) / sx)) + 1);
        const int y0 = std::max(0, int(std::floor((s.y - ey) / sy)) - 1), y1 = std::min(H - 1, int(std::ceil((s.y + ey) / sy)) + 1);
        if (s.kind == pix::Shape::Solid) {
            // solido: dentro/fuera por muestra
            for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                float a = 0;
                for (int j = 0; j < ss; ++j) for (int i = 0; i < ss; ++i) {
                    const double px = (x + (i + 0.5) / ss) * sx - s.x, py = (y + (j + 0.5) / ss) * sy - s.y;
                    const double lx = px * cs + py * sn, ly = -px * sn + py * cs;
                    if (std::abs(lx) <= hx && std::abs(ly) <= hy) a += 1.f / (ss * ss);
                }
                if (a <= 0) continue;
                float* c = &acc[(size_t(y) * W + x) * 3]; float& k = cov[size_t(y) * W + x];
                // composicion "over" con alfa a: color nuevo encima
                for (int q = 0; q < 3; ++q) c[q] = c[q] * (1 - a) + float(q == 0 ? col.r : q == 1 ? col.g : col.b) * a;
                k = k * (1 - a) + a;
            }
            continue;
        }
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            float a = 0;
            for (int j = 0; j < ss; ++j) for (int i = 0; i < ss; ++i) {
                const double px = (x + (i + 0.5) / ss) * sx - s.x, py = (y + (j + 0.5) / ss) * sy - s.y;
                const double lx = px * cs + py * sn, ly = -px * sn + py * cs;
                if (std::abs(lx) > hx || std::abs(ly) > hy) continue;
                const float uu = float((lx + hx) / (2 * hx)), vv = float((ly + hy) / (2 * hy));
                a += pix::fadeOf(s.kind, gVariant == 4 ? vv : uu, gVariant == 4 ? uu : vv) / (ss * ss);
            }
            if (a <= 0) continue;
            float* c = &acc[(size_t(y) * W + x) * 3]; float& k = cov[size_t(y) * W + x];
            for (int q = 0; q < 3; ++q) c[q] = c[q] * (1 - a) + float(q == 0 ? col.r : q == 1 ? col.g : col.b) * a;
            k = k * (1 - a) + a;
        }
    }
    std::vector<uint8_t> o(size_t(W) * H * 3);
    for (size_t p = 0; p < size_t(W) * H; ++p) {
        const float k = std::min(1.f, cov[p]);
        for (int q = 0; q < 3; ++q) o[p * 3 + q] = uint8_t(std::clamp((k > 0 ? acc[p * 3 + q] / k : 0.f) + 0.5f, 0.f, 255.f));
    }
    return o;
}

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "uso: compare_gdart gif ours <metodo> <objetos> [hilos] | gdart <detail> <colors> <simplify> <shapes> <aim>\n"); return 2; }
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    if (!g.ok()) { std::fprintf(stderr, "gif invalido: %s\n", g.error.c_str()); return 1; }
    const int NW = g.w, NH = g.h;
    const std::string engine = argv[2], dump = getenv("DUMP") ? getenv("DUMP") : "";
    gVariant = getenv("VARIANT") ? atoi(getenv("VARIANT")) : 0;
    const int maxFrames = getenv("MAXFRAMES") ? atoi(getenv("MAXFRAMES")) : 100000;
    double psnrSum = 0, psnrRas = 0; int nOk = 0; double objSum = 0; int rasterW = 0, rasterH = 0; double ms = 0; double psnrMin = 1e9;
    std::vector<std::vector<uint8_t>> dumpsR, dumpsT;
    if (engine == "ours") {
        const int uiMethod = atoi(argv[3]), budget = atoi(argv[4]);
        const Method method = uiMethod == 7 ? Method::Geometrize : Method::Hybrid;
        const int threads = argc > 5 ? atoi(argv[5]) : 1;
        GifPlan plan = planFrames(g, 300, 1.0, 0.03);
        const int N = std::min(plan.count(), maxFrames);
        Options o; o.budget = std::max(1, budget);
        o.maxRaster = getenv("RASTER") ? atoi(getenv("RASTER")) : 384;
        o.quality = getenv("QUALITY") ? atoi(getenv("QUALITY")) : 0;
        o.stable78 = true; o.orient = stab::kOrient; o.fixedBackground = !getenv("FIXED") || atoi(getenv("FIXED")) != 0;
        o.maxChannels = 0; o.mainChannels = false; o.colorChannels = false; o.lightSpecialChannels = true;
        o.seed = 1337;
        const double t0 = nowMs();
        std::vector<Result> res = convertFrames(g, plan, method, o, nullptr, threads);
        ms = nowMs() - t0;
        for (auto& r : res) { rasterW = std::max(rasterW, r.rasterW); rasterH = std::max(rasterH, r.rasterH); }
        for (int i = 0; i < N; ++i) {
            const Result& r = res[size_t(i)];
            std::vector<Shape> all;
            if (r.fixed) for (auto s : *r.fixed) { s.z = 0; all.push_back(s); }
            for (auto s : r.shapes) { s.z = int16_t(all.size() + 1); all.push_back(s); }
            if (all.empty()) continue;
            objSum += double(all.size());
            if (getenv("SHAPESTATS") && i == 0) {   // composicion de las formas del frame 0: finas y alargadas = trazos de linea
                int thin = 0, thinLong = 0, big = 0; double area = 0;
                for (auto& q : all) { const float mn = std::min(q.w, q.h), mx = std::max(q.w, q.h); area += q.w * q.h; if (mn <= 6 && mx / std::max(1.f, mn) >= 2.5f) { ++thin; thinLong += mx >= 12; } big += q.w * q.h >= 400; }
                std::fprintf(stderr, "  [formas frame 0] total %zu: finas y alargadas (grosor<=6, proporcion>=2,5) %d (de ellas largas >=12 px: %d); grandes (>=20x20) %d; area media %.0f px\n", all.size(), thin, thinLong, big, area / all.size());
            }
            const Image& nat = g.frames[size_t(plan.idx[size_t(i)])];
            std::vector<uint8_t> tn = toRgb(nat);
            // render nativo: mismas formas escaladas al tamano del GIF
            const double kx = double(NW) / r.rasterW, ky = double(NH) / r.rasterH;
            std::vector<Shape> sc = all;
            for (auto& s : sc) { s.cx = float((s.cx + 0.5) * kx - 0.5); s.cy = float((s.cy + 0.5) * ky - 0.5); s.w = float(s.w * kx); s.h = float(s.h * ky); }
            Image rn = renderShapes(sc, NW, NH);
            std::vector<uint8_t> rnRgb = toRgb(rn);
            const double p = psnrRgb(tn, rnRgb);
            psnrSum += p; psnrMin = std::min(psnrMin, p); ++nOk;
            psnrRas += computePsnr(resizeArea(nat, r.rasterW, r.rasterH), renderShapes(all, r.rasterW, r.rasterH), 1);
            if (!dump.empty()) { dumpsR.push_back(rnRgb); dumpsT.push_back(tn); }
        }
        std::printf("%s\tm%d\t%d\t%dx%d\t%.0f\t%.2f\t%.2f\t%.0f\t%.2f\n", "gifimporter", uiMethod, N, rasterW, rasterH, objSum / std::max(1, nOk), psnrSum / std::max(1, nOk), psnrRas / std::max(1, nOk), ms, psnrMin);
    } else {
        pix::Animation src;
        for (const Image& im : g.frames) { pix::Image p; p.width = im.w; p.height = im.h; p.rgba = im.rgba; src.frames.push_back(p); }
        src.delays = g.delaysMs; src.delays.resize(src.frames.size(), 100);
        pix::Options o; o.detail = atoi(argv[3]); o.colors = atoi(argv[4]); o.simplify = atoi(argv[5]); o.shapes = atoi(argv[6]) != 0; o.aim = atoi(argv[7]);
        o.autoLevel = pix::kManual; o.slopes = false; o.maxObjects = 0;
        const double t0 = nowMs();
        pix::Result r = pix::convert(src, o, nullptr);
        ms = nowMs() - t0;
        if (!r.error.empty()) { std::fprintf(stderr, "gdart: %s\n", r.error.c_str()); return 1; }
        rasterW = r.width; rasterH = r.height;
        const int F = int(std::min(r.pictures.size(), size_t(maxFrames)));
        const bool useShapes = !r.shapes.empty();
        if (useShapes && getenv("SHOWNDBG")) {
            int kinds[4] = {0, 0, 0, 0}; double wsum = 0, hsum = 0; int sets = 0;
            for (auto& s : r.shapes) { kinds[s.kind & 3]++; wsum += s.w; hsum += s.h; sets = std::max(sets, s.set); }
            std::fprintf(stderr, "  [formas] total %zu: solidas %d, degradadas %d, esquina %d, interior %d; tamano medio %.1fx%.1f px; sets %d; capas %d..%d\n", r.shapes.size(), kinds[0], kinds[1], kinds[2], kinds[3], wsum / r.shapes.size(), hsum / r.shapes.size(), sets, r.shapes.front().layer, r.shapes.back().layer);
            for (int k = 0; k < 4 && k < int(r.shapes.size()); ++k) { const auto& s = r.shapes[k]; const pix::Color c = pix::colorOf(s.tone); std::fprintf(stderr, "    forma %d: x=%.1f y=%.1f w=%.1f h=%.1f turn=%.1f kind=%d set=%d layer=%d rgb=%d,%d,%d\n", k, s.x, s.y, s.w, s.h, s.turn, s.kind, s.set, s.layer, c.r, c.g, c.b); }
        }
        // frame del resultado -> frame del GIF (por tiempo acumulado)
        std::vector<int> from(F, 0);
        { int t = 0, acc = 0, k = 0; for (int n = 0; n < F; ++n) { while (k + 1 < int(src.delays.size()) && acc + src.delays[size_t(k)] <= t) acc += src.delays[size_t(k++)]; from[size_t(n)] = k; t += n < int(r.delays.size()) ? r.delays[size_t(n)] : 100; } }
        for (int n = 0; n < F; ++n) {
            // objetos visibles en este frame
            double vis = 0;
            auto visible = [&](int set) { return set == 0 || (set < int(r.sets.size()) && n < int(r.sets[size_t(set)].size()) && r.sets[size_t(set)][size_t(n)]); };
            if (useShapes) { for (const auto& s : r.shapes) vis += visible(s.set); }
            else { for (const auto& q : r.rects) vis += visible(q.set); }
            objSum += vis;
            const Image& nat = g.frames[size_t(from[size_t(n)])];
            std::vector<uint8_t> tn = toRgb(nat);
            std::vector<uint8_t> rn;
            if (useShapes && getenv("USE_SHOWN") && n < int(r.shown.size())) {   // la vista previa del propio gdart, ampliada
                std::vector<uint8_t> sh(size_t(r.shownWidth) * r.shownHeight * 3);
                for (size_t p = 0; p < sh.size() / 3; ++p) { sh[p * 3] = r.shown[size_t(n)][p * 4]; sh[p * 3 + 1] = r.shown[size_t(n)][p * 4 + 1]; sh[p * 3 + 2] = r.shown[size_t(n)][p * 4 + 2]; }
                rn = upscaleLinear(sh, r.shownWidth, r.shownHeight, NW, NH);
            }
            else if (useShapes) {
                std::vector<pix::Shape> vis; for (auto& q : r.shapes) if (gVariant == 5 || (gVariant != 6 && visible(q.set)) || (gVariant == 6 && q.set == 0)) vis.push_back(q);
                rn = paintShapes(vis, r.width, r.height, NW, NH, 2);
            }
            else {
                std::vector<int> idx = pix::draw(r, n);
                std::vector<uint8_t> small(size_t(r.width) * r.height * 3);
                for (size_t p = 0; p < idx.size(); ++p) { const int c = idx[p]; const pix::Color col = c < 0 ? pix::Color{255, 0, 255} : r.palette[size_t(c)]; small[p * 3] = col.r; small[p * 3 + 1] = col.g; small[p * 3 + 2] = col.b; }
                rn = upscale(small, r.width, r.height, NW, NH);
            }
            const double p = psnrRgb(tn, rn);
            psnrSum += p; psnrMin = std::min(psnrMin, p); ++nOk;
            // PSNR a la resolucion de trabajo del resultado (referencia reducida con el mismo area)
            std::vector<uint8_t> ref = toRgb(resizeArea(nat, r.width, r.height));
            std::vector<uint8_t> rs;
            if (useShapes) {
                rs = paintShapes(r.shapes, r.width, r.height, r.width, r.height, 1);
                if (n < int(r.shown.size()) && getenv("SHOWNDBG")) {   // contraste del rasterizador propio con la vista previa de gdart (a su tamano)
                    std::vector<uint8_t> sh(size_t(r.shownWidth) * r.shownHeight * 3);
                    {   // alfa de la vista previa de gdart
                        std::vector<uint8_t> al(size_t(r.shownWidth) * r.shownHeight);
                        for (size_t p = 0; p < al.size(); ++p) al[p] = r.shown[size_t(n)][p * 4 + 3];
                        int low = 0, mid = 0; for (uint8_t v : al) { low += v < 128; mid += v >= 128 && v < 250; }
                        std::fprintf(stderr, "  [alfa de shown] opaco %.1f%%, parcial %.1f%%, transparente %.1f%%\n", 100.0 * (al.size() - low - mid) / al.size(), 100.0 * mid / al.size(), 100.0 * low / al.size());
                        if (getenv("DUMP")) writePpm(std::string(getenv("DUMP")) + "/gdart_shown_alpha_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, std::vector<uint8_t>(al.begin(), al.end()));
                    }
                    for (size_t p = 0; p < sh.size() / 3; ++p) { sh[p * 3] = r.shown[size_t(n)][p * 4]; sh[p * 3 + 1] = r.shown[size_t(n)][p * 4 + 1]; sh[p * 3 + 2] = r.shown[size_t(n)][p * 4 + 2]; }
                    std::vector<pix::Shape> vis; for (auto& q : r.shapes) if (gVariant == 5 || (gVariant != 6 && visible(q.set)) || (gVariant == 6 && q.set == 0)) vis.push_back(q);
                    std::vector<uint8_t> mine = paintShapes(vis, r.width, r.height, r.shownWidth, r.shownHeight, 1);
                    std::fprintf(stderr, "  [rasterizador propio vs shown de gdart, frame %d, %dx%d] PSNR %.1f dB\n", n, r.shownWidth, r.shownHeight, psnrRgb(sh, mine));
                    if (getenv("SHOWNDBG") && getenv("DUMP")) {   // diagnostico: solo solidas / solo degradadas
                        std::vector<pix::Shape> sol, fad; for (auto& q : r.shapes) (q.kind == pix::Shape::Solid ? sol : fad).push_back(q);
                        for (int cnt : {2, 6, 20}) { std::vector<pix::Shape> few(r.shapes.begin(), r.shapes.begin() + std::min<size_t>(cnt, r.shapes.size())); writePpm(std::string(getenv("DUMP")) + "/gdart_first" + std::to_string(cnt) + "_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, paintShapes(few, r.width, r.height, r.shownWidth, r.shownHeight, 1)); }
                        writePpm(std::string(getenv("DUMP")) + "/gdart_solids_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, paintShapes(sol, r.width, r.height, r.shownWidth, r.shownHeight, 1));
                        writePpm(std::string(getenv("DUMP")) + "/gdart_fades_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, paintShapes(fad, r.width, r.height, r.shownWidth, r.shownHeight, 1));
                    }
                    if (getenv("SHOWNDBG") && getenv("DUMP")) { writePpm(std::string(getenv("DUMP")) + "/gdart_shown_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, sh); writePpm(std::string(getenv("DUMP")) + "/gdart_mine_" + std::to_string(n) + ".ppm", r.shownWidth, r.shownHeight, mine); }
                }
            }
            else { rs.resize(size_t(r.width) * r.height * 3); std::vector<int> idx = pix::draw(r, n); for (size_t p = 0; p < idx.size(); ++p) { const int c = idx[p]; const pix::Color col = c < 0 ? pix::Color{255, 0, 255} : r.palette[size_t(c)]; rs[p * 3] = col.r; rs[p * 3 + 1] = col.g; rs[p * 3 + 2] = col.b; } }
            psnrRas += psnrRgb(ref, rs);
            if (!dump.empty()) { dumpsR.push_back(rn); dumpsT.push_back(tn); }
        }
        std::printf("%s\td%d_c%d_s%d_sh%d_a%d\t%d\t%dx%d\t%.0f\t%.2f\t%.2f\t%.0f\t%.2f\n", "gdart", o.detail, o.colors, o.simplify, int(o.shapes), o.aim, F, rasterW, rasterH, objSum / std::max(1, nOk), psnrSum / std::max(1, nOk), psnrRas / std::max(1, nOk), ms, psnrMin);
    }
    if (!dump.empty()) for (size_t i = 0; i < dumpsR.size(); ++i) { writePpm(dump + "/t" + std::to_string(i) + ".ppm", NW, NH, dumpsT[i]); writePpm(dump + "/r" + std::to_string(i) + ".ppm", NW, NH, dumpsR[i]); }
    (void)psnrMin;
    return 0;
}
