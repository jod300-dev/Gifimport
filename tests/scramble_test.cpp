// Prueba del boton "Desorden": se desordena la cadena de un GIF (con anti-lag y con anti-kick), se simulan los 10 Move touch (en el simulador cuentan como
// triggers de inicio) y cada objeto tiene que acabar EXACTAMENTE donde acaba sin desordenar. Antes de tocarlos, el GIF tiene que estar de verdad desordenado.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "dispatch.hpp"
#include "scramble.hpp"
#include "gdsim.hpp"
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
using namespace gdx;

static bool isTrig(std::map<int, std::string> const& kv) {   // triggers: los que llevan la clave 36 (activo) o 51 / 62 en el formato del mod
    auto it = kv.find(1); if (it == kv.end()) return false;
    const int id = std::atoi(it->second.c_str());
    return id == 899 || id == 901 || id == 1007 || id == 1049 || id == 1268;
}

int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    GifPlan plan = planFrames(g, 22, 1.0, 0.03);
    int fails = 0;
    for (int kick = 0; kick < 2; ++kick) for (int mi : {2, 17, 20}) {
        GifExportParams p; p.baseGroup = 100; p.eo.longSide = 600; p.trigX = -30; p.lag.enable = true; p.lag.chunkObjects = 3000; p.kick.on = kick == 1; LagInfo li; p.lagOut = &li;
        BuiltAnim A = buildForTest(g, plan, mi, 1000, p, 192);
        const std::string& chain = A.chain;
        // ---- desordenar los objetos (no triggers) en cadena
        std::vector<std::string> lines; { size_t pos = 0; while (pos < chain.size()) { size_t e = chain.find(';', pos); if (e == std::string::npos) e = chain.size(); if (e > pos) lines.push_back(chain.substr(pos, e - pos) + ";"); pos = e + 1; } }
        std::string movesForSim;
        double minX = 1e18, maxX = -1e18, minY = 1e18, maxY = -1e18; int maxG = 0;
        for (auto& l : lines) {
            std::map<int, std::string> kv; { auto t = scr::detail::split(l.substr(0, l.size() - 1), ','); for (size_t i = 0; i + 1 < t.size(); i += 2) kv[std::atoi(t[i].c_str())] = t[i + 1]; }
            if (kv.count(57)) for (int gg : scr::detail::groupsFrom(kv[57])) maxG = std::max(maxG, gg);
            if (!isTrig(kv) && kv.count(2)) { const double x = std::atof(kv[2].c_str()), y = std::atof(kv[3].c_str()); minX = std::min(minX, x); maxX = std::max(maxX, x); minY = std::min(minY, y); maxY = std::max(maxY, y); }
        }
        scr::Plan sp = scr::makePlan(maxG + 1, maxX - minX, maxY - minY, 12345u);
        std::mt19937 rng(99);
        std::string scrambled, shapesOnly; size_t nShapes = 0, nFail = 0; std::vector<int> partCount(10, 0);
        for (auto& l : lines) {
            std::map<int, std::string> kv; { auto t = scr::detail::split(l.substr(0, l.size() - 1), ','); for (size_t i = 0; i + 1 < t.size(); i += 2) kv[std::atoi(t[i].c_str())] = t[i + 1]; }
            if (isTrig(kv)) { scrambled += l; continue; }
            const int part = int(rng() % 10);
            std::string t = scr::shiftObject(l, part, sp, false);
            if (t.empty()) { ++nFail; scrambled += l; continue; }
            // la inversa tiene que devolver el objeto identico (salvo el formato del numero)
            std::string back = scr::shiftObject(t, part, sp, true);
            auto k1 = sim::parse(back), k0 = sim::parse(l);
            if (back.empty() || k1.empty() || k0.empty() || std::abs(k1[0].x - k0[0].x) > 0.01 || std::abs(k1[0].y - k0[0].y) > 0.01 || k1[0].groups != k0[0].groups) { std::printf("FALLO: la inversa no devuelve el objeto: %s\n", l.c_str()); ++fails; }
            scrambled += t; ++nShapes; ++partCount[size_t(part)];
        }
        std::string movesStr = scr::touchMoves(sp, (minX + maxX) / 2, minY - 120);
        // el simulador no tiene "touch": cada Move touch se convierte en un Move por Spawn (clave 62 + grupo propio) y se lanza desde un Spawn de arranque
        {
            const std::string touch = ",11,1;"; std::string o; size_t pos = 0; int j = 0;
            while (true) { size_t e = movesStr.find(touch, pos); if (e == std::string::npos) break;
                o += movesStr.substr(pos, e - pos) + ",62,1,57," + std::to_string(8000 + j) + ";";
                o += "1,1268,2,-30,3," + std::to_string(3000 + 30 * j) + ",36,1,51," + std::to_string(8000 + j) + ";";
                pos = e + touch.size(); ++j; }
            if (j != 10) { std::printf("FALLO: %d Move touch en vez de 10\n", j); ++fails; }
            if (movesStr.find(",11,1;") == std::string::npos) { std::printf("FALLO: faltan los Move touch\n"); ++fails; }
            movesForSim = o;
        }
        {   // los 10 Move touch se reconocen (para borrarlos al restaurar) y ningun otro objeto se confunde con ellos
            size_t nTouch = 0, nOther = 0; std::stringstream ms(movesStr); std::string item;
            while (std::getline(ms, item, ';')) if (!item.empty()) { if (scr::isTouchMoveOf(item, sp)) ++nTouch; }
            for (auto& l : lines) if (scr::isTouchMoveOf(l.substr(0, l.size() - 1), sp)) ++nOther;
            if (nTouch != 10 || nOther != 0) { std::printf("FALLO: isTouchMoveOf reconoce %zu de 10 y %zu ajenos\n", nTouch, nOther); ++fails; }
        }
        // ---- simulacion: la cadena original vs. desordenada + los 10 Move (el simulador los trata como triggers de inicio: equivale a haber tocado)
        auto simulate = [&](std::string const& c, std::vector<std::pair<double, double>>& out) {
            sim::Sim Sm; Sm.init(c);  sim::Opt so; std::mt19937 r(1);
            const double T = plan.total;
            for (double t : {0.04, 0.3 * T, 0.7 * T + 0.04, T + 0.2, 2 * T + 0.5}) { Sm.run(t, so, r); for (auto& ob : Sm.objs) if (ob.id == 3092) out.push_back({ob.x, ob.y}); }
        };
        std::vector<std::pair<double, double>> a, bsc, cNoTouch;
        simulate(chain, a);
        simulate(scrambled + movesForSim, bsc);
        // antes de tocar: el GIF NO esta en su sitio (los Move touch no se ejecutan): quitamos la clave 11 para que se vea como "sin tocar"? el simulador no distingue,
        // asi que se comprueba sobre la cadena sin los Move: tiene que estar desordenado
        simulate(scrambled, cNoTouch);
        size_t diffRestored = 0, diffScrambled = 0; const size_t n = std::min(a.size(), bsc.size());
        for (size_t i = 0; i < a.size() && i < bsc.size(); ++i) if (std::abs(a[i].first - bsc[i].first) > 0.51 || std::abs(a[i].second - bsc[i].second) > 0.51) ++diffRestored;
        for (size_t i = 0; i < a.size() && i < cNoTouch.size(); ++i) if (std::abs(a[i].first - cNoTouch[i].first) > 0.51 || std::abs(a[i].second - cNoTouch[i].second) > 0.51) ++diffScrambled;
        int minPart = *std::min_element(partCount.begin(), partCount.end()), maxPart = *std::max_element(partCount.begin(), partCount.end());
        std::printf("m%-2d kick=%d: %zu objetos desordenados en 10 partes (%d..%d objetos), %zu sin poder | tras los Move touch: posiciones distintas a las originales = %zu / %zu | sin tocar: desordenadas = %zu %s\n",
            mi + 1, kick, nShapes, minPart, maxPart, nFail, diffRestored, n, diffScrambled, (diffRestored == 0 && diffScrambled > n / 2 && nFail == 0) ? "OK" : "FALLO");
        if (!(diffRestored == 0 && diffScrambled > n / 2 && nFail == 0)) ++fails;
    }
    std::printf(fails ? "HAY FALLOS\n" : "TODO OK\n");
    return fails ? 1 : 0;
}
