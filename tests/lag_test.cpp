// Prueba del ANTI-LAG por partes y del ANTI-KICK en TODOS los metodos (planos 1-17, planos con canales, 18 capas, 19 arbol, 20-29 LSA):
//   1. con anti-lag apagado la cadena es la de siempre (lo comprueba tests/dump_all + la linea base; aqui se mira que no haya Move ni grupos de mas);
//   2. con anti-lag: el simulador de GD dibuja LO MISMO en cada frame de 4 vueltas (PSNR medio igual), tambien con lag de 50 ms al reves y orden aleatorio;
//   3. hay menos objetos cerca de la camara; los Move son pares exactos (sin deriva: mismas posiciones al empezar la vuelta 2 y la 4);
//   4. grupos de las partes sin pisar los de la animacion, y la estructura de triggers (filas, triggers antes que objetos) sigue valida;
//   5. anti-kick: la celda de 100x100 u mas llena medida sobre la CADENA FINAL (de forma independiente) queda por debajo del limite pedido.
//   g++ -O2 -std=c++23 -pthread -Iinclude -Isrc/engine -Itests tests/lag_test.cpp -o lag_test && ./lag_test tests/long.gif [objetos/frame] [frames]
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "dispatch.hpp"
#include "chain_checks.hpp"
#include <fstream>
#include <iostream>
#include <unordered_map>
using namespace gdx;

static std::string buildAny(const GifData& g, const GifPlan& plan, int mi, int budget, const GifExportParams& p, int& groups, std::string& err) {
    if (mi == -1) {                                              // planos con colores en canales (paleta comun)
        Options o; o.maxRaster = 192; o.quality = 0; o.lightSpecialChannels = true; o.maxChannels = 0; o.budget = budget;
        auto res = convertFrames(g, plan, Method(2), o, nullptr, 2);
        auto pal = quantizeFrames(res, 48);
        groups = gifGroupCount(plan.count());
        return buildGifStringCh(res, plan, p, pal, &err);
    }
    BuiltAnim b = buildForTest(g, plan, mi, budget, p, 192); groups = b.groups; err = b.err; return b.chain;
}
static long maxCellOf(const std::string& chain) {
    std::vector<float> xs, ys; lag::parseXY(chain, xs, ys);
    std::unordered_map<unsigned long long, int> c;
    for (size_t i = 0; i < xs.size(); ++i) ++c[(static_cast<unsigned long long>(lag::secIdx(xs[i])) << 32) | static_cast<unsigned>(lag::secIdx(ys[i]))];
    long mx = 0; for (auto& kv : c) mx = std::max<long>(mx, kv.second);
    return mx;
}
static size_t countSub(const std::string& s, const std::string& sub) { size_t c = 0, p = 0; while ((p = s.find(sub, p)) != std::string::npos) { ++c; p += sub.size(); } return c; }

