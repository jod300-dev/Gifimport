// Comprueba la base del boton "Zona": con el anti-lag (partes lejanas, anti-kick incluido) la posicion de cada objeto MENOS el desplazamiento de su
// parte (el que guarda el manifiesto: primer grupo + 3 k, partOffX / partOffY) es EXACTAMENTE la posicion que tendria sin anti-lag.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "dispatch.hpp"
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
using namespace gdx;

struct Obj { int id = 0; double x = 0, y = 0; std::vector<int> groups; };
static std::vector<Obj> parse(std::string const& chain) {
    std::vector<Obj> out; size_t pos = 0;
    while (pos < chain.size()) {
        size_t e = chain.find(';', pos); if (e == std::string::npos) e = chain.size();
        std::string line = chain.substr(pos, e - pos); pos = e + 1;
        if (line.empty()) continue;
        Obj o; std::vector<std::string> t; std::stringstream ss(line); std::string f; while (std::getline(ss, f, ',')) t.push_back(f);
        for (size_t i = 0; i + 1 < t.size(); i += 2) {
            const int k = std::atoi(t[i].c_str());
            if (k == 1) o.id = std::atoi(t[i + 1].c_str());
            else if (k == 2) o.x = std::atof(t[i + 1].c_str());
            else if (k == 3) o.y = std::atof(t[i + 1].c_str());
            else if (k == 57) { std::stringstream gs(t[i + 1]); std::string g; while (std::getline(gs, g, '.')) o.groups.push_back(std::atoi(g.c_str())); }
        }
        out.push_back(std::move(o));
    }
    return out;
}
static bool isTrigger(int id) { return id == 899 || id == 901 || id == 1007 || id == 1049 || id == 1268 || id == 1346 || id == 1347 || id == 1520 || id == 2067; }

int main(int argc, char** argv) {
    std::ifstream f(argv[1], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    GifData g = decodeGif(b.data(), b.size());
    GifPlan plan = planFrames(g, 22, 1.0, 0.03);
    int fails = 0;
    for (int kick = 0; kick < 2; ++kick) for (int mi : {2, 17, 20}) {
        GifExportParams p; p.baseGroup = 100; p.eo.longSide = 600; p.trigX = -30; p.lag.enable = true; p.lag.chunkObjects = 3000; p.kick.on = kick == 1; LagInfo li; p.lagOut = &li;
        BuiltAnim A = buildForTest(g, plan, mi, 1000, p, 192);
        GifExportParams p0 = p; p0.lag.enable = false; p0.kick.on = false; p0.lagOut = nullptr;
        BuiltAnim A0 = buildForTest(g, plan, mi, 1000, p0, 192);
        auto o1 = parse(A.chain), o0 = parse(A0.chain);
        std::vector<Obj> s1, s0; for (auto& o : o1) if (!isTrigger(o.id)) s1.push_back(o); for (auto& o : o0) if (!isTrigger(o.id)) s0.push_back(o);
        if (s1.size() != s0.size()) { std::printf("FALLO m%d kick=%d: %zu objetos con anti-lag y %zu sin\n", mi + 1, kick, s1.size(), s0.size()); ++fails; continue; }
        size_t bad = 0, far = 0;
        for (size_t i = 0; i < s1.size(); ++i) {
            double x = s1[i].x, y = s1[i].y;
            for (int gg : s1[i].groups) if (li.active && gg >= li.firstGroup && gg < li.firstGroup + 3 * li.chunks && (gg - li.firstGroup) % 3 == 0) {
                const size_t k = size_t((gg - li.firstGroup) / 3); x -= li.partOffX[k]; y -= li.partOffY[k]; if (li.partOffX[k] != 0 || li.partOffY[k] != 0) ++far;
            }
            if (std::fabs(x - s0[i].x) > 0.51 || std::fabs(y - s0[i].y) > 0.51) ++bad;
        }
        {   // todos los objetos del GIF deben llevar algun grupo del rango [baseGroup, baseGroup + grupos - 1] (asi los encuentra el boton)
            int hi = p.baseGroup; for (auto& o : s1) for (int gg : o.groups) hi = std::max(hi, gg);
            size_t noGroup = 0; for (auto& o : s1) { bool in = false; for (int gg : o.groups) if (gg >= p.baseGroup) in = true; if (!in) ++noGroup; }
            if (noGroup) { std::printf("FALLO m%d kick=%d: %zu objetos sin grupo del GIF\n", mi + 1, kick, noGroup); ++fails; }
            if (li.active && hi != li.firstGroup + 3 * li.chunks - 1 && hi < li.firstGroup) { std::printf("FALLO m%d: grupo maximo %d\n", mi + 1, hi); ++fails; }
        }
        std::printf("m%-2d kick=%d: %zu objetos, %d partes (%zu objetos lejos): posiciones recuperadas mal = %zu %s\n", mi + 1, kick, s1.size(), li.chunks, far, bad, bad ? "FALLO" : "OK");
        if (bad) ++fails;
    }
    std::printf(fails ? "HAY FALLOS\n" : "TODO OK\n");
    return fails ? 1 : 0;
}
