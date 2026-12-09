#pragma once
// Datos del ULTIMO GIF colocado, que guardan GifPopup (al colocar) y ScramblePopup (al desordenar) y que usan los botones del editor "Partes", "Zona" y
// "Desorden" para encontrar los objetos del GIF y saber donde estan "de verdad" en la imagen aunque esten repartidos en partes del anti-lag a mucha
// distancia o desordenados.
//   - grupos del GIF [lo, hi]            : todos los objetos del GIF (frames, capas, partes, fijos) llevan alguno
//   - anti-lag: parte k = grupo first + 3 k, colocada con el desplazamiento (offX[k], offY[k])
//   - desorden: parte j = grupo sFirst + j, desplazada (sOffX[j], sOffY[j]) hasta que se tocan los Move
#include <Geode/Geode.hpp>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace gifman {

inline std::vector<double> parseList(std::string const& s) {
    std::vector<double> v;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t e = s.find(',', pos);
        if (e == std::string::npos) e = s.size();
        if (e > pos) v.push_back(std::atof(s.substr(pos, e - pos).c_str()));
        pos = e + 1;
    }
    return v;
}
inline std::string joinList(std::vector<double> const& v) {
    std::string o;
    for (size_t i = 0; i < v.size(); ++i) { if (i) o += ','; o += std::to_string(v[i]); }
    return o;
}

// grupos del objeto (escrito con "requires", igual que GifPopup::maxUsedGroup, para compilar aunque los bindings cambien m_groups)
inline std::vector<int> groupsOf(GameObject* obj) {
    std::vector<int> out;
    auto scan = [&](auto* o) {
        if constexpr (requires { o->m_groups; o->m_groupCount; }) {
            auto* arr = o->m_groups;
            if (arr) {
                int cnt = std::min(int(o->m_groupCount), 10);
                for (int i = 0; i < cnt; ++i) {
                    int v;
                    if constexpr (requires { (*arr)[0]; }) v = int((*arr)[size_t(i)]);
                    else v = int(arr[i]);
                    out.push_back(v);
                }
            }
        }
    };
    scan(obj);
    return out;
}

struct Manifest {
    int lo = 0, hi = -1;                              // grupos del GIF (hi < lo = no hay GIF)
    int first = 0, count = 0;                         // anti-lag
    std::vector<double> offX, offY;
    int sFirst = 0, sCount = 0;                       // desorden (sCount 0 = ordenado)
    std::vector<double> sOffX, sOffY;

    static Manifest load() {
        auto* m = Mod::get();
        Manifest r;
        r.lo = m->getSavedValue<int>("zone-group-lo", 0);
        r.hi = m->getSavedValue<int>("zone-group-hi", -1);
        r.first = m->getSavedValue<int>("parts-first-group", 0);
        r.count = m->getSavedValue<int>("parts-count", 0);
        r.offX = parseList(m->getSavedValue<std::string>("zone-off-x", ""));
        r.offY = parseList(m->getSavedValue<std::string>("zone-off-y", ""));
        if (r.count > int(std::min(r.offX.size(), r.offY.size()))) r.count = int(std::min(r.offX.size(), r.offY.size()));
        r.sFirst = m->getSavedValue<int>("scramble-first-group", 0);
        r.sCount = m->getSavedValue<int>("scramble-count", 0);
        r.sOffX = parseList(m->getSavedValue<std::string>("scramble-off-x", ""));
        r.sOffY = parseList(m->getSavedValue<std::string>("scramble-off-y", ""));
        if (r.sCount > int(std::min(r.sOffX.size(), r.sOffY.size()))) r.sCount = int(std::min(r.sOffX.size(), r.sOffY.size()));
        return r;
    }
    static void saveScramble(int first, std::vector<double> const& dx, std::vector<double> const& dy) {
        auto* m = Mod::get();
        m->setSavedValue<int>("scramble-first-group", first);
        m->setSavedValue<int>("scramble-count", int(std::min(dx.size(), dy.size())));
        m->setSavedValue<std::string>("scramble-off-x", joinList(dx));
        m->setSavedValue<std::string>("scramble-off-y", joinList(dy));
    }
    static void clearScramble() { saveScramble(0, {}, {}); }

    bool hasGif() const { return hi >= lo; }
    bool scrambled() const { return sCount > 0; }

    // objeto del ultimo GIF (no trigger) y su posicion en la IMAGEN (sin el desplazamiento del anti-lag ni el del desorden); false si no es del GIF
    bool canon(GameObject* obj, double& x, double& y) const {
        if (!obj || !hasGif()) return false;
        if (typeinfo_cast<EffectGameObject*>(obj)) return false;          // ignora los triggers
        bool mine = false; int part = -1, sPart = -1;
        for (int g : groupsOf(obj)) {
            if (g >= lo && g <= hi) mine = true;
            if (count > 0 && g >= first && g < first + 3 * count && (g - first) % 3 == 0) part = (g - first) / 3;   // el grupo C(k) lo llevan todos los objetos de la parte k
            if (sCount > 0 && g >= sFirst && g < sFirst + sCount) sPart = g - sFirst;
        }
        if (!mine) return false;
        const CCPoint pos = obj->getPosition();
        x = pos.x; y = pos.y;
        if (part >= 0 && size_t(part) < offX.size() && size_t(part) < offY.size()) { x -= offX[size_t(part)]; y -= offY[size_t(part)]; }
        if (sPart >= 0 && size_t(sPart) < sOffX.size() && size_t(sPart) < sOffY.size()) { x -= sOffX[size_t(sPart)]; y -= sOffY[size_t(sPart)]; }
        return true;
    }
};

} // namespace gifman
