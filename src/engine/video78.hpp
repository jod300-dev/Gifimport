// ============================================================================
//  gdx :: VIDEO 7/8  --  los metodos 7 y 8 optimizan TODOS los frames a la vez (sin dependencias de Geode).
//
//  Modelo: una sola lista de rectangulos (posibles giros) en orden de pintor. Cada uno tiene su color y el CONJUNTO de imagenes
//  en las que se ve (todas, una, o un grupo de frames parecidos). Un objeto que sirve para varios frames se paga una sola vez.
//    1. Los frames casi identicos se unen en una sola "imagen" (un bucle que se repite cuesta la mitad).
//    2. Voraz: cada objeto nuevo se pone encima, donde mas error quita sumando todas las imagenes de su conjunto. La ganancia
//       de un candidato sale de sumas prefijas por filas: O(filas x imagenes), con el color optimo en forma cerrada.
//    3. Reajuste: cada objeto (no solo el ultimo) vuelve a moverse, cambiar de tamano, giro, color y conjunto contando lo que
//       de verdad se ve de el. Los que menos aportan se quitan y se vuelven a colocar donde hace mas falta.
//    4. Sale como LsaAnim (capas = conjuntos): mismo exportador, anti-lag y anti-kick que los metodos 20-29.
//  Metodo 7: rectangulos en cualquier angulo. Metodo 8: prefiere rectangulos rectos (en GD se dibujan exactos) y solo gira
//  si el giro gana bastante.
//  Las ideas de "un objeto en varios frames" y "reajustar formas" tambien las usa GDArt (MIT); este codigo es propio.
// ============================================================================
#pragma once
#include <algorithm>
#include <atomic>
#include <bitset>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#include "deltatree.hpp"

namespace gdx {
namespace v78 {

constexpr int kMaxPics = 64;
using Set = std::bitset<kMaxPics>;
constexpr double kPi = 3.14159265358979323846;

struct Effort { int cand, climb, rounds; };
inline Effort effortOf(int q) {
    static const Effort e[4] = {{40, 80, 4}, {64, 110, 6}, {112, 140, 8}, {192, 180, 12}};
    return e[std::clamp(q, 0, 3)];
}

struct Box { float cx, cy, w, h, rot; };                      // en pixeles del raster; rot en grados (pantalla, y hacia abajo)
struct Item { Box g; uint8_t r = 0, gr = 0, b = 0; int set = 0; float value = 0; };

// ------------------------------------------------------------------------ filas que cubre un rectangulo girado ----
struct Spans {
    int y0 = 0, y1 = -1, minX = 0, maxX = 0;
    std::vector<int> a, b;                                    // por fila: [a, b)
    void build(const Box& g, int W, int H) {
        const double rad = g.rot * kPi / 180.0, c = std::cos(rad), s = std::sin(rad), hx = g.w * 0.5, hy = g.h * 0.5;
        const double ey = std::abs(hx * s) + std::abs(hy * c);
        y0 = std::max(0, int(std::ceil(g.cy - ey - 0.5 - 1e-4)));
        y1 = std::min(H - 1, int(std::floor(g.cy + ey - 0.5 + 1e-4)));
        minX = W; maxX = 0;
        const int n = std::max(0, y1 - y0 + 1);
        a.resize(size_t(n)); b.resize(size_t(n));
        const bool cz = std::abs(c) < 1e-6, sz = std::abs(s) < 1e-6;
        const double ic = cz ? 0 : 1.0 / c, is = sz ? 0 : 1.0 / s;
        for (int y = y0; y <= y1; ++y) {
            const double dy = y + 0.5 - g.cy;
            double lo = -1e9, hi = 1e9;
            if (!cz) { double p = (-hx - dy * s) * ic, q = (hx - dy * s) * ic; if (p > q) std::swap(p, q); lo = std::max(lo, p); hi = std::min(hi, q); }
            else if (std::abs(dy * s) > hx) { hi = -1e9; }
            if (!sz) { double p = (dy * c - hy) * is, q = (dy * c + hy) * is; if (p > q) std::swap(p, q); lo = std::max(lo, p); hi = std::min(hi, q); }
            else if (std::abs(dy * c) > hy) { hi = -1e9; }
            int xa = 0, xb = 0;
            if (hi > lo) {
                xa = std::max(0, int(std::ceil(g.cx + lo - 0.5 - 1e-4)));
                xb = std::min(W, int(std::ceil(g.cx + hi - 0.5 - 1e-4)));
                if (xb <= xa) xa = xb = 0;
            }
            a[size_t(y - y0)] = xa; b[size_t(y - y0)] = xb;
            if (xb > xa) { minX = std::min(minX, xa); maxX = std::max(maxX, xb); }
        }
    }
};

// Dentro del lienzo (en GD no se recorta): los rectos se recortan, los girados que se salen se rechazan.
inline bool confine(Box& g, int W, int H) {
    if (g.w < 1.f || g.h < 1.f) return false;
    const float m = std::fmod(std::abs(g.rot), 180.f);
    const double rad = g.rot * kPi / 180.0, c = std::abs(std::cos(rad)), s = std::abs(std::sin(rad));
    const double ex = g.w * 0.5 * c + g.h * 0.5 * s, ey = g.w * 0.5 * s + g.h * 0.5 * c;
    if (g.cx - ex >= -0.1 && g.cx + ex <= W + 0.1 && g.cy - ey >= -0.1 && g.cy + ey <= H + 0.1) return true;
    const bool straight = m < 0.01f || m > 179.99f || std::abs(m - 90.f) < 0.01f;
    if (!straight) return false;
    const double x0 = std::max(0.0, g.cx - ex), x1 = std::min<double>(W, g.cx + ex), y0 = std::max(0.0, g.cy - ey), y1 = std::min<double>(H, g.cy + ey);
    if (x1 - x0 < 1.0 || y1 - y0 < 1.0) return false;
    g.cx = float((x0 + x1) * 0.5); g.cy = float((y0 + y1) * 0.5);
    const bool swapped = std::abs(m - 90.f) < 0.01f;
    g.w = float(swapped ? y1 - y0 : x1 - x0); g.h = float(swapped ? x1 - x0 : y1 - y0);
    return true;
}

// ------------------------------------------------------------------------------------------------ hilos ----
class Pool {
public:
    explicit Pool(int n) : n_(std::max(1, n)) {
        for (int t = 1; t < n_; ++t) th_.emplace_back([this, t] { loop(t); });
    }
    ~Pool() {
        { std::lock_guard<std::mutex> l(m_); quit_ = true; ++gen_; }
        cv_.notify_all();
        for (auto& t : th_) t.join();
    }
    int size() const { return n_; }
    template <class F> void run(F&& f) {                      // f(hilo) en todos los hilos
        if (n_ == 1) { f(0); return; }
        { std::lock_guard<std::mutex> l(m_); fn_ = [](void* p, int t) { (*static_cast<std::remove_reference_t<F>*>(p))(t); }; arg_ = &f; left_ = n_ - 1; ++gen_; }
        cv_.notify_all();
        f(0);
        std::unique_lock<std::mutex> l(m_);
        done_.wait(l, [this] { return left_ == 0; });
    }
private:
    void loop(int t) {
        uint64_t seen = 0;
        for (;;) {
            void (*fn)(void*, int); void* arg;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return gen_ != seen; });
                seen = gen_;
                if (quit_) return;
                fn = fn_; arg = arg_;
            }
            fn(arg, t);
            { std::lock_guard<std::mutex> l(m_); if (--left_ == 0) done_.notify_one(); }
        }
    }
    int n_; std::vector<std::thread> th_; std::mutex m_; std::condition_variable cv_, done_;
    void (*fn_)(void*, int) = nullptr; void* arg_ = nullptr; uint64_t gen_ = 0; int left_ = 0; bool quit_ = false;
};

