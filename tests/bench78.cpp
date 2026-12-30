// Banco de los metodos 7 (Geometrize) y 8 (Hibrido): PSNR, HERVOR (cambio en pixeles que en el GIF no cambian), reuso de objetos y tiempo.
// Usa las MISMAS opciones que la ventana del mod (makeOptions) y el mismo camino (convertFrames).
// g++ -O2 -std=c++20 -pthread -I<src>/src/engine -I<src>/include bench78.cpp -o bench78
// ./bench78 <gif> <metodo 7|8> <objetos/frame> [frames] [hilos] [dirSalida]
// Variables: QUALITY=0..3 RASTER=384 STABLE=1 FIXED=1 ORIENT=x SEED=n RAWPSNR=1
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "gifanim.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
using namespace gdx;

static void writePpm(const std::string& p, const Image& im) {
    std::ofstream f(p, std::ios::binary); f << "P6\n" << im.w << " " << im.h << "\n255\n";
    for (size_t k = 0; k < size_t(im.w) * im.h; ++k) { bool a = im.rgba[k * 4 + 3] > 0; f.put(char(a ? im.rgba[k * 4] : 255)); f.put(char(a ? im.rgba[k * 4 + 1] : 0)); f.put(char(a ? im.rgba[k * 4 + 2] : 255)); }
}

static bool sameShape(const Shape& a, const Shape& b) {
    return std::abs(a.cx - b.cx) < 0.02f && std::abs(a.cy - b.cy) < 0.02f && std::abs(a.w - b.w) < 0.02f && std::abs(a.h - b.h) < 0.02f && std::abs(a.rot - b.rot) < 0.05f
        && a.r == b.r && a.g == b.g && a.b == b.b;
}

