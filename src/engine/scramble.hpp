#pragma once
// DESORDENAR / REORDENAR un GIF ya colocado (boton "Desorden" del editor).
//
// Todos los objetos del GIF se reparten AL AZAR en `count` (10) partes. Cada parte lleva un grupo nuevo (first + j) y se desplaza un vector (dx_j, dy_j)
// lejos de la imagen. Debajo del GIF van `count` Move triggers (uno por parte, con "Touch trigger" activado) que mueven la parte (-dx_j, -dy_j) y la dejan
// justo donde estaba: cuando el cubo toca los diez, el GIF vuelve a estar completo y en su sitio. Los Move son relativos, asi que se suman sin pisar
// a los del anti-lag (que mueven los grupos C(k)): cada objeto acaba en  posicion del frame + desplazamiento del anti-lag (si lo hay) + 0.
//
// Este archivo solo trabaja con las cadenas de objetos de GD ("1,3092,2,x,3,y,57,g1.g2;"): no depende de Geode (se prueba en tests/scramble_test.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace gdx::scr {

struct Plan {
    int first = 0;                    // primer grupo de las partes (parte j = first + j)
    int count = 10;
    std::vector<double> dx, dy;       // desplazamiento con que se coloca cada parte
};

// Vectores de desorden: cada parte sale por la izquierda o la derecha de la imagen (nunca encima) y hacia arriba (y >= 0: no se sale por debajo del suelo).
inline Plan makePlan(int firstGroup, double imgW, double imgH, unsigned seed, int count = 10) {
    Plan p; p.first = firstGroup; p.count = count;
    std::mt19937 rng(seed);
    auto uni = [&](double a, double b) { return a + (b - a) * (double(rng() % 100001) / 100000.0); };
    const double w = std::max(imgW, 30.0), h = std::max(imgH, 30.0);
    for (int j = 0; j < count; ++j) {
        const double sx = (j % 2 == 0) ? 1.0 : -1.0;
        p.dx.push_back(std::round(sx * (w + 200.0 + uni(0.0, 2.0 * w + 600.0))));
        p.dy.push_back(std::round(uni(0.0, 1.5 * h + 300.0)));
    }
    return p;
}

namespace detail {
inline std::vector<std::string> split(std::string const& s, char c) {
    std::vector<std::string> v; size_t pos = 0;
    while (true) {
        size_t e = s.find(c, pos);
        if (e == std::string::npos) { v.push_back(s.substr(pos)); break; }
        v.push_back(s.substr(pos, e - pos)); pos = e + 1;
    }
    return v;
}
inline std::string num(double v) {
    char b[48]; int n = std::snprintf(b, sizeof b, "%.3f", v);
    while (n > 0 && b[n - 1] == '0') --n;
    if (n > 0 && b[n - 1] == '.') --n;
    std::string r(b, size_t(n));
    return (r.empty() || r == "-" || r == "-0") ? "0" : r;
}
// "a.b.c" -> {a,b,c}
inline std::vector<int> groupsFrom(std::string const& s) { std::vector<int> g; for (auto& t : split(s, '.')) if (!t.empty()) g.push_back(std::atoi(t.c_str())); return g; }
inline std::string groupsTo(std::vector<int> const& g) { std::string r; for (size_t i = 0; i < g.size(); ++i) { if (i) r += '.'; r += std::to_string(g[i]); } return r; }
}

// Mueve un objeto a su parte `part` (restore = false: lo desordena; true: lo devuelve a su sitio y le quita el grupo de la parte).
// `obj` es la cadena de GD de un objeto (con o sin ';' final). Devuelve la cadena nueva (con ';') o "" si no se puede (p. ej. ya lleva 10 grupos).
inline std::string shiftObject(std::string const& obj, int part, Plan const& pl, bool restore) {
    if (part < 0 || part >= pl.count) return "";
    std::string body = obj;
    while (!body.empty() && (body.back() == ';' || body.back() == '\n' || body.back() == '\r')) body.pop_back();
    auto t = detail::split(body, ',');
    if (t.size() < 2 || t.size() % 2 != 0) return "";
    int posX = -1, posY = -1, grp = -1;
    for (size_t i = 0; i + 1 < t.size(); i += 2) {
        if (t[i] == "2") posX = int(i + 1);
        else if (t[i] == "3") posY = int(i + 1);
        else if (t[i] == "57") grp = int(i + 1);
    }
    if (posX < 0 || posY < 0) return "";
    const double sgn = restore ? -1.0 : 1.0;
    t[size_t(posX)] = detail::num(std::atof(t[size_t(posX)].c_str()) + sgn * pl.dx[size_t(part)]);
    t[size_t(posY)] = detail::num(std::atof(t[size_t(posY)].c_str()) + sgn * pl.dy[size_t(part)]);
    const int g = pl.first + part;
    if (!restore) {
        if (grp >= 0) {
            auto gs = detail::groupsFrom(t[size_t(grp)]);
            if (gs.size() >= 10) return "";                                 // GD no admite mas de 10 grupos por objeto
            gs.push_back(g); t[size_t(grp)] = detail::groupsTo(gs);
        } else { t.push_back("57"); t.push_back(std::to_string(g)); }
    } else if (grp >= 0) {
        auto gs = detail::groupsFrom(t[size_t(grp)]);
        gs.erase(std::remove(gs.begin(), gs.end(), g), gs.end());
        if (gs.empty()) { t.erase(t.begin() + grp - 1, t.begin() + grp + 1); } else t[size_t(grp)] = detail::groupsTo(gs);
    }
    std::string out;
    for (size_t i = 0; i < t.size(); ++i) { if (i) out += ','; out += t[i]; }
    out += ';';
    return out;
}

// Parte (0..count-1) a la que pertenece un objeto desordenado (por su grupo), o -1.
inline int partOf(std::vector<int> const& groups, Plan const& pl) {
    for (int g : groups) if (g >= pl.first && g < pl.first + pl.count) return g - pl.first;
    return -1;
}

// Los `count` Move triggers con "Touch trigger" (clave 11) que devuelven cada parte a su sitio al instante (duracion 0). Van en una fila debajo del GIF,
// pegados (30 u): el cubo los toca todos de una pasada.  cx = centro de la fila; y = altura.
inline std::string touchMoves(Plan const& pl, double cx, double y, int moveObjectId = 901) {
    std::string out;
    for (int j = 0; j < pl.count; ++j) {
        const double x = cx + (double(j) - 0.5 * double(pl.count - 1)) * 30.0;
        out += "1," + std::to_string(moveObjectId) + ",2," + detail::num(x) + ",3," + detail::num(y) + ",36,1";
        out += ",28," + detail::num(-pl.dx[size_t(j)]) + ",29," + detail::num(-pl.dy[size_t(j)]);
        out += ",10,0,51," + std::to_string(pl.first + j) + ",11,1;";
    }
    return out;
}

// true si la cadena es uno de los Move touch de touchMoves (para borrarlos al restaurar el GIF en el editor)
inline bool isTouchMoveOf(std::string const& obj, Plan const& pl, int moveObjectId = 901) {
    auto t = detail::split(obj, ',');
    bool isMove = false, touch = false; int target = -1;
    for (size_t i = 0; i + 1 < t.size(); i += 2) {
        if (t[i] == "1") isMove = std::atoi(t[i + 1].c_str()) == moveObjectId;
        else if (t[i] == "11") touch = t[i + 1] == "1";
        else if (t[i] == "51") target = std::atoi(t[i + 1].c_str());
    }
    return isMove && touch && target >= pl.first && target < pl.first + pl.count;
}

} // namespace gdx::scr