// --------------------------------------------------------------------------------------- familia de conjuntos ----
struct Family {
    int U = 0;
    std::vector<Set> sets;                       // 0..U-1 = cada imagen sola
    std::vector<std::array<int, 2>> kids;        // U..2U-2 = nodos del arbol (suma de dos anteriores)
    int full = 0;                                // indice del conjunto "todas"
};

inline Family makeFamily(const std::vector<Image>& pic) {
    Family F; const int U = int(pic.size()); F.U = U;
    std::unordered_map<Set, int> at;
    auto add = [&](const Set& s) { at.emplace(s, int(F.sets.size())); F.sets.push_back(s); };
    for (int u = 0; u < U; ++u) { Set s; s.set(size_t(u)); add(s); }
    const int W = pic[0].w, H = pic[0].h;
    // arbol de parecido (enlace medio)
    {
        std::vector<Image> low(static_cast<size_t>(U));
        int sw, sh; fitSize(W, H, 64, sw, sh);
        for (int u = 0; u < U; ++u) low[size_t(u)] = resizeArea(pic[size_t(u)], sw, sh);
        std::vector<double> D(size_t(U) * U, 0);
        for (int i = 0; i < U; ++i) for (int j = i + 1; j < U; ++j) {
            double n = 0;
            for (size_t p = 0; p < size_t(sw) * sh; ++p) n += lay::pixDiff(&low[size_t(i)].rgba[p * 4], &low[size_t(j)].rgba[p * 4], 128) > 24;
            D[size_t(i) * U + j] = D[size_t(j) * U + i] = n;
        }
        std::vector<int> node(static_cast<size_t>(U)), size(static_cast<size_t>(U), 1);
        std::vector<char> alive(static_cast<size_t>(U), 1);
        for (int i = 0; i < U; ++i) node[size_t(i)] = i;
        for (int step = 0; step + 1 < U; ++step) {
            int bi = -1, bj = -1; double bd = 1e300;
            for (int i = 0; i < U; ++i) if (alive[size_t(i)]) for (int j = i + 1; j < U; ++j) if (alive[size_t(j)] && D[size_t(i) * U + j] < bd) { bd = D[size_t(i) * U + j]; bi = i; bj = j; }
            F.kids.push_back({node[size_t(bi)], node[size_t(bj)]});
            node[size_t(bi)] = int(F.sets.size());
            add(F.sets[size_t(F.kids.back()[0])] | F.sets[size_t(F.kids.back()[1])]);
            for (int k = 0; k < U; ++k) if (alive[size_t(k)] && k != bi && k != bj) {
                const double d = (D[size_t(bi) * U + k] * size[size_t(bi)] + D[size_t(bj) * U + k] * size[size_t(bj)]) / (size[size_t(bi)] + size[size_t(bj)]);
                D[size_t(bi) * U + k] = D[size_t(k) * U + bi] = d;
            }
            size[size_t(bi)] += size[size_t(bj)]; alive[size_t(bj)] = 0;
        }
    }
    F.full = U == 1 ? 0 : int(F.sets.size()) - 1;
    return F;
}

// ------------------------------------------------------------------------------------------------- escena ----
// Tabla de sumas prefijas por filas, canales intercalados: [posicion][5][U] = {D, R, G, B, C}, todo ya por el peso de la imagen.
//   D = w * (error actual - |T|^2); R,G,B = w * T; C = w.  Ganancia de pintar un area con color optimo = D + |RGB|^2 / C.
struct Table {
    int x0 = 0, y0 = 0, w = 0, h = 0, U = 0;
    std::vector<float> v;
    void reset(int X0, int Y0, int W, int H, int u) { x0 = X0; y0 = Y0; w = W; h = H; U = u; v.assign(size_t(W + 1) * H * 5 * u, 0.f); }
    float* at(int x, int y) { return v.data() + (size_t(y - y0) * (w + 1) + size_t(x - x0)) * 5 * U; }
    const float* at(int x, int y) const { return v.data() + (size_t(y - y0) * (w + 1) + size_t(x - x0)) * 5 * U; }
};

struct Eval { double gain = -1e30; int set = 0; uint8_t r = 0, g = 0, b = 0; };

struct Work { std::vector<float> acc, node; Spans sp; };

inline void sumSpans(const Table& t, const Spans& sp, std::vector<float>& acc) {
    const int K = 5 * t.U;
    acc.assign(size_t(K), 0.f);
    float* __restrict o = acc.data();
    for (int y = sp.y0; y <= sp.y1; ++y) {
        const int xa = sp.a[size_t(y - sp.y0)], xb = sp.b[size_t(y - sp.y0)];
        if (xb <= xa) continue;
        const float* __restrict p = t.at(xa, y);
        const float* __restrict q = t.at(xb, y);
        for (int i = 0; i < K; ++i) o[i] += q[i] - p[i];
    }
}

inline uint8_t u8(double v) { return uint8_t(std::clamp(v + 0.5, 0.0, 255.0)); }