int main(int argc, char** argv) {
    if (argc < 4) { std::cerr << "uso: bench78 gif metodo objetos [frames] [hilos] [dir]\n"; return 2; }
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    if (!g.ok()) { std::cerr << "gif invalido: " << g.error << "\n"; return 1; }
    const int uiMethod = atoi(argv[2]), budget = atoi(argv[3]);
    const Method method = uiMethod == 7 ? Method::Geometrize : Method::Hybrid;
    const int nfr = argc > 4 ? atoi(argv[4]) : 300, threads = argc > 5 ? atoi(argv[5]) : 1;
    const std::string dir = argc > 6 ? argv[6] : "";
    GifPlan plan = planFrames(g, nfr, 1.0, 0.03);
    const int N = plan.count();
    // ---- opciones = GifPopup::makeOptions con los ajustes por defecto del mod ----
    Options o; o.budget = std::max(1, budget);
    o.maxRaster = getenv("RASTER") ? atoi(getenv("RASTER")) : 384;
    o.quality = getenv("QUALITY") ? atoi(getenv("QUALITY")) : 0;          // "Rapido" por defecto
    o.stable78 = !getenv("STABLE") || atoi(getenv("STABLE")) != 0;
    if (o.stable78) o.orient = getenv("ORIENT") ? float(atof(getenv("ORIENT"))) : stab::kOrient;
    o.fixedBackground = o.stable78 && (!getenv("FIXED") || atoi(getenv("FIXED")) != 0);
    o.maxChannels = 0; o.mainChannels = false; o.colorChannels = false; o.lightSpecialChannels = true;
    o.seed = getenv("SEED") ? uint32_t(atoi(getenv("SEED"))) : 1337;
    const int budgetApplied = o.budget;
    const double t0 = nowMs();
    std::vector<Result> res = convertFrames(g, plan, method, o, nullptr, threads);
    const double ms = nowMs() - t0;
    // ---- metricas ----
    int RW = 0, RH = 0; for (auto& r : res) { RW = std::max(RW, r.rasterW); RH = std::max(RH, r.rasterH); }
    std::vector<Image> renders; std::vector<Image> targets; std::vector<size_t> counts; std::vector<char> ok;
    size_t fixedCount = 0; bool usedFixed = false;
    for (int i = 0; i < N; ++i) {
        const Result& r = res[size_t(i)];
        std::vector<Shape> all;
        if (r.fixed) { usedFixed = true; fixedCount = std::max(fixedCount, r.fixed->size()); for (auto s : *r.fixed) { s.z = 0; all.push_back(s); } }
        for (auto s : r.shapes) { s.z = int16_t(all.size() + 1); all.push_back(s); }
        renders.push_back(renderShapes(all, RW, RH));
        targets.push_back(resizeArea(g.frames[size_t(plan.idx[size_t(i)])], RW, RH));
        counts.push_back(r.shapes.size() + (r.fixed ? r.fixed->size() : 0));
        ok.push_back(!r.shapes.empty() || (r.fixed && !r.fixed->empty()));   // frame valido si tiene objetos propios o capa fija
    }
    double psnrSum = 0, psnrMin = 1e9; int psnrMinI = 0; int nOk = 0;
    for (int i = 0; i < N; ++i) { if (!ok[size_t(i)]) continue; const double p = computePsnr(targets[size_t(i)], renders[size_t(i)], 1); psnrSum += p; ++nOk; if (p < psnrMin) { psnrMin = p; psnrMinI = i; } }
    // reparto del error: pixeles que en algun frame difieren del frame 0 (moviles) frente al resto (quietos)
    std::vector<uint8_t> moving(size_t(RW) * RH, 0);
    for (int i = 1; i < N; ++i) for (size_t k = 0; k < moving.size(); ++k) { const uint8_t* a = &targets[0].rgba[k * 4]; const uint8_t* bb = &targets[size_t(i)].rgba[k * 4]; if (std::abs(int(a[0]) - bb[0]) > 16 || std::abs(int(a[1]) - bb[1]) > 16 || std::abs(int(a[2]) - bb[2]) > 16) moving[k] = 1; }
    double es = 0, em = 0, ns = 0, nm = 0;
    for (int i = 0; i < N; ++i) { if (!ok[size_t(i)]) continue; for (size_t k = 0; k < moving.size(); ++k) { const uint8_t* t = &targets[size_t(i)].rgba[k * 4]; const uint8_t* r = &renders[size_t(i)].rgba[k * 4]; double d = (double(t[0]) - r[0]) * (t[0] - r[0]) + (double(t[1]) - r[1]) * (t[1] - r[1]) + (double(t[2]) - r[2]) * (t[2] - r[2]); if (moving[k]) { em += d; ++nm; } else { es += d; ++ns; } } }
    const double rmseS = std::sqrt(es / std::max(1.0, 3.0 * ns)), rmseM = std::sqrt(em / std::max(1.0, 3.0 * nm)); double movFrac = 0; for (uint8_t v : moving) movFrac += v; movFrac /= double(moving.size());
    // hervor: en pixeles donde el GIF no cambia entre frames consecutivos, cuanto cambia el render
    double boilSum = 0, boilFracSum = 0, staticFracSum = 0, excess = 0, gifNoise = 0; int pairs = 0;
    for (int i = 0; i < N; ++i) {
        const int j = (i + 1) % N; if (!ok[size_t(i)] || !ok[size_t(j)]) continue;
        double diff = 0, exP = 0, gnP = 0; size_t nStatic = 0, changed = 0;
        for (size_t k = 0; k < size_t(RW) * RH; ++k) {
            const uint8_t* a = &targets[size_t(i)].rgba[k * 4]; const uint8_t* bb = &targets[size_t(j)].rgba[k * 4];
            const double tg = (std::abs(int(a[0]) - bb[0]) + std::abs(int(a[1]) - bb[1]) + std::abs(int(a[2]) - bb[2])) / 3.0;
            if (tg > 12) continue;
            ++nStatic; gnP += tg;
            const uint8_t* ra = &renders[size_t(i)].rgba[k * 4]; const uint8_t* rb = &renders[size_t(j)].rgba[k * 4];
            double d = (std::abs(int(ra[0]) - rb[0]) + std::abs(int(ra[1]) - rb[1]) + std::abs(int(ra[2]) - rb[2])) / 3.0;
            diff += d; if (d > 8) ++changed; exP += std::max(0.0, d - tg);
        }
        if (!nStatic) continue;
        boilSum += diff / nStatic; excess += exP / nStatic; gifNoise += gnP / nStatic; boilFracSum += double(changed) / nStatic; staticFracSum += double(nStatic) / (RW * RH); ++pairs;
    }
    const double pairsD = std::max(1, pairs); const double boilPairs = std::max(1.0, pairsD);
    // reuso: objetos del frame i que aparecen identicos en el frame i+1
    double reuse = 0; int rp = 0;
    for (int i = 0; i < N; ++i) {
        const int j = (i + 1) % N; const auto& A = res[size_t(i)].shapes; const auto& B = res[size_t(j)].shapes; if (A.empty()) continue;
        size_t same = 0; for (const auto& s : A) { bool found = false; for (const auto& t : B) if (sameShape(s, t)) { found = true; break; } same += found; }
        reuse += double(same) / A.size(); ++rp;
    }
    reuse /= std::max(1, rp);
    size_t sumObj = 0, minObj = 1e9, maxObj = 0; for (size_t c : counts) { sumObj += c; minObj = std::min(minObj, c); maxObj = std::max(maxObj, c); }
    const bool rawpsnr = getenv("RAWPSNR") && atoi(getenv("RAWPSNR")) != 0;
    // PSNR contra una referencia LIMPIA (CLEAN=gif sin ruido): mide si el resultado reproduce el grano/tramado o la imagen real
    double psnrClean = 0, psnrGifOnClean = 0; int nClean = 0;
    if (getenv("CLEAN")) {
        std::ifstream cf(getenv("CLEAN"), std::ios::binary); std::vector<uint8_t> cb((std::istreambuf_iterator<char>(cf)), {});
        GifData cg = decodeGif(cb.data(), cb.size());
        if (!cg.frames.empty()) for (int i = 0; i < N && i < ok.size(); ++i) {
            if (!ok[size_t(i)]) continue;
            const Image ref = resizeArea(cg.frames[size_t(i) % cg.frames.size()], RW, RH);
            if (!dir.empty() && (getenv("DUMPALL") || i % std::max(1, N / 6) == 0 || i == N - 1)) writePpm(dir + "/c" + std::to_string(i) + ".ppm", ref);
            psnrClean += computePsnr(ref, renders[size_t(i)], 1); psnrGifOnClean += computePsnr(ref, targets[size_t(i)], 1); ++nClean;
        }
    }
    char cleanBuf[160] = "";
    if (nClean) std::snprintf(cleanBuf, sizeof cleanBuf, "\tPSNRclean=%.2f\t(GIFvsCLEAN=%.2f)", psnrClean / nClean, psnrGifOnClean / nClean);
    std::printf("%s\tm%d\tobj=%d\tframes=%d\tfixed=%s(%zu)\traster=%dx%d\tavgObj=%.0f\t[min %zu max %zu]\tPSNRavg=%.2f\tPSNRmin=%.2f(f%d)\tRMSEstatic=%.2f\tRMSEmoving=%.2f\tMOVING=%.2f\tGIFNOISE=%.2f\tBOIL=%.3f\tBOILx=%.3f\tBOILfrac=%.3f\tSTATIC=%.2f\tREUSE=%.3f\tTIME=%.0fms (%.0f ms/frame)%s\n",
        argv[1], uiMethod, budgetApplied, N, usedFixed ? "yes" : "no", fixedCount, RW, RH, double(sumObj) / std::max<size_t>(1, size_t(N)), minObj, maxObj,
        nOk ? psnrSum / nOk : 0, nOk ? psnrMin : 0, psnrMinI, rmseS, rmseM, movFrac, gifNoise / boilPairs, boilSum / pairsD, excess / boilPairs, boilFracSum / pairsD, staticFracSum / pairsD, reuse, ms, ms / std::max(1, N), cleanBuf);
    const bool dumpAll = getenv("DUMPALL") && atoi(getenv("DUMPALL")) != 0;   // DUMPALL=1: vuelca todos los frames (para animaciones)
    if (!dir.empty()) for (int i = 0; i < N; ++i) { if (dumpAll || i % std::max(1, N / 6) == 0 || i == N - 1) { writePpm(dir + "/t" + std::to_string(i) + ".ppm", targets[size_t(i)]); writePpm(dir + "/r" + std::to_string(i) + ".ppm", renders[size_t(i)]); } }
    if (getenv("VERBOSE")) { std::fprintf(stderr, "PSNR por frame:"); for (int i = 0; i < N; ++i) if (ok[size_t(i)]) std::fprintf(stderr, " %.1f", computePsnr(targets[size_t(i)], renders[size_t(i)], 1)); std::fprintf(stderr, "\n"); }
    if (getenv("VERBOSE")) { std::fprintf(stderr, "objetos por frame:"); for (int i = 0; i < N; ++i) std::fprintf(stderr, " %zu", res[size_t(i)].shapes.size()); std::fprintf(stderr, "\n"); }
    (void)rawpsnr;
    return 0;
}
