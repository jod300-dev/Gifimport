// El ajuste "Anti-lag: objetos por parte" (lag-chunk-objects) se respeta: ~32000 objetos con 8000 por parte -> 4 partes de ~8000 (frames enteros),
// y bajar / subir el valor cambia el numero de partes. Metodos plano 3, capas 18 y LSA 21, con bucles de 3,2 s y de 1,1 s (GIF mas rapido).
//   g++ -O2 -std=c++23 -pthread -Iinclude -Isrc/engine -Itests tests/chunk_test.cpp -o chunk_test && ./chunk_test tests/rich.gif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "dispatch.hpp"
#include <fstream>
#include <iostream>
using namespace gdx;
int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    if (!g.ok()) { std::cout << "FALLO: GIF no valido\n"; return 1; }
    int fails = 0;
    for (double speed : {1.0, 3.0}) for (int mi : {2, 17, 20}) {
        GifPlan plan = planFrames(g, 32, speed, 0.03);
        int last = 0;
        for (int chunk : {25000, 15000, 10000, 8000, 5000, 2000}) {
            GifExportParams p; p.baseGroup = 100; p.eo.longSide = 600; p.trigX = -30; p.lag.enable = true; p.lag.chunkObjects = chunk; LagInfo li; p.lagOut = &li;
            BuiltAnim A = buildForTest(g, plan, mi, 1000, p, 192);
            long total = 0, mn = 1L << 40, mx = 0; for (long o : li.partObjects) { total += o; mn = std::min(mn, o); mx = std::max(mx, o); }
            const int expect = std::max(1, int(std::lround(double(total) / chunk)));
            const bool okN = li.active ? (li.chunks >= expect - 1 && li.chunks <= expect + 1 && li.chunks >= last) : (total == 0);
            std::printf("vuelta %.1f s metodo %d chunk %5d -> %2d partes de %ld..%ld objetos (%s)%s\n", plan.total, mi + 1, chunk, li.chunks, li.active ? mn : 0, mx, li.active ? "activo" : li.note.c_str(), okN || !li.active ? "" : "  <-- FALLO");
            if (li.active && !okN) ++fails;
            if (li.active) last = li.chunks;
            if (li.active && chunk == 8000 && mi == 2 && speed == 1.0 && li.chunks != 4) { std::cout << "FALLO: 8000 objetos deberian dar 4 partes\n"; ++fails; }
        }
    }
    std::cout << (fails ? "HAY FALLOS\n" : "TODO OK\n");
    return fails ? 1 : 0;
}