// Mejor conjunto y color para las sumas de `w.acc`. `setCost` penaliza conjuntos que aun no se usan (cuestan triggers).
inline Eval bestSet(const Family& F, Work& wk, const std::vector<float>& setCost) {
    const int U = F.U, nT = int(F.kids.size()), nS = int(F.sets.size());
    wk.node.resize(size_t(nS) * 5);
    float* nd = wk.node.data();
    const float* a = wk.acc.data();
    for (int u = 0; u < U; ++u) for (int c = 0; c < 5; ++c) nd[u * 5 + c] = a[c * U + u];
    for (int t = 0; t < nT; ++t) {
        const float *p = nd + F.kids[size_t(t)][0] * 5, *q = nd + F.kids[size_t(t)][1] * 5;
        float* o = nd + (U + t) * 5;
        for (int c = 0; c < 5; ++c) o[c] = p[c] + q[c];
    }
    Eval best; int bi = 0;
    for (int s = 0; s < nS; ++s) {
        const float* v = nd + s * 5;
        double g = v[0] - setCost[size_t(s)];
        if (v[4] > 0.25f) g += (double(v[1]) * v[1] + double(v[2]) * v[2] + double(v[3]) * v[3]) / v[4];
        if (g > best.gain) { best.gain = g; bi = s; }
    }
    const float* v = nd + bi * 5;
    best.set = bi;
    if (v[4] > 0.25f) { best.r = u8(v[1] / v[4]); best.g = u8(v[2] / v[4]); best.b = u8(v[3] / v[4]); }
    return best;
}

struct Scene {
    int W = 0, H = 0, U = 0, threads = 1;
    bool straightBias = false;                       // metodo 8
    const Family* F = nullptr;
    std::vector<std::vector<float>> T;               // [u] W*H*3
    std::vector<std::vector<float>> wgt;             // [u] W*H (0 = transparente)
    std::vector<float> n;                            // frames que muestra cada imagen
    std::vector<std::vector<uint8_t>> C;             // [u] W*H*3 lienzo
    std::vector<std::vector<uint8_t>> cov;           // [u] W*H cubierto
    Table tab;
    std::vector<float> setCost;
    std::vector<int> setUse;
    float newSetCost = 0;
    static constexpr int kTile = 8;
    int gx = 0, gy = 0;
    std::vector<float> tileErr;                      // [tesela * U]

