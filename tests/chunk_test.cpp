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
    for (auto [nfr, speed] : std::vector<std::pair<int, double>>{{32, 1.0}, {32, 3.0}, {22, 9.0}, {14, 9.0}}) for (int mi : {2, 17, 20}) {   // 22 y 14 frames a 0,03 s: bucles de 0,66 s y 0,42 s (antes el anti-lag se descartaba en silencio por debajo de ~1 s)
        GifPlan plan = planFrames(g, nfr, speed, 0.03);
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
            // bucle corto (>= 0,6 s): el metodo plano 3 (cada frame se ve una sola vez) SIEMPRE tiene que repartirse en las partes pedidas, sin partes fijas.
            // (por debajo de ~0,5 s una parte de media vuelta ya ocupa casi todo el bucle con su entrada y su salida: ahi no hay donde alejarla y se avisa)
            if (mi == 2 && chunk <= 8000 && plan.total >= 0.6 && (!li.active || li.fixedParts != 0)) { std::printf("   FALLO: metodo 3 con bucle de %.2f s no se reparte (%s, %d fijas)\n", plan.total, li.note.c_str(), li.fixedParts); ++fails; }
            // ninguna parte se pasa mas de un 25 % del limite salvo que sea un solo frame
            if (li.active && mi == 2 && mx > chunk * 5 / 4 + 1) { std::printf("   FALLO: una parte de %ld objetos con limite %d\n", mx, chunk); ++fails; }
            if (li.active && chunk == 8000 && mi == 2 && speed == 1.0 && li.chunks != 4) { std::cout << "FALLO: 8000 objetos deberian dar 4 partes\n"; ++fails; }
        }
    }
    std::cout << (fails ? "HAY FALLOS\n" : "TODO OK\n");
    return fails ? 1 : 0;
}