int main(int argc, char** argv) {
    if (argc < 2) { std::puts("uso: lag_test gif [objetos/frame] [frames]"); return 2; }
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    if (!g.ok()) { std::cout << "FALLO: GIF no valido\n"; return 1; }
    const int budget = argc > 2 ? atoi(argv[2]) : 150, nfr = argc > 3 ? atoi(argv[3]) : 30;
    GifPlan plan = planFrames(g, nfr, getenv("SPEED") ? atof(getenv("SPEED")) : 1.0, 0.03);   // SPEED=8: bucle corto (el anti-lag antes se descartaba por debajo de ~1 s)
    const int N = plan.count(); const double T = plan.total;
    std::vector<double> t0(size_t(N), 0.0); for (int i = 1; i < N; ++i) t0[size_t(i)] = t0[size_t(i - 1)] + plan.delay[size_t(i - 1)];
    const int W = 96, H = 96; const double ppu = 0.16;
    std::printf("GIF %dx%d, %d frames, vuelta de %.2f s\n", g.w, g.h, N, T);
    int fails = 0, applied = 0;
    for (int useToggle = 0; useToggle < 2; ++useToggle)
    for (int mi : {2, -1, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28}) {
        if (useToggle && mi != 2 && mi != 18 && mi != 21) continue;                   // Toggle: una muestra de cada familia
        char tag[48]; std::snprintf(tag, sizeof tag, "%s metodo %s%d", useToggle ? "[Toggle]" : "[Alpha] ", mi == -1 ? "3+canales " : "", mi + 1);
        GifExportParams p0; p0.baseGroup = 100; p0.eo.longSide = 600; p0.trigX = -30; p0.useToggle = useToggle != 0;
        GifExportParams p1 = p0; p1.lag.enable = true; p1.lag.leadSeconds = 0.3; p1.lag.chunkObjects = std::max(200, budget * 3); LagInfo li; p1.lagOut = &li;
        if (getenv("SPREAD")) { p1.lag.spread = true; p1.lag.farStep = atof(getenv("SPREAD")); }     // cada parte a distinta distancia
        int g0 = 0, g1 = 0; std::string e0, e1;
        const std::string c0 = buildAny(g, plan, mi, budget, p0, g0, e0), c1 = buildAny(g, plan, mi, budget, p1, g1, e1);
        if (c0.empty() || c1.empty()) { std::cout << tag << ": cadena vacia (" << e0 << " | " << e1 << ") - se salta\n"; continue; }
        bool ok = true;
        if (countSub(c0, "1,901,") != 0) { std::cout << tag << ": FALLO hay Move sin anti-lag\n"; ok = false; }
        if (!li.active) { std::printf("%s: anti-lag no aplicado (%s) - cadena igual que sin anti-lag: %s\n", tag, li.note.c_str(), c0 == c1 ? "si" : "NO"); if (c0 != c1) { ok = false; } if (!ok) ++fails; continue; }
        ++applied;
        if (countSub(c1, "1,901,") != size_t(li.moveTriggers)) { std::cout << tag << ": FALLO Move en la cadena " << countSub(c1, "1,901,") << " != informados " << li.moveTriggers << "\n"; ok = false; }
        // extraGroups = 3 por parte (+1: el grupo "fijo" de los items sin grupo, que usa el boton Zona)
        if (li.firstGroup != 100 + g1 || (li.extraGroups != 3 * li.chunks && li.extraGroups != 3 * li.chunks + 1)) { std::cout << tag << ": FALLO grupos de las partes (primero " << li.firstGroup << ", esperado " << 100 + g1 << ")\n"; ok = false; }
        if (triggerOverlaps(c1) != 0) { std::cout << tag << ": FALLO triggers solapados\n"; ok = false; }
        if (!triggersBeforeObjects(c1)) { std::cout << tag << ": FALLO triggers despues de los objetos\n"; ok = false; }
        { int mxg = 0; for (auto& kv : parse(c1)) if (kv.count(57)) { std::stringstream gs(kv.at(57)); std::string x; while (std::getline(gs, x, '.')) mxg = std::max(mxg, std::stoi(x)); } if (mxg > li.firstGroup + li.extraGroups - 1) { std::cout << tag << ": FALLO grupo fuera de rango\n"; ok = false; } }

        for (int variant = 0; variant < 3; ++variant) {
            sim::Opt so; if (variant >= 1) { so.randomTies = true; so.seed = 7; } if (variant == 2) { so.tick = 0.05; so.reverseTick = true; }
            double avg[2] = {0, 0}, mn[2] = {1e9, 1e9}; long maxNear[2] = {0, 0}; int cnt = 0; double drift = 0; long moves = 0, maxMoved = 0;
            for (int lag = 0; lag < 2; ++lag) {
                sim::Sim Sm; Sm.init(lag ? c1 : c0); std::mt19937 rng(so.seed); std::vector<double> snap[2];
                for (int rep = 0; rep < 4; ++rep) for (int i = 0; i < N; ++i) {
                    const double t = rep * T + t0[size_t(i)];
                    Sm.run(t + 0.04, so, rng);                                            // 40 ms despues del inicio del frame (los pasos y su segunda ejecucion ya corrieron)
                    if (i == 0 && (rep == 1 || rep == 3)) for (auto& ob : Sm.objs) snap[rep == 1 ? 0 : 1].push_back(ob.x + 1e6 * ob.y);
                    long nr, na; Sm.nearCounts(0, 330.0, nr, na); if (rep >= 1) maxNear[lag] = std::max(maxNear[lag], nr);
                    if (rep >= 1 && i % 2 == 0) {
                        Image r = Sm.render(0, 0, ppu, W, H, so, rng);
                        Image tg = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
                        const double ps = computePsnr(tg, r, 1);
                        if (rep == 3) { avg[lag] += ps; mn[lag] = std::min(mn[lag], ps); if (lag == 0) ++cnt; }
                    }
                }
                if (lag == 1) { moves = Sm.movesTotal; maxMoved = Sm.maxMovedInRound; for (size_t k = 0; k < snap[0].size() && k < snap[1].size(); ++k) drift = std::max(drift, std::abs(snap[0][k] - snap[1][k])); }
            }
            const double dpsnr = std::abs(avg[0] - avg[1]) / std::max(1, cnt);
            std::printf("%s v%d: PSNR sin %.1f con %.1f | cerca de camara max %ld -> %ld | partes %d, Move/4 vueltas %ld (max %ld objs/tick), deriva %.3f\n", tag, variant, avg[0] / cnt, avg[1] / cnt, maxNear[0], maxNear[1], li.chunks, moves, maxMoved, drift);
            if (dpsnr > 0.3 || drift > 1e-6) { std::cout << "   FALLO (dPSNR " << dpsnr << ", deriva " << drift << ")\n"; ok = false; }
            // bucle corto (< 1,6 s): las capas que se acumulan siguen cerca casi todo el bucle; las partes se hacen igual, solo se exige que no empeore
            // metodo 19 (arbol de deltas): cada capa sigue visible hasta el final de su rama, asi que al final del bucle se ven TODAS a la vez y no hay
            // nada que alejar en ese instante: solo se exige que no empeore. En los demas metodos tiene que bajar.
            if (variant == 0 && ((mi == 18 || T < 1.6) ? maxNear[1] > maxNear[0] : maxNear[1] >= maxNear[0])) { std::cout << "   FALLO no baja el numero de objetos cerca de la camara\n"; ok = false; }
        }
        if (!ok) ++fails;
    }
    // ---- anti-kick (metodo plano 3 con muchos objetos por frame apilados en el origen)
    for (int mi : {2, -1, 17, 18, 21}) for (int useLag : {0, 1}) {
        char tag[64]; std::snprintf(tag, sizeof tag, "[anti-kick%s] metodo %s%d", useLag ? "+lag" : "", mi == -1 ? "3+canales " : "", mi + 1);
        const int kb = 600;
        GifExportParams p0; p0.baseGroup = 100; p0.eo.longSide = 600; p0.trigX = -30;
        GifExportParams p1 = p0; p1.kick.on = true; p1.kick.safeCell = 400; p1.lag.enable = useLag; p1.lag.leadSeconds = 0.3; LagInfo li; p1.lagOut = &li;
        int g0, g1; std::string e0, e1;
        const std::string c0 = buildAny(g, plan, mi, kb, p0, g0, e0), c1 = buildAny(g, plan, mi, kb, p1, g1, e1);
        if (c0.empty() || c1.empty()) { std::cout << tag << ": cadena vacia (" << e1 << ")\n"; continue; }
        const long m0 = maxCellOf(c0), m1 = maxCellOf(c1);
        const bool okMax = li.kickOk ? (m1 <= p1.kick.safeCell + 16 && std::labs(m1 - li.kickMaxCell) <= 40) : (m1 <= m0);
        std::printf("%s: celda max sin %ld | con %ld (estimada %ld, limite GD %d, exigido %d, partes de %d obj, %d partes) %s%s\n", tag, m0, m1, li.kickMaxCell, li.kickLimit, li.kickSafe, li.kickChunkObjects, li.chunks,
                    li.kickOk ? "OK" : "no llega al limite: ", li.kickOk ? "" : li.kickNote.c_str());
        // la animacion no cambia: el simulador ve cada frame en su instante
        sim::Opt so; sim::Sim S0, S1; S0.init(c0); S1.init(c1); std::mt19937 r0(1), r1(1); double d = 0; int cnt = 0;
        for (int i = 0; i < N; i += 3) { const double t = t0[size_t(i)] + 0.04; S0.run(t, so, r0); S1.run(t, so, r1); d += std::abs(computePsnr(resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H), S0.render(0, 0, ppu, W, H, so, r0), 1) - computePsnr(resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H), S1.render(0, 0, ppu, W, H, so, r1), 1)); ++cnt; }
        if (!okMax || d / cnt > 0.3 || m1 > m0) { std::cout << "   FALLO (okMax " << okMax << ", dPSNR " << d / cnt << ")\n"; ++fails; }
    }
    if (applied == 0) { std::cout << "FALLO: el anti-lag no se aplico en ningun metodo\n"; return 1; }
    std::cout << (fails ? "HAY FALLOS\n" : "TODO OK\n");
    return fails ? 1 : 0;
}