    static constexpr float kHole = 3.f * 255 * 255;   // tapar un pixel transparente no tiene arreglo: pesa mucho
    static float errOf(const uint8_t* c, const float* t, bool covered, float w) {
        if (w <= 0.f) return covered ? kHole : 0.f;
        if (!covered) return w * 3.f * 128 * 128;
        const float a = c[0] - t[0], b = c[1] - t[1], d = c[2] - t[2];
        return w * (a * a + b * b + d * d);
    }
    // entrada D de la tabla para un pixel con lienzo c/covered
    static float dOf(const uint8_t* c, const float* t, bool covered, float w) {
        if (w <= 0.f) return covered ? 0.f : -kHole;                // transparente: taparlo por primera vez CUESTA
        const float e = errOf(c, t, covered, w);
        return e - w * (t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
    }
    float weightN(int u) const { return n[size_t(u)]; }

    void init() {
        C.assign(size_t(U), std::vector<uint8_t>(size_t(W) * H * 3, 0));
        cov.assign(size_t(U), std::vector<uint8_t>(size_t(W) * H, 0));
        tab.reset(0, 0, W, H, U);
        gx = (W + kTile - 1) / kTile; gy = (H + kTile - 1) / kTile;
        tileErr.assign(size_t(gx) * gy * U, 0.f);
        for (int u = 0; u < U; ++u) for (int y = 0; y < H; ++y) {
            float s[5] = {0, 0, 0, 0, 0};
            for (int x = 0; x <= W; ++x) {
                float* o = tab.at(x, y);
                for (int c = 0; c < 5; ++c) o[c * U + u] = s[c];
                if (x == W) break;
                const size_t p = size_t(y) * W + x;
                const float* t = &T[size_t(u)][p * 3]; const float w = wgt[size_t(u)][p], nu = n[size_t(u)];
                s[0] += nu * dOf(&C[size_t(u)][p * 3], t, false, w);
                for (int c = 0; c < 3; ++c) s[1 + c] += nu * w * t[c];
                s[4] += nu * w;
                tileErr[(size_t(y / kTile) * gx + x / kTile) * U + u] += nu * errOf(&C[size_t(u)][p * 3], t, false, w);
            }
        }
    }

    // pinta sobre el lienzo y actualiza la tabla y el error por teselas
    void paint(const Item& it, Spans& sp) {
        sp.build(it.g, W, H);
        const Set& s = F->sets[size_t(it.set)];
        const uint8_t col[3] = {it.r, it.gr, it.b};
        for (int u = 0; u < U; ++u) {
            if (!s.test(size_t(u))) continue;
            const float nu = n[size_t(u)];
            for (int y = sp.y0; y <= sp.y1; ++y) {
                const int xa = sp.a[size_t(y - sp.y0)], xb = sp.b[size_t(y - sp.y0)];
                if (xb <= xa) continue;
                float acc = 0;
                int x = xa;
                for (; x < xb; ++x) {
                    const size_t p = size_t(y) * W + x;
                    uint8_t* c = &C[size_t(u)][p * 3]; const float* t = &T[size_t(u)][p * 3]; const float w = wgt[size_t(u)][p];
                    const float e0 = errOf(c, t, cov[size_t(u)][p] != 0, w);
                    c[0] = col[0]; c[1] = col[1]; c[2] = col[2]; cov[size_t(u)][p] = 1;
                    const float e1 = errOf(c, t, true, w);
                    acc += nu * (e1 - e0);
                    tileErr[(size_t(y / kTile) * gx + x / kTile) * U + u] += nu * (e1 - e0);
                    tab.at(x + 1, y)[u] += acc;
                }
                if (acc != 0.f) for (; x < W; ++x) tab.at(x + 1, y)[u] += acc;
            }
        }
        if (setUse[size_t(it.set)]++ == 0) setCost[size_t(it.set)] = 0;
    }

    void repaintAll(const std::vector<Item>& items, Spans& sp) {
        std::fill(setUse.begin(), setUse.end(), 0);
        for (size_t s = 0; s < setCost.size(); ++s) setCost[s] = int(s) == F->full ? 0.f : newSetCost;
        init();
        for (const Item& it : items) paint(it, sp);
    }

    Eval eval(Box g, const Table& t, Work& wk) const {
        wk.sp.build(g, W, H);
        bool any = false;
        for (int y = wk.sp.y0; y <= wk.sp.y1 && !any; ++y) any = wk.sp.b[size_t(y - wk.sp.y0)] > wk.sp.a[size_t(y - wk.sp.y0)];
        if (!any) return Eval{};
        sumSpans(t, wk.sp, wk.acc);
        Eval e = bestSet(*F, wk, setCost);
        if (straightBias && std::abs(std::fmod(g.rot, 90.f)) > 0.01f) e.gain *= e.gain > 0 ? 0.85 : 1.18;
        return e;
    }
};

// Mueve un lado / la posicion / el giro. k elige el tipo, d el paso en pixeles.
inline Box mutate(const Box& g, int k, float d, float dr) {
    Box o = g;
    const double rad = g.rot * kPi / 180.0;
    const float c = float(std::cos(rad)), s = float(std::sin(rad));
    auto shift = [&](float lx, float ly) { o.cx += lx * c - ly * s; o.cy += lx * s + ly * c; };
    switch (k) {
        case 0: shift(d, 0); break;
        case 1: shift(-d, 0); break;
        case 2: shift(0, d); break;
        case 3: shift(0, -d); break;
        case 4: o.w += d; shift(d * 0.5f, 0); break;       // lado derecho hacia fuera
        case 5: o.w -= d; shift(-d * 0.5f, 0); break;      // lado derecho hacia dentro
        case 6: o.w += d; shift(-d * 0.5f, 0); break;
        case 7: o.w -= d; shift(d * 0.5f, 0); break;
        case 8: o.h += d; shift(0, d * 0.5f); break;
        case 9: o.h -= d; shift(0, -d * 0.5f); break;
        case 10: o.h += d; shift(0, -d * 0.5f); break;
        case 11: o.h -= d; shift(0, d * 0.5f); break;
        case 12: o.rot += dr; break;
        case 13: o.rot -= dr; break;
    }
    while (o.rot > 90.f) o.rot -= 180.f;
    while (o.rot <= -90.f) o.rot += 180.f;
    if (std::abs(o.rot) < 0.5f) o.rot = 0.f;
    return o;
}

// Subida de colina sobre la tabla `t`. Los candidatos deben quedar dentro de la caja [lx0,lx1]x[ly0,ly1] (la de la tabla).
inline void climb(const Scene& S, const Table& t, Box& g, Eval& best, int maxEval, Rng& rng, Work& wk, float lx0, float ly0, float lx1, float ly1) {
    int fail = 0, k = int(rng.next() % 14), scale = 0;
    static const float kScale[3] = {0.35f, 0.15f, 0.06f};
    for (int it = 0; it < maxEval; ++it) {
        const float base = std::max(g.w, g.h);
        const float d = std::max(scale == 2 ? 0.5f : 1.f, std::min(g.w, g.h) * kScale[scale] + (scale == 0 ? base * 0.08f : 0.f));
        const float dr = scale == 0 ? 20.f : scale == 1 ? 7.f : 2.5f;
        Box c = mutate(g, k, d, dr);
        bool ok = confine(c, S.W, S.H);
        if (ok) {
            const double rad = c.rot * kPi / 180.0, cs = std::abs(std::cos(rad)), sn = std::abs(std::sin(rad));
            const double ex = c.w * 0.5 * cs + c.h * 0.5 * sn, ey = c.w * 0.5 * sn + c.h * 0.5 * cs;
            ok = c.cx - ex >= lx0 - 0.1 && c.cx + ex <= lx1 + 0.1 && c.cy - ey >= ly0 - 0.1 && c.cy + ey <= ly1 + 0.1;
        }
        Eval e;
        if (ok) e = S.eval(c, t, wk);
        if (ok && e.gain > best.gain + 0.5) { g = c; best = e; fail = 0; continue; }      // repite la misma direccion
        k = (k + 1) % 14;
        if (++fail >= 14) { if (++scale > 2) break; fail = 0; }
    }
}

// ------------------------------------------------------------------------------------------------- voraz ----
inline void addShapes(Scene& S, std::vector<Item>& items, int target, const Effort& ef, uint32_t seed, float sizeStart, Progress* prog, float p0, float p1) {
    Pool pool(S.threads);
    std::vector<Work> wk(static_cast<size_t>(pool.size()));
    Spans sp;
    const int W = S.W, H = S.H, U = S.U, L = std::max(W, H);
    const int from = int(items.size()), todo = std::max(1, target - from);
    std::vector<float> cum(size_t(S.gx) * S.gy);
    struct Cand { Box g; Eval e; };
    std::vector<Cand> cand(static_cast<size_t>(ef.cand));
    int dry = 0;
    while (int(items.size()) < target && dry < 30) {
        if (isCancelled(prog)) return;
        const int done = int(items.size()) - from;
        float acc = 0;
        for (size_t t = 0; t < cum.size(); ++t) { float e = 0; for (int u = 0; u < U; ++u) e += S.tileErr[t * U + u]; acc += std::max(0.f, e); cum[t] = acc; }
        if (acc <= 1.f) break;
        const float frac = float(done) / float(todo);
        const float smax = std::max(5.f, float(L) * (sizeStart * (1 - frac) * (1 - frac) + 0.05f));
        const uint32_t step = seed + uint32_t(items.size()) * 2654435761u + uint32_t(dry) * 97u;
        auto propose = [&](int i, Work& w) {
            Rng rng(step ^ (uint32_t(i + 1) * 0x9E3779B9u));
            const float pick = rng.f() * acc;
            const size_t tile = std::min(cum.size() - 1, size_t(std::lower_bound(cum.begin(), cum.end(), pick) - cum.begin()));
            float te = 0; for (int u = 0; u < U; ++u) te += std::max(0.f, S.tileErr[tile * U + u]);
            float pu = rng.f() * te; int u = 0;
            for (; u < U - 1; ++u) { pu -= std::max(0.f, S.tileErr[tile * U + u]); if (pu <= 0) break; }
            int px = 0, py = 0; float be = -1;
            for (int tr = 0; tr < 5; ++tr) {
                const int x = std::min(W - 1, int(tile % S.gx) * Scene::kTile + int(rng.next() % Scene::kTile));
                const int y = std::min(H - 1, int(tile / S.gx) * Scene::kTile + int(rng.next() % Scene::kTile));
                const size_t p = size_t(y) * W + x;
                const float e = Scene::errOf(&S.C[size_t(u)][p * 3], &S.T[size_t(u)][p * 3], S.cov[size_t(u)][p] != 0, S.wgt[size_t(u)][p]);
                if (e > be) { be = e; px = x; py = y; }
            }
            Box g;
            if ((rng.next() & 3) == 0) {                                 // rectangulo exacto de la zona de color plano alrededor
                const float* t0 = &S.T[size_t(u)][(size_t(py) * W + px) * 3];
                const bool op = S.wgt[size_t(u)][size_t(py) * W + px] > 0;
                auto same = [&](int x, int y) { const size_t p = size_t(y) * W + x; const float* t = &S.T[size_t(u)][p * 3]; return (S.wgt[size_t(u)][p] > 0) == op && std::abs(t[0] - t0[0]) <= 10 && std::abs(t[1] - t0[1]) <= 10 && std::abs(t[2] - t0[2]) <= 10; };
                if (op) {
                    const int reach = 4 << (rng.next() % 7);
                    int x0 = px, x1 = px + 1, y0 = py, y1 = py + 1;
                    const bool tall = rng.next() & 1;
                    auto colOk = [&](int x) { for (int y = y0; y < y1; ++y) if (!same(x, y)) return false; return true; };
                    auto rowOk = [&](int y) { for (int x = x0; x < x1; ++x) if (!same(x, y)) return false; return true; };
                    for (int pass = 0; pass < 2; ++pass) {
                        if ((pass == 0) != tall) { while (x0 > 0 && px - x0 < reach && colOk(x0 - 1)) --x0; while (x1 < W && x1 - px < reach && colOk(x1)) ++x1; }
                        else { while (y0 > 0 && py - y0 < reach && rowOk(y0 - 1)) --y0; while (y1 < H && y1 - py < reach && rowOk(y1)) ++y1; }
                    }
                    g.cx = (x0 + x1) * 0.5f; g.cy = (y0 + y1) * 0.5f; g.w = float(x1 - x0); g.h = float(y1 - y0); g.rot = 0;
                    Cand c{g, S.eval(g, S.tab, w)};
                    cand[size_t(i)] = c;
                    return;
                }
            }
            const float size = std::exp(rng.f() * std::log(smax / 1.2f)) * 1.2f;
            const float asp = 0.15f + 0.85f * rng.f() * rng.f();
            g.w = std::max(1.f, size); g.h = std::max(1.f, size * asp);
            const int mode = int(rng.next() % 4);
            if (mode == 0) g.rot = 0;
            else if (mode == 1) { g.rot = 0; std::swap(g.w, g.h); }
            else {                                                       // a lo largo del contorno
                auto lum = [&](int x, int y) { const float* t = &S.T[size_t(u)][(size_t(std::clamp(y, 0, H - 1)) * W + std::clamp(x, 0, W - 1)) * 3]; return t[0] * 0.3f + t[1] * 0.55f + t[2] * 0.15f; };
                const float dx = lum(px + 1, py) - lum(px - 1, py), dy = lum(px, py + 1) - lum(px, py - 1);
                if (mode == 2 && std::abs(dx) + std::abs(dy) > 8.f) g.rot = float(std::atan2(dy, dx) * 180.0 / kPi) + 90.f;
                else g.rot = rng.f() * 180.f - 90.f;
                while (g.rot > 90.f) g.rot -= 180.f;
                while (g.rot <= -90.f) g.rot += 180.f;
            }
            g.cx = px + 0.5f + (rng.f() - 0.5f) * g.w * 0.6f;
            g.cy = py + 0.5f + (rng.f() - 0.5f) * g.h * 0.6f;
            Cand c{g, Eval{}};
            if (confine(c.g, W, H)) c.e = S.eval(c.g, S.tab, w);
            cand[size_t(i)] = c;
        };
        std::atomic<int> next{0};
        if (pool.size() > 1) pool.run([&](int t) { for (int i; (i = next.fetch_add(4)) < ef.cand;) for (int j = i; j < std::min(ef.cand, i + 4); ++j) propose(j, wk[size_t(t)]); });
        else for (int i = 0; i < ef.cand; ++i) propose(i, wk[0]);
        int bi = 0; for (int i = 1; i < ef.cand; ++i) if (cand[size_t(i)].e.gain > cand[size_t(bi)].e.gain) bi = i;
        Box g = cand[size_t(bi)].g; Eval best = cand[size_t(bi)].e;
        if (best.gain <= 0) { ++dry; continue; }
        Rng rng(step + 7u);
        climb(S, S.tab, g, best, ef.climb, rng, wk[0], 0, 0, float(W), float(H));
        if (best.gain < 30.0) { ++dry; continue; }                 // ya no hay nada que mejore de forma visible
        dry = 0;
        Item it; it.g = g; it.r = best.r; it.gr = best.g; it.b = best.b; it.set = best.set; it.value = float(best.gain);
        S.paint(it, sp);
        items.push_back(it);
        if ((done & 63) == 0) report(prog, p0 + (p1 - p0) * frac);
    }
}

// ------------------------------------------------------------------------------------------------ reajuste ----
// Recorre los objetos de abajo a arriba. Para cada uno: lienzo de lo que hay debajo + cuenta de lo que lo tapa.
inline void refine(Scene& S, std::vector<Item>& items, int maxEval, uint32_t seed, Progress* prog) {
    const int W = S.W, H = S.H, U = S.U;
    const size_t px = size_t(W) * H;
    Spans sp;
    std::vector<std::vector<uint16_t>> above(size_t(U), std::vector<uint16_t>(px, 0));
    auto count = [&](const Item& it, int delta) {
        sp.build(it.g, W, H);
        const Set& s = S.F->sets[size_t(it.set)];
        for (int u = 0; u < U; ++u) if (s.test(size_t(u)))
            for (int y = sp.y0; y <= sp.y1; ++y) for (int x = sp.a[size_t(y - sp.y0)]; x < sp.b[size_t(y - sp.y0)]; ++x) above[size_t(u)][size_t(y) * W + x] = uint16_t(above[size_t(u)][size_t(y) * W + x] + delta);
    };
    std::fill(S.setUse.begin(), S.setUse.end(), 0);
    for (const Item& it : items) { count(it, +1); ++S.setUse[size_t(it.set)]; }
    for (size_t s = 0; s < S.setCost.size(); ++s) S.setCost[s] = (S.setUse[s] || int(s) == S.F->full) ? 0.f : S.newSetCost;
    for (auto& c : S.C) std::fill(c.begin(), c.end(), uint8_t(0));
    for (auto& c : S.cov) std::fill(c.begin(), c.end(), uint8_t(0));
    Table loc; Work wk; Rng rng(seed);
    std::vector<Item> out; out.reserve(items.size());
    for (size_t k = 0; k < items.size(); ++k) {
        if ((k & 255) == 0 && isCancelled(prog)) return;
        Item it = items[k];
        count(it, -1);
        --S.setUse[size_t(it.set)];
        const bool background = k == 0 && it.g.w >= W - 0.5f && it.g.h >= H - 0.5f && it.g.rot == 0.f;
        // region de trabajo: la caja del objeto mas un margen
        const double rad = it.g.rot * kPi / 180.0, cs = std::abs(std::cos(rad)), sn = std::abs(std::sin(rad));
        const double ex = it.g.w * 0.5 * cs + it.g.h * 0.5 * sn, ey = it.g.w * 0.5 * sn + it.g.h * 0.5 * cs;
        const int m = background ? 0 : int(std::clamp(std::min(ex, ey) * 0.5, 3.0, 12.0));
        const int x0 = std::max(0, int(std::floor(it.g.cx - ex)) - m), x1 = std::min(W, int(std::ceil(it.g.cx + ex)) + m);
        const int y0 = std::max(0, int(std::floor(it.g.cy - ey)) - m), y1 = std::min(H, int(std::ceil(it.g.cy + ey)) + m);
        loc.reset(x0, y0, x1 - x0, y1 - y0, U);
        const int K = 5 * U;
        std::vector<float> run(static_cast<size_t>(K));
        for (int y = y0; y < y1; ++y) {
            std::fill(run.begin(), run.end(), 0.f);
            for (int x = x0; x < x1; ++x) {
                const size_t p = size_t(y) * W + x;
                for (int u = 0; u < U; ++u) {
                    if (above[size_t(u)][p]) continue;                  // tapado: el objeto no se ve aqui
                    const float w = S.wgt[size_t(u)][p], nu = S.n[size_t(u)];
                    const float* t = &S.T[size_t(u)][p * 3];
                    run[size_t(u)] += nu * Scene::dOf(&S.C[size_t(u)][p * 3], t, S.cov[size_t(u)][p] != 0, w);
                    run[size_t(U + u)] += nu * w * t[0]; run[size_t(2 * U + u)] += nu * w * t[1]; run[size_t(3 * U + u)] += nu * w * t[2];
                    run[size_t(4 * U + u)] += nu * w;
                }
                std::memcpy(loc.at(x + 1, y), run.data(), sizeof(float) * size_t(K));
            }
        }
        Box g = it.g;
        Eval best = S.eval(g, loc, wk);
        if (!background) {
            climb(S, loc, g, best, maxEval, rng, wk, float(x0), float(y0), float(x1), float(y1));
            if (std::abs(g.rot) > 0.f && std::abs(g.rot) < 12.f) {      // casi recto: si no pierde, mejor recto
                Box c = g; c.rot = 0;
                if (confine(c, W, H)) { const Eval e = S.eval(c, loc, wk); if (e.gain >= best.gain - 2.0) { g = c; best = e; } }
            }
        }
        if (best.gain <= 2.0 && !background) continue;                 // no aporta nada visible: fuera
        it.g = g; it.set = best.set; it.r = best.r; it.gr = best.g; it.b = best.b; it.value = background ? 1e30f : float(best.gain);
        if (S.setUse[size_t(it.set)]++ == 0) S.setCost[size_t(it.set)] = 0;
        // pintarlo en el lienzo de abajo
        sp.build(it.g, W, H);
        const Set& s = S.F->sets[size_t(it.set)];
        for (int u = 0; u < U; ++u) if (s.test(size_t(u)))
            for (int y = sp.y0; y <= sp.y1; ++y) for (int x = sp.a[size_t(y - sp.y0)]; x < sp.b[size_t(y - sp.y0)]; ++x) {
                const size_t p = size_t(y) * W + x;
                uint8_t* c = &S.C[size_t(u)][p * 3]; c[0] = it.r; c[1] = it.gr; c[2] = it.b; S.cov[size_t(u)][p] = 1;
            }
        out.push_back(it);
    }
    items.swap(out);
}

// Quita los `n` objetos que menos aportan (nunca el fondo).
inline void dropWeakest(std::vector<Item>& items, size_t n) {
    if (!n || items.size() <= n + 1) return;
    std::vector<float> v; v.reserve(items.size());
    for (auto& it : items) v.push_back(it.value);
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(n - 1), v.end());
    const float cut = v[n - 1];
    size_t dropped = 0;
    std::vector<Item> out; out.reserve(items.size() - n);
    for (auto& it : items) { if (dropped < n && it.value <= cut) { ++dropped; continue; } out.push_back(it); }
    items.swap(out);
}

