#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "dispatch.hpp"
#include <fstream>
#include <iostream>
using namespace gdx;
int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    int frames = argc > 2 ? atoi(argv[2]) : 22; int chunk = argc > 3 ? atoi(argv[3]) : 3000; double speed = argc > 4 ? atof(argv[4]) : 1.0;
    int budget = argc > 5 ? atoi(argv[5]) : 1000;
    GifPlan plan = planFrames(g, frames, speed, 0.03);
    std::printf("frames=%d vuelta=%.2fs chunk=%d\n", plan.count(), plan.total, chunk);
    std::vector<int> ml; if (const char* e = getenv("METHODS")) { for (const char* c = e; *c;) { ml.push_back(atoi(c) - 1); while (*c && *c != ',') ++c; if (*c) ++c; } } else for (int i = 0; i < 29; ++i) ml.push_back(i);
    for (int mi : ml) {
        GifExportParams p; p.baseGroup = 100; p.eo.longSide = 600; p.trigX = -30; p.lag.enable = true; p.lag.chunkObjects = chunk; LagInfo li; p.lagOut = &li;
        BuiltAnim A = buildForTest(g, plan, mi, budget, p, 192);
        GifExportParams p0 = p; p0.lag.enable = false; p0.lagOut = nullptr;
        BuiltAnim A0; A0.objects = 0;
        long tot = 0, mn = 1L<<40, mx = 0; for (long o : li.partObjects) { tot += o; mn = std::min(mn, o); mx = std::max(mx, o); }
        std::vector<float> xs, ys; lag::parseXY(A.chain, xs, ys); long far = 0; for (float x : xs) if (x > 15000.f) ++far;
        std::printf("m%-2d TOTAL=%zu LEJOS=%ld CERCA=%ld | partes=%2d (%ld..%ld, suma %ld) fijas=%d | MAX-CERCA %d partes (%ld obj) %s %s\n", mi + 1, xs.size(), far, long(xs.size()) - far, li.chunks, li.active ? mn : 0, li.active ? mx : 0, tot, li.fixedParts, li.maxNearParts, li.maxNearObjects, li.active ? "" : li.note.c_str(), A.err.c_str());
    }
}