// Un rectangulo recto cubre los mismos pixeles con los lados en medio de un pixel que en su borde, pero en GD (vectorial) no se ve
// igual: se ajustan al borde de los pixeles que cubre (mismo resultado calculado, cantos nitidos).
inline void snapStraight(std::vector<Item>& items, int W, int H) {
    Spans sp;
    for (Item& it : items) {
        const float m = std::abs(it.g.rot);
        if (m > 0.01f && std::abs(m - 90.f) > 0.01f) continue;
        sp.build(it.g, W, H);
        int y0 = -1, y1 = -1;
        for (int y = sp.y0; y <= sp.y1; ++y) if (sp.b[size_t(y - sp.y0)] > sp.a[size_t(y - sp.y0)]) { if (y0 < 0) y0 = y; y1 = y + 1; }
        if (y0 < 0) continue;
        it.g = Box{(sp.minX + sp.maxX) * 0.5f, (y0 + y1) * 0.5f, float(sp.maxX - sp.minX), float(y1 - y0), 0.f};
    }
}

// Altura = capa minima sobre todo lo anterior que se solape y coincida en algun frame (ese es el z-order que se exporta).
inline std::vector<int> heights(const std::vector<Item>& items, const Family& F, int W, int H) {
    const size_t n = items.size();
    std::vector<int> h(n, 0);
    const int cell = 8, gx = W / cell + 2, gy = H / cell + 2;
    std::vector<std::vector<uint32_t>> grid(size_t(gx) * gy);
    std::vector<uint32_t> seen(n, 0);
    std::vector<Shape> sh(n);
    for (size_t i = 0; i < n; ++i) { const Box& g = items[i].g; sh[i].cx = g.cx; sh[i].cy = g.cy; sh[i].w = g.w; sh[i].h = g.h; sh[i].rot = g.rot; }
    for (size_t i = 0; i < n; ++i) {
        double ex, ey; shapeExtents(sh[i], ex, ey);
        const int x0 = std::clamp(int((sh[i].cx - ex) / cell), 0, gx - 1), x1 = std::clamp(int((sh[i].cx + ex) / cell), 0, gx - 1);
        const int y0 = std::clamp(int((sh[i].cy - ey) / cell), 0, gy - 1), y1 = std::clamp(int((sh[i].cy + ey) / cell), 0, gy - 1);
        const Set& si = F.sets[size_t(items[i].set)];
        int top = 0;
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) for (uint32_t o : grid[size_t(y) * gx + x]) {
            if (seen[o] == i + 1) continue;
            seen[o] = uint32_t(i + 1);
            if (h[o] + 1 > top && (si & F.sets[size_t(items[o].set)]).any() && rectPenetration(sh[i], sh[o]) > 0.02) top = h[o] + 1;
        }
        h[i] = top;
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) grid[size_t(y) * gx + x].push_back(uint32_t(i));
    }
    return h;
}

} // namespace v78

// GIF con al menos 3 frames, dentro de lo que caben las mascaras de conjuntos.
// (con mas de 64 frames el calculo conjunto tarda demasiado: esos GIFs siguen por el camino de siempre, frame a frame)
constexpr int kVideo78MaxFrames = 64;
inline bool video78Applies(const GifPlan& plan) { return plan.count() >= 3 && plan.count() <= kVideo78MaxFrames; }

// Total de objetos (triggers incluidos) que gastan los metodos 7/8 clasicos con los mismos ajustes: el nuevo no gasta mas.
inline long video78Total(int perFrame, int frames, int maxTotal) {
    const long t = long(perFrame) * frames + std::min(4000, perFrame * 2) + gifTriggerCount(frames);
    return std::max<long>(20, std::min<long>(t, maxTotal));
}

inline LayeredAnim buildVideo78(const GifData& g, const GifPlan& plan, const Options& base, const LayeredOptions& lo, bool straight,
                                Progress* prog, int threads) {
    using namespace v78;
    LayeredAnim out;
    const int N = plan.count();
    if (!video78Applies(plan) || g.frames.empty()) { out.note = "Hacen falta entre 3 y 64 frames"; return out; }
    const int thr = std::clamp(base.alphaThreshold, 1, 255);
    const int q = std::clamp(base.quality, 0, 3);
    Effort ef = effortOf(q);
    const long total = video78Total(lo.perFrame, N, lo.maxTotal);

    // --- raster: el del GIF, sin pasar de lo que compensa para esos objetos
    static const int kCap[4] = {448, 448, 512, 640};
    int cap = std::clamp(base.maxRaster, 64, 1024);
    if (cap >= 384) cap = std::max(cap, 448);                  // con el ajuste por defecto (384), 448 da +0,4 dB en GIFs grandes
    cap = std::min(cap, kCap[q]);
    int W, H; fitSize(g.w, g.h, cap, W, H);
    while (int64_t(W) * H * N > 2200000LL * (q >= 2 ? 2 : 1) && cap > 96) { cap = cap * 9 / 10; fitSize(g.w, g.h, cap, W, H); }

    // --- frames al raster
    std::vector<Image> fr(static_cast<size_t>(N));
    lay::DenoiseCfg dcfg;
    {
        std::vector<Image> smp;
        for (int k : {0, N / 2, N - 1}) { Image im = resizeArea(g.frames[size_t(plan.idx[size_t(k)])], W, H); if (base.grayscale) im = toGrayscale(im); smp.push_back(std::move(im)); }
        dcfg = lay::chooseDenoise(smp, thr);
    }
    lay::parallelFor(N, threads, [&](int i) {
        Image im = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
        if (base.grayscale) im = toGrayscale(im);
        fr[size_t(i)] = lay::applyDenoise(im, thr, dcfg);
    });

    // --- frames repetidos = la misma imagen (bucles, dibujos sostenidos). Se exige que NINGUN bloque de 8x8 cambie de verdad:
    //     asi un parpadeo o una boca (pocos pixeles, pero juntos) nunca se pierde.
    std::vector<int> picOf(size_t(N), -1), rep, mult;
    {
        const int bx = (W + 7) / 8, by = (H + 7) / 8;
        std::vector<double> blk(size_t(bx) * by);
        std::vector<int> hot(size_t(bx) * by);
        for (int i = 0; i < N; ++i) {
            for (size_t u = 0; u < rep.size() && picOf[size_t(i)] < 0; ++u) {
                const Image &a = fr[size_t(i)], &b = fr[size_t(rep[u])];
                size_t big = 0; double sum = 0; const size_t px = size_t(W) * H;
                std::fill(blk.begin(), blk.end(), 0.0);
                std::fill(hot.begin(), hot.end(), 0);
                for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
                    const size_t p = size_t(y) * W + x;
                    const int d = lay::pixDiff(&a.rgba[p * 4], &b.rgba[p * 4], thr);
                    sum += d; big += d > 40; blk[size_t(y / 8) * bx + x / 8] += d; hot[size_t(y / 8) * bx + x / 8] += d > 48;
                }
                // con grano se tolera mas diferencia media; un GIF limpio solo se une si es practicamente identico
                const bool noisy = dcfg.mode != 0;
                const double maxBlk = noisy ? 64.0 * 24.0 : 64.0 * 3.0;
                if (big <= px / (noisy ? 200 : 4000) && sum / double(px) <= (noisy ? 8.0 : 1.0) && *std::max_element(blk.begin(), blk.end()) <= maxBlk &&
                    *std::max_element(hot.begin(), hot.end()) <= (noisy ? 5 : 1))
                    picOf[size_t(i)] = int(u);
            }
            if (picOf[size_t(i)] < 0) { picOf[size_t(i)] = int(rep.size()); rep.push_back(i); mult.push_back(0); }
            ++mult[size_t(picOf[size_t(i)])];
        }
    }
    const int U = int(rep.size());
    std::vector<Image> pic(static_cast<size_t>(U));
    for (int u = 0; u < U; ++u) {                                  // media de los frames unidos (de paso baja el grano)
        pic[size_t(u)] = fr[size_t(rep[size_t(u)])];
        if (mult[size_t(u)] < 2) continue;
        std::vector<uint32_t> acc(size_t(W) * H * 3, 0);
        for (int i = 0; i < N; ++i) if (picOf[size_t(i)] == u) for (size_t p = 0; p < size_t(W) * H; ++p) for (int k = 0; k < 3; ++k) acc[p * 3 + k] += fr[size_t(i)].rgba[p * 4 + k];
        for (size_t p = 0; p < size_t(W) * H; ++p) for (int k = 0; k < 3; ++k) pic[size_t(u)].rgba[p * 4 + k] = uint8_t((acc[p * 3 + k] + mult[size_t(u)] / 2) / mult[size_t(u)]);
    }
    const Family F = makeFamily(pic);
    report(prog, 0.03f);
    if (isCancelled(prog)) { out.cancelled = true; return out; }

    Scene S;
    S.W = W; S.H = H; S.U = U; S.F = &F; S.threads = std::max(1, threads); S.straightBias = straight;
    S.T.resize(size_t(U)); S.wgt.resize(size_t(U)); S.n.resize(size_t(U));
    bool transparent = false;
    for (int u = 0; u < U; ++u) {
        S.n[size_t(u)] = float(mult[size_t(u)]);
        S.T[size_t(u)].assign(size_t(W) * H * 3, 0.f); S.wgt[size_t(u)].assign(size_t(W) * H, 0.f);
        const Image& im = pic[size_t(u)];
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            const size_t p = size_t(y) * W + x; const uint8_t* c = &im.rgba[p * 4];
            if (c[3] < thr) { transparent = true; continue; }
            S.wgt[size_t(u)][p] = 1.f;
            for (int k = 0; k < 3; ++k) S.T[size_t(u)][p * 3 + k] = c[k];
        }
    }
    S.setCost.assign(F.sets.size(), 0.f); S.setUse.assign(F.sets.size(), 0);
    S.newSetCost = 600.f;

    long want = std::max<long>(10, total - (3L * U + 2L * N + 20));
    std::vector<Item> items; items.reserve(size_t(want) + 8);
    {   // el trabajo crece con objetos x imagenes: en GIFs largos se recorta el numero de pasadas para no eternizarse
        const double load = double(want) * U, budget = 400000.0 * (q + 1);
        if (load > budget) {
            const double f = budget / load;
            ef.rounds = std::max(1, int(std::lround(ef.rounds * f)));
            ef.climb = std::max(32, int(ef.climb * std::sqrt(f)));
            ef.cand = std::max(24, int(ef.cand * std::sqrt(f)));
        }
    }
    Spans sp;
    S.repaintAll(items, sp);
    if (!transparent) {                                              // fondo: el color medio en todo el lienzo
        double m[3] = {0, 0, 0}, mw = 0;
        for (int u = 0; u < U; ++u) for (size_t p = 0; p < size_t(W) * H; ++p) { for (int k = 0; k < 3; ++k) m[k] += S.n[size_t(u)] * S.T[size_t(u)][p * 3 + k]; mw += S.n[size_t(u)]; }
        Item bg; bg.g = Box{W * 0.5f, H * 0.5f, float(W), float(H), 0}; bg.r = u8(m[0] / mw); bg.gr = u8(m[1] / mw); bg.b = u8(m[2] / mw); bg.set = F.full; bg.value = 1e30f;
        S.paint(bg, sp); items.push_back(bg);
    }
    const float step = 0.9f / float(ef.rounds + 2);
    addShapes(S, items, int(want), ef, base.seed, 0.45f, prog, 0.04f, 0.04f + step);
    for (int r = 0; r < ef.rounds; ++r) {
        if (isCancelled(prog)) { out.cancelled = true; return out; }
        refine(S, items, ef.climb, base.seed + 31u * uint32_t(r + 1), prog);
        const size_t drop = size_t(double(items.size()) * (r + 1 < ef.rounds ? 0.12 : 0.05));
        dropWeakest(items, drop);
        S.repaintAll(items, sp);
        addShapes(S, items, int(want), ef, base.seed + 7919u * uint32_t(r + 1), 0.08f, prog, 0.04f + step * (r + 1), 0.04f + step * (r + 2));
    }
    if (isCancelled(prog)) { out.cancelled = true; return out; }
    refine(S, items, ef.climb, base.seed + 99991u, prog);

    // --- capas = conjuntos; z = altura
    auto emit = [&](const std::vector<Item>& its) {
        std::vector<Item> snapped = its;
        snapStraight(snapped, W, H);
        auto A = std::make_shared<LsaAnim>();
        A->W = W; A->H = H; A->frames = N; A->healWindow = 2;
        const std::vector<int> h = heights(snapped, F, W, H);
        std::unordered_map<int, int> layerOfSet;
        A->vis.assign(size_t(N), {});
        for (size_t i = 0; i < snapped.size(); ++i) {
            const Item& it = snapped[i];
            auto f = layerOfSet.find(it.set);
            if (f == layerOfSet.end()) {
                f = layerOfSet.emplace(it.set, int(A->layers.size())).first;
                A->layers.emplace_back();
                A->layers.back().always = it.set == F.full;
                if (!A->layers.back().always) for (int n = 0; n < N; ++n) if (F.sets[size_t(it.set)].test(size_t(picOf[size_t(n)]))) A->vis[size_t(n)].push_back(f->second);
            }
            Shape s; s.cx = it.g.cx; s.cy = it.g.cy; s.w = it.g.w; s.h = it.g.h; s.rot = it.g.rot; s.r = it.r; s.g = it.gr; s.b = it.b;
            s.z = int16_t(std::min(h[i], 30000));
            A->layers[size_t(f->second)].shapes.push_back(s);
        }
        return A;
    };
    std::shared_ptr<LsaAnim> A = emit(items);
    // ajuste final al total exacto (objetos + triggers)
    for (int pass = 0; pass < 4; ++pass) {
        const long now = long(A->objectCount()) + lsaTriggerCount(*A) + (lo.channels > 0 ? std::min(lo.channels, 900) : 0);
        if (now <= total || items.size() < 3) break;
        dropWeakest(items, size_t(std::min<long>(now - total, long(items.size()) - 2)));
        A = emit(items);
    }
    A->firstChannel = std::clamp(lo.firstChannel, 2, 998);
    if (lo.channels > 0) {                                          // paleta de canales (sin HSV)
        std::vector<Result> rs(A->layers.size());
        std::vector<Result*> ps;
        for (size_t l = 0; l < rs.size(); ++l) { rs[l].shapes = A->layers[l].shapes; ps.push_back(&rs[l]); }
        A->palette = tree::quantizeResults(ps, std::clamp(lo.channels, 2, 999 - A->firstChannel + 1));
        for (size_t l = 0; l < rs.size(); ++l) A->layers[l].shapes = rs[l].shapes;
    }

    // --- fidelidad real de cada frame
    {
        const lsa::Sched sc = lsa::schedule(*A);
        A->psnr.assign(size_t(N), 0.0);
        lay::parallelFor(N, threads, [&](int n) {
            const Result r = lsa::frameResult(*A, sc, n);
            Image orig = resizeArea(g.frames[size_t(plan.idx[size_t(n)])], W, H);
            if (base.grayscale) orig = toGrayscale(orig);
            A->psnr[size_t(n)] = computePsnr(orig, renderShapes(r.shapes, W, H), thr);
        });
        double sum = 0, mn = 1e9; for (double p : A->psnr) { sum += p; mn = std::min(mn, p); }
        A->psnrAvg = sum / N; A->psnrMin = mn;
    }
    A->note = std::to_string(U) + " imagenes distintas de " + std::to_string(N) + " frames";
    out.W = W; out.H = H; out.frames = N; out.lsa = A;
    out.still.rasterW = W; out.still.rasterH = H; out.still.aspect = double(W) / double(H);   // la ventana coloca los triggers segun este tamano
    out.palette = A->palette; out.firstChannel = A->firstChannel;
    out.psnr = A->psnr; out.psnrAvg = A->psnrAvg; out.psnrMin = A->psnrMin;
    out.note = A->note;
    report(prog, 1.f);
    return out;
}

} // namespace gdx
