// ============================================================================
//  gdx :: GIF animado -> objetos de GD + Alpha triggers + Spawn triggers (bucle infinito)
//  Sin dependencias de Geode (se puede probar en cualquier PC).
//
//  Esquema (N frames):
//    G_i  (i = 0..N-1)  grupo con los objetos del frame i
//    F_i                grupo con 2 Alpha: mostrar G_i (1) y ocultar G_{i-1} (0)
//    L                  grupo del bucle: Spawn(F_i, retardo t_i) para cada i + Spawn(L, retardo = duracion total)
//    I                  grupo de inicio: Alpha(G_i, 0) para i >= 1
//    2 Spawn "de posicion" en x = trigX: uno lanza L (arranca la animacion) y otro lanza I
//  Total de triggers = 4N + 2.   Grupos necesarios = 2N + 2.
// ============================================================================
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "engine.hpp"
#include "gdexport.hpp"
#include "giflag.hpp"       // anti-lag (partes) y anti-kick
#ifndef STBI_NO_STDIO
#define STBI_NO_STDIO
#endif
#include "stb_image.h"     // solo declaraciones; la implementacion esta en stb_impl.cpp
#include "gifdecode.hpp"

namespace gdx {

// ------------------------------------------------------------ decodificar ---

struct GifData {
    int w = 0, h = 0;                 // tamano de los frames guardados (puede ser menor que el del archivo si se redujo por memoria)
    int srcW = 0, srcH = 0;           // tamano original del GIF
    std::vector<Image> frames;        // cada frame ya compuesto (lienzo completo)
    std::vector<int> delaysMs;        // retardo original de cada frame
    std::string error;
    bool ok() const { return error.empty() && frames.size() >= 2; }
};

// Tope de memoria de los frames decodificados (RGBA). Si el GIF lo pasa, los frames se reducen (promedio k x k) al decodificar:
// la geometria final no depende de la resolucion (el raster de trabajo ya se limita a "max-raster", <= 1024 px).
constexpr size_t kGifMaxBytes = 400u * 1024u * 1024u;

inline GifData decodeGif(const uint8_t* data, size_t len, size_t maxBytes = kGifMaxBytes) {
    GifData g;
    if (!data || len < 10) { g.error = "El archivo esta vacio o no es un GIF"; return g; }
    // 1) decodificador propio (composicion correcta de disposal 0-3; ver gifdecode.hpp)
    {
        gifdec::Out o;
        if (gifdec::decode(data, len, maxBytes, o) && o.frames >= 1) {
            if (o.frames < 2) { g.error = "El GIF solo tiene 1 frame (no es animado)"; return g; }
            g.w = o.w; g.h = o.h; g.srcW = o.srcW; g.srcH = o.srcH;
            const size_t fs = size_t(o.w) * size_t(o.h) * 4;
            g.frames.resize(size_t(o.frames)); g.delaysMs.resize(size_t(o.frames));
            for (int i = 0; i < o.frames; ++i) {
                g.frames[size_t(i)].w = o.w; g.frames[size_t(i)].h = o.h;
                g.frames[size_t(i)].rgba.assign(o.rgba.begin() + std::ptrdiff_t(size_t(i) * fs), o.rgba.begin() + std::ptrdiff_t(size_t(i + 1) * fs));
                const int d = o.delaysMs[size_t(i)];
                g.delaysMs[size_t(i)] = d <= 10 ? 100 : d;       // igual que los navegadores: 0-10 ms => 100 ms
            }
            return g;
        }
    }
    // 2) respaldo: stb_image (por si el archivo tiene algo raro que el decodificador propio no entiende)
    int* delays = nullptr;
    int w = 0, h = 0, z = 0, sw = 0, sh = 0;
    unsigned char* px = stbi_load_gif_scaled_from_memory(data, int(len), &delays, &z, &w, &h, &sw, &sh, maxBytes);
    if (!px) { g.error = "No se pudo leer el GIF (archivo danado o formato no soportado)"; return g; }
    if (z < 2 || !delays) {
        stbi_image_free(px); if (delays) stbi_image_free(delays);
        g.error = "El GIF solo tiene 1 frame (no es animado)";
        return g;
    }
    g.w = w; g.h = h; g.srcW = sw; g.srcH = sh;
    const size_t fs = size_t(w) * size_t(h) * 4;
    g.frames.resize(size_t(z));
    g.delaysMs.resize(size_t(z));
    for (int i = 0; i < z; ++i) {
        g.frames[size_t(i)].w = w; g.frames[size_t(i)].h = h;
        g.frames[size_t(i)].rgba.assign(px + size_t(i) * fs, px + size_t(i + 1) * fs);
        int d = delays[i];
        g.delaysMs[size_t(i)] = d <= 10 ? 100 : d;
    }
    stbi_image_free(px);
    stbi_image_free(delays);
    return g;
}

// --------------------------------------------------------------- plan -------

struct GifPlan {
    std::vector<int> idx;             // frames elegidos (indices del GIF)
    std::vector<double> delay;        // segundos que dura cada frame elegido
    double total = 0;                 // duracion del bucle
    int count() const { return int(idx.size()); }
};

// Si el GIF tiene mas frames que maxFrames se reparten de forma uniforme y el retardo de los
// saltados se suma al elegido, asi la duracion total se conserva.
inline GifPlan planFrames(const GifData& g, int maxFrames, double speed, double minDelaySec) {
    GifPlan p;
    const int n = int(g.frames.size());
    maxFrames = std::clamp(maxFrames, 2, std::max(2, n));
    const int m = std::min(n, maxFrames);
    speed = std::clamp(speed, 0.1, 10.0);
    for (int k = 0; k < m; ++k) {
        int a = int(int64_t(k) * n / m), b = int(int64_t(k + 1) * n / m);
        if (b <= a) b = a + 1;
        double ms = 0;
        for (int i = a; i < b && i < n; ++i) ms += g.delaysMs[size_t(i)];
        double sec = std::max(minDelaySec, ms / 1000.0 / speed);
        p.idx.push_back(a);
        p.delay.push_back(sec);
        p.total += sec;
    }
    return p;
}

namespace detail {
// Colocacion de los triggers de frames en DOS filas, cada una avanzando hacia la derecha UNO TRAS OTRO (paso 30 u, sin huecos):
//   fila de arriba : todos los ALPHA (mostrar/ocultar frames), en orden de frames
//   fila de abajo  : todos los SPAWN (bucle L, autocorreccion), en orden de frames
// Dentro de una fila ningun trigger queda encima o debajo de otro (cada uno tiene su propia x), asi no se pisan ni se interponen.
// Los 2 Spawn de arranque (posicion) van uno encima del otro a la izquierda, como en la v0.4.2. Los Color triggers pueden apilarse.
struct TrigBoard {
    double left, alphaY, spawnY, dx; int ka = 0, ks = 0;
    TrigBoard(double l, double top, double ddx = 30.0) : left(l), alphaY(top + 60.0), spawnY(top), dx(ddx) {}
    void atAlpha(double& x, double& y) { x = left + ka * dx; y = alphaY; ++ka; }
    void atSpawn(double& x, double& y) { x = left + ks * dx; y = spawnY; ++ks; }
    void newBlock() {}                                               // sin huecos: las filas son continuas
    double rowY() const { return spawnY; }                           // y del primer Spawn de arranque (el segundo va 30 u mas arriba)
    double nextY() const { return alphaY + 60.0; }                   // base para los Color triggers (encima de las dos filas)
};
// Posicion de los Color triggers: UNA sola cuadricula compacta para TODOS los modos (paso 30 u en x e y, 20 columnas, sin huecos),
// a la izquierda del inicio y encima de las filas de Alpha/Spawn.
inline void colorTriggerPos(int i, double trigX, double sy, double& cx, double& cy) {
    cx = trigX - 30.0 * double(1 + i % 20);
    cy = sy + 90.0 + 30.0 * double(i / 20);
}
// x inicial de las filas: a la derecha de los triggers de arranque (trigX) y no antes del borde izquierdo de la imagen
inline double rowLeft(double imageLeft, double trigX) { return std::max(imageLeft, trigX + 60.0); }
} // namespace detail

// Limite de objetos del editor de GD 2.2 (si se pasa, createObjectsFromString corta la cadena: se pierden los ULTIMOS objetos).
// Las cadenas se generan con los TRIGGERS PRIMERO (ver triggersFirst) para que un recorte nunca deje la animacion sin triggers.
constexpr int kEditorObjectLimit = 200000;
constexpr int kEditorObjectMargin = 3000;      // colchon para lo que el nivel ya tenga o lo que GD anada

namespace detail {
// Mueve la parte de triggers (out[objEnd..]) delante de los objetos (out[0..objEnd)). Ambas partes terminan en ';'.
inline void triggersFirst(std::string& out, size_t objEnd) {
    if (objEnd == 0 || objEnd >= out.size()) return;
    if (out[objEnd - 1] != ';') return;
    std::string t = out.substr(objEnd);
    if (t.empty() || t.back() != ';') t += ';';
    out.erase(objEnd);
    out.insert(0, t);
}
} // namespace detail


namespace detail {
// z-order de cada frame: BANDAS DISJUNTAS, frame 0 la mas alta (editor limpio) y el ultimo la mas baja. Asi dos frames nunca se mezclan
// aunque GD resuelva distinto los empates de z o haya dos frames visibles a la vez: el de la banda alta tapa por completo al de abajo.
// (Antes todos los frames menos el 0 compartian el rango 1..N y sus formas se intercalaban.)  Si no cabe (> 30000), se comparte.
inline std::vector<int> frameBands(const std::vector<Result>& results, int zBase) {
    const size_t n = results.size();
    std::vector<int> span(n, 1), base(n, zBase);
    long total = 0;
    for (size_t i = 0; i < n; ++i) { for (auto& sh : results[i].shapes) span[i] = std::max<int>(span[i], sh.z + 1); total += span[i]; }
    if (total > 30000) {                                           // demasiados niveles: esquema antiguo (frame 0 encima, el resto comparte)
        int mx = 1; for (int v : span) mx = std::max(mx, v);
        for (size_t i = 0; i < n; ++i) base[i] = zBase + (i == 0 ? mx : 0);
        return base;
    }
    long acc = 0;
    for (size_t k = n; k-- > 0;) { base[k] = zBase + int(acc); acc += span[k]; }
    return base;
}
} // namespace detail

// ---- Autocorreccion de los frames planos (metodos 1-17) ----------------------------------------------------------------------
// Antes cada F_i hacia solo "mostrar G_i + ocultar G_(i-1)". Si en GD UN solo trigger se pierde, llega fuera de orden (varios Spawn
// que vencen en el mismo tick tras un tiron/lag) o se pisa con otro, el resultado era un frame VACIO (se oculto el anterior pero no
// se mostro el nuevo) o un frame que se quedaba ENCIMA de los demas (no se oculto; los frames de indice menor tienen mas z).
// Ahora cada F_i fija el estado COMPLETO y es idempotente: muestra G_i y oculta TODOS los demas (N <= 12) o los 5 anteriores (N > 12), y
// cada F_i se lanza DOS veces (en t_i y unos ms despues): si la primera ejecucion falla, la segunda lo deja bien antes del siguiente frame.
constexpr int kFullStateMaxFrames = 12;     // hasta aqui: oculta todos los demas frames en cada paso
constexpr int kHideWindow = 5;              // mas frames: oculta los 5 anteriores
constexpr double kReassertDelay = 0.02;     // la segunda ejecucion de F_i llega 20 ms (o el 40 % del frame si es mas corto) despues
inline int hidesPerFrame(int frames) { return frames <= kFullStateMaxFrames ? std::max(1, frames - 1) : std::min(frames - 1, kHideWindow); }
inline double reassertDelay(double frameDelay) { return std::max(0.005, std::min(kReassertDelay, frameDelay * 0.4)); }
// Triggers: Spawn (F_i x2) + Spawn(L) + Spawn(I) + F_i (1 mostrar + H ocultar) + I (N-1) + 2 de arranque. Es una COTA (si hay frames vacios hay menos).
inline int gifTriggerCount(int frames) { return frames * (4 + hidesPerFrame(frames)) + 3; }
inline int gifGroupCount(int frames) { return 2 * frames + 2; }

namespace detail {
// Frame vacio (0 objetos: p. ej. una excepcion al convertirlo o un frame transparente): en vez de dejar un HUECO en la animacion
// muestra el ultimo frame que si tiene objetos (o el primero si es el principio).  src[i] = frame cuyo grupo se muestra en el paso i.
inline std::vector<int> frameSources(const std::vector<Result>& results) {
    const int n = int(results.size());
    std::vector<int> src(size_t(n), -1);
    int lastOk = -1;
    for (int i = 0; i < n; ++i) { if (!results[size_t(i)].shapes.empty()) lastOk = i; src[size_t(i)] = lastOk; }
    int firstOk = -1; for (int i = 0; i < n; ++i) if (!results[size_t(i)].shapes.empty()) { firstOk = i; break; }
    for (int i = 0; i < n && src[size_t(i)] < 0; ++i) src[size_t(i)] = firstOk;
    return src;
}
inline int emptyFrameCount(const std::vector<Result>& results) {
    int c = 0; for (auto& r : results) if (r.shapes.empty()) ++c; return c;
}
} // namespace detail

// Objetos por frame que caben respetando el tope total (triggers incluidos).
inline int gifPerFrameBudget(int requested, int frames, int maxTotal, int extraObjects = 0) {
    int room = (maxTotal - gifTriggerCount(frames) - std::max(0, extraObjects)) / std::max(1, frames);
    return std::clamp(std::min(requested, room), 1, 80000);
}

// ------------------------------------------------------------ convertir -----

// Anti-hervor temporal para metodos 7 (Geometrize) y 8 (Hibrido):
// Construye una mediana temporal de fondo UNA sola vez a maxima calidad (bgQ=3) y bloquea los
// pixeles estaticos en cada frame para eliminar casi por completo el ruido/hervor del fondo.
// Todo el presupuesto dinamico (40%) se concentra a maxima calidad (dynQ=3) en las zonas en movimiento.
inline bool tryConvertFramesGeoAntiBoil(const GifData& g, const GifPlan& plan, Method method, const Options& opt,
                                        Progress* prog, int threads, std::vector<Result>& out) {
    const int n = plan.count();
    if (n < 2 || opt.grayscale || opt.mainChannels) return false;
    if (method != Method::Geometrize && method != Method::Hybrid) return false;
    if (opt.budget < 60) return false;

    const bool hybrid = (method == Method::Hybrid);
    const int alphaThr = std::clamp(opt.alphaThreshold, 1, 255);
    int W = 0, H = 0;
    geoRasterSize(g.frames[size_t(plan.idx[0])], opt, true, W, H);
    if (W <= 0 || H <= 0) return false;

    std::vector<Image> tgt; tgt.resize(size_t(n));
    std::vector<uint8_t> mrs, mgs, mbs; mrs.resize(size_t(n)); mgs.resize(size_t(n)); mbs.resize(size_t(n));
    for (int i = 0; i < n; ++i) {
        if (isCancelled(prog)) return false;
        Image ras = resizeArea(g.frames[size_t(plan.idx[size_t(i)])], W, H);
        if (hasTransparency(ras, alphaThr)) return false;
        tgt[size_t(i)] = compositeOnMean(ras, alphaThr, mrs[size_t(i)], mgs[size_t(i)], mbs[size_t(i)]);
    }

    // Mediana temporal por pixel (fondo limpio sin sujetos en movimiento)
    const size_t np = size_t(W) * size_t(H);
    Image med; med.w = W; med.h = H; med.rgba.assign(np * 4, 255);
    {
        std::vector<uint8_t> rs, gs, bs; rs.resize(size_t(n)); gs.resize(size_t(n)); bs.resize(size_t(n));
        const int mid = n / 2;
        for (size_t p = 0; p < np; ++p) {
            for (int i = 0; i < n; ++i) {
                const uint8_t* q = &tgt[size_t(i)].rgba[p * 4];
                rs[size_t(i)] = q[0]; gs[size_t(i)] = q[1]; bs[size_t(i)] = q[2];
            }
            std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
            std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
            std::nth_element(bs.begin(), bs.begin() + mid, bs.end());
            med.rgba[p * 4 + 0] = rs[size_t(mid)];
            med.rgba[p * 4 + 1] = gs[size_t(mid)];
            med.rgba[p * 4 + 2] = bs[size_t(mid)];
            med.rgba[p * 4 + 3] = 255;
        }
    }

    // Mascara de cambio respecto al fondo mediano (si se mueve toda la camara > 55%, usar conversion normal)
    const int chgTol = 8;
    std::vector<std::vector<uint8_t>> dynMask(size_t(n), std::vector<uint8_t>(np, 0));
    size_t dynTotal = 0;
    for (int i = 0; i < n; ++i) {
        const uint8_t* fi = tgt[size_t(i)].rgba.data();
        const uint8_t* fm = med.rgba.data();
        uint8_t* dm = dynMask[size_t(i)].data();
        for (size_t p = 0; p < np; ++p) {
            int dr = std::abs(int(fi[p * 4 + 0]) - int(fm[p * 4 + 0]));
            int dg = std::abs(int(fi[p * 4 + 1]) - int(fm[p * 4 + 1]));
            int db = std::abs(int(fi[p * 4 + 2]) - int(fm[p * 4 + 2]));
            if (std::max({dr, dg, db}) > chgTol) { dm[p] = 1; ++dynTotal; }
        }
    }
    const double avgDynFrac = double(dynTotal) / (double(n) * double(np));
    if (avgDynFrac > 0.32) return false;

    const int budget = std::max(1, opt.budget);
    const double bgFrac = 0.60;
    const int bBg = std::max(10, int(double(budget) * bgFrac));
    const int bDyn = std::max(0, budget - bBg);
    const float effOrient = opt.orient > 0.f ? opt.orient : 0.70f;
    const float effSizeFloor = opt.sizeFloor > 0.f ? opt.sizeFloor : 0.35f;

    // 1. Fondo compartido a maxima calidad (se calcula UNA sola vez -> 0.000 hervor estatico)
    Options oBg = opt;
    oBg.budget = bBg;
    oBg.quality = 3;
    oBg.orient = effOrient;
    oBg.sizeFloor = effSizeFloor;
    int bw = W, bh = H;
    const double hyb = hybrid ? hybridFractionFor(opt) : 0.0;
    std::vector<Shape> bgShapes = geometrizeShapes(med, oBg, hyb, prog, bw, bh, nullptr);
    if (isCancelled(prog) || bgShapes.empty()) return false;
    int zBgMax = 1;
    for (const auto& s : bgShapes) zBgMax = std::max<int>(zBgMax, int(s.z) + 1);
    const Image bgCanvas = renderShapes(bgShapes, W, H);
    report(prog, 0.20f);

    // 2. Residuo dinamico por frame en paralelo, con pixeles estaticos bloqueados a bgCanvas
    out.resize(size_t(n));
    std::atomic<int> next{0}, done{0};
    threads = std::clamp(threads, 1, std::max(1, n));
    auto worker = [&]() {
        for (;;) {
            if (isCancelled(prog)) return;
            int i = next.fetch_add(1);
            if (i >= n) return;
            std::vector<Shape> shapes = bgShapes;
            if (bDyn > 0) {
                Image frameTgt = tgt[size_t(i)];
                const uint8_t* dm = dynMask[size_t(i)].data();
                const uint8_t* bgp = bgCanvas.rgba.data();
                uint8_t* ftp = frameTgt.rgba.data();
                for (size_t p = 0; p < np; ++p) {
                    if (!dm[p]) {
                        ftp[p * 4 + 0] = bgp[p * 4 + 0];
                        ftp[p * 4 + 1] = bgp[p * 4 + 1];
                        ftp[p * 4 + 2] = bgp[p * 4 + 2];
                    }
                }
                Geo geo(frameTgt, opt.seed);
                geo.setSizeFloor(effSizeFloor);
                geo.setOrient(effOrient);
                geo.setCanvasImage(bgCanvas, mrs[size_t(i)], mgs[size_t(i)], mbs[size_t(i)]);
                auto extra = geo.run(bDyn, zBgMax, 3, nullptr, 0.f, 1.f, 0.35f, 100);
                shapes.insert(shapes.end(), extra.begin(), extra.end());
            }
            if (int(shapes.size()) > budget) shapes.resize(size_t(budget));
            Result r;
            r.shapes = std::move(shapes);
            r.rasterW = W; r.rasterH = H;
            r.aspect = float(g.frames[size_t(plan.idx[size_t(i)])].w) / float(g.frames[size_t(plan.idx[size_t(i)])].h);
            r.psnr = computePsnr(tgt[size_t(i)], renderShapes(r.shapes, W, H), alphaThr);
            sanitizeResult(r);
            out[size_t(i)] = std::move(r);
            report(prog, 0.20f + 0.80f * float(done.fetch_add(1) + 1) / float(n));
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    return true;
}

// Convierte los frames del plan en paralelo. Devuelve un Result por frame del plan.
inline std::vector<Result> convertFrames(const GifData& g, const GifPlan& plan, Method method, const Options& opt,
                                         Progress* prog, int threads) {
    const int n = plan.count();
    std::vector<Result> out;
    if (tryConvertFramesGeoAntiBoil(g, plan, method, opt, prog, threads, out)) {
        report(prog, 1.f);
        return out;
    }
    out.resize(size_t(n));
    std::atomic<int> next{0}, done{0};
    threads = std::clamp(threads, 1, std::max(1, n));
    auto worker = [&]() {
        for (;;) {
            if (isCancelled(prog)) return;
            int i = next.fetch_add(1);
            if (i >= n) return;
            try {
                out[size_t(i)] = convert(g.frames[size_t(plan.idx[size_t(i)])], method, opt, nullptr);
            } catch (...) {
                out[size_t(i)] = Result{};
            }
            report(prog, float(done.fetch_add(1) + 1) / float(n));
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    return out;
}

// -------------------------------------------------------- cadena de GD ------

struct GifExportParams {
    GdExportOptions eo;               // origen, lado largo, canal de color, bleed...
    int baseGroup = 1;                // primer grupo libre (se usan baseGroup .. baseGroup + 2N + 1)
    double trigX = -30;               // x de los 2 triggers de arranque
    int objectIdAlpha = 1007;
    int objectIdSpawn = 1268;
    // Ajuste "use-toggles": los triggers que MUESTRAN / OCULTAN un grupo se emiten como Toggle trigger (1049, clave 56 = activar grupo)
    // en vez de Alpha trigger (1007, clave 35 = opacidad). Los dos son ABSOLUTOS (mostrar = 1, ocultar = 0), asi que toda la logica de
    // los pasos idempotentes / autocorreccion sigue valiendo igual. Con Toggle los objetos ocultos se desactivan de verdad (GD no los
    // dibuja ni los procesa) en vez de seguir dibujandose con opacidad 0: menos carga al jugar.
    bool useToggle = false;
    int objectIdToggle = 1049;
    // Anti-lag por partes y anti-kick (ver giflag.hpp). Con lag.enable = false y kick.on = false la cadena es EXACTAMENTE la de siempre.
    LagParams lag;
    KickParams kick;
    LagInfo* lagOut = nullptr;        // si no es nulo, recibe el resultado de la planificacion (partes, grupos y triggers que suma, celdas de anti-kick)
};

namespace detail {
inline void addTriggerHead(std::string& s, int id, double x, double y) {
    s += "1,"; s += std::to_string(id);
    s += ",2,"; appendNum(s, x, 2);
    s += ",3,"; appendNum(s, y, 2);
    s += ",36,1";
}
// "Mostrar / ocultar un grupo" (opacity 1 / 0). Segun p.useToggle es un Alpha trigger (opacidad, sin fundido) o un Toggle trigger (activar grupo).
// Mismo sitio, mismo grupo propio y mismo orden en los dos casos: lo unico que cambia es el id del trigger y la clave del valor.
inline void addAlpha(std::string& s, const GifExportParams& p, double x, double y, int target, int opacity, int ownGroup) {
    if (p.useToggle) {
        addTriggerHead(s, p.objectIdToggle, x, y);
        s += ",51,"; s += std::to_string(target);
        s += ",56,"; s += opacity > 0 ? '1' : '0';
        s += ",62,1,87,1,57,"; s += std::to_string(ownGroup);
        s += ';';
        return;
    }
    addTriggerHead(s, p.objectIdAlpha, x, y);
    s += ",51,"; s += std::to_string(target);
    s += ",35,"; s += std::to_string(opacity);
    s += ",10,0,62,1,87,1,57,"; s += std::to_string(ownGroup);
    s += ';';
}
// ownGroup <= 0: trigger de posicion (se activa al llegar a x); si no, "spawn triggered" dentro de ese grupo
inline void addSpawn(std::string& s, const GifExportParams& p, double x, double y, int target, double delay, int ownGroup) {
    addTriggerHead(s, p.objectIdSpawn, x, y);
    s += ",51,"; s += std::to_string(target);
    if (delay > 0) { s += ",63,"; appendNum(s, delay, 4); }
    if (ownGroup > 0) { s += ",62,1,87,1,57,"; s += std::to_string(ownGroup); }
    s += ';';
}
// Move instantaneo (duracion 0) del grupo `target`: (dx, dy) en unidades de GD (30 = 1 bloque). Siempre "spawn triggered" dentro de ownGroup.
inline void addMove(std::string& s, const GifExportParams& p, double x, double y, int target, double dx, double dy, int ownGroup) {
    addTriggerHead(s, p.lag.objectIdMove, x, y);
    s += ",28,"; appendNum(s, dx, 2); s += ",29,"; appendNum(s, dy, 2);
    s += ",10,0,51,"; s += std::to_string(target);
    s += ",62,1,87,1,57,"; s += std::to_string(ownGroup); s += ';';
}
} // namespace detail

// Triggers que suma el anti-lag como mucho (para reservarlos en el presupuesto de objetos): 2 Spawn + 2 Move por parte, y como mucho una parte por
// grupo de frames / capas. Es una cota holgada: lo real lo da LagInfo::extraTriggers.
inline int lagTriggerReserve(int frames, bool lagOn, bool kickOn) {
    if (!lagOn && !kickOn) return 0;
    return 4 * std::min(400, std::max(8, 2 * frames)) + 16;
}

namespace detail {
// ---- Anti-lag / anti-kick: emision de los objetos y de los triggers de las partes (comun a los 5 exportadores) ----------------------------
// Cada exportador describe sus grupos de objetos como LagItem (en el MISMO orden en que siempre los emitio) y llama a emitItems:
//   * sin anti-lag ni anti-kick: exporta cada item tal cual (la cadena sale byte a byte igual que antes de existir el anti-lag);
//   * con ellos: planifica las partes, desplaza los grupos que esperan lejos y les anade el grupo de su parte (un Move mueve la parte entera).
// Despues del resto de triggers, el exportador llama a emitLagTriggers (Spawn de entrada / salida de cada parte + sus 2 Move).
struct LagItem {
    int group = 0;                                          // grupo propio (0 = sin grupo)
    std::vector<char> vis;                                  // por frame: 1 si el grupo se ve en ese frame. Vacio = fijo (siempre cerca)
    std::function<std::string(double, double, int)> make;   // exporta el item desplazado (dx, dy) y con un grupo extra (0 = ninguno); sin ';' final
};
struct LagCtx {
    bool on = false;                                        // hay partes
    lag::Plan plan;
    int base = 0;                                           // primer grupo libre para las partes
    int C(int k) const { return base + 3 * k; }             // grupo de la parte k (todos sus objetos lo llevan)
    int MVin(int k) const { return base + 3 * k + 1; }      // grupo con el Move de entrada
    int MVout(int k) const { return base + 3 * k + 2; }     // grupo con el Move de salida
};

inline bool emitItems(std::string& out, std::vector<LagItem>& items, const GifExportParams& p, const GifPlan& gp, int groupBase, double imageW,
                      LagCtx& ctx, std::string* errmsg) {
    ctx = LagCtx{}; ctx.base = groupBase;
    LagInfo li;
    // Los items SIN grupo (capa de fondo / base que se ve todo el bucle) llevan un grupo propio, ultimo de los del anti-lag, que no usa ningun trigger:
    // asi el boton "Zona" del editor reconoce TODOS los objetos del GIF (los que no llevan ningun grupo no se podrian distinguir de otros objetos del nivel).
    bool anyFixed = false;
    for (auto& it : items) if (it.group == 0) { anyFixed = true; break; }
    if (!p.lag.enable && !p.kick.on) {
        const int fg = anyFixed ? groupBase : 0;
        for (auto& it : items) { std::string s = it.make(0.0, 0.0, it.group == 0 ? fg : 0); if (!s.empty()) { out += s; out += ';'; } }
        li.extraGroups = anyFixed ? 1 : 0;
        if (p.lagOut) *p.lagOut = li;
        return true;
    }
    // pasada 1: cada item en su sitio (numero real de objetos y, con anti-kick, sus posiciones)
    const int N = gp.count();
    std::vector<std::string> s0(items.size());
    std::vector<lag::Item> pi(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        s0[i] = items[i].make(0.0, 0.0, 0);
        if (s0[i].empty()) continue;
        size_t n = 1; for (char c : s0[i]) if (c == ';') ++n;
        pi[i].objs = n;
        if (int(items[i].vis.size()) == N) pi[i].vis = items[i].vis;
        if (p.kick.on) lag::parseXY(s0[i], pi[i].xs, pi[i].ys);
    }
    lag::Timing tm; tm.t0.resize(size_t(N)); tm.dur.resize(size_t(N)); tm.total = gp.total;
    { double t = 0; for (int f = 0; f < N; ++f) { tm.t0[size_t(f)] = t; tm.dur[size_t(f)] = gp.delay[size_t(f)]; t += gp.delay[size_t(f)]; } }
    lag::Result R = lag::planAll(pi, tm, p.lag, p.kick, imageW, groupBase);
    li = R.info;
    if (R.plan.active) {
        if (groupBase + 3 * R.plan.parts + (anyFixed ? 1 : 0) - 1 > 9999) {
            if (errmsg) *errmsg = "No quedan grupos libres suficientes para las partes anti-lag (max. 9999)";
            if (p.lagOut) *p.lagOut = li;
            return false;
        }
        li.firstGroup = groupBase; li.extraGroups = 3 * R.plan.parts; li.moveTriggers = 2L * R.plan.parts;
        li.extraTriggers = long(R.plan.ev.size()) + 2L * R.plan.parts + long(R.plan.startIn.size());   // + los Spawn de arranque
        ctx.on = true; ctx.plan = std::move(R.plan);
    }
    li.extraGroups += anyFixed ? 1 : 0;
    const int fixedGroup = anyFixed ? groupBase + (ctx.on ? 3 * ctx.plan.parts : 0) : 0;
    // pasada 2: los grupos de las partes (los que esperan lejos van desplazados; todos llevan el grupo de su parte)
    for (size_t i = 0; i < items.size(); ++i) {
        std::string s;
        const int k = ctx.on ? ctx.plan.partOf[i] : -1;
        if (k >= 0) {
            const bool near0 = ctx.plan.placedNear[size_t(k)] != 0;       // colocada cerca solo si se ve en el frame 0 (las demas esperan lejos; ver emitLagStart)
            s = items[i].make(near0 ? 0.0 : ctx.plan.farX[size_t(k)], near0 ? 0.0 : ctx.plan.farY[size_t(k)], ctx.C(k));
        } else if (items[i].group == 0 && fixedGroup > 0) {
            s = items[i].make(0.0, 0.0, fixedGroup);                      // fijo y sin grupo: lleva el grupo "fijo" (ver arriba)
        } else {
            s = std::move(s0[i]);
        }
        if (!s.empty()) { out += s; out += ';'; }
    }
    if (p.lagOut) *p.lagOut = li;
    return true;
}

// Spawn de entrada / salida de cada parte (en su instante, dentro del bucle L) y los 2 Move de cada una. Los Spawn van en la fila de los Spawn y los
// Move en la fila de los Alpha / Toggle: siguen las filas de siempre (x creciente, sin huecos).
inline void emitLagTriggers(std::string& out, const GifExportParams& p, TrigBoard& board, const LagCtx& ctx, int L) {
    if (!ctx.on) return;
    double x, y;
    for (const lag::Ev& e : ctx.plan.ev) { board.atSpawn(x, y); addSpawn(out, p, x, y, e.in ? ctx.MVin(e.part) : ctx.MVout(e.part), e.t, L); }
    for (int k = 0; k < ctx.plan.parts; ++k) {
        board.atAlpha(x, y); addMove(out, p, x, y, ctx.C(k), -ctx.plan.farX[size_t(k)], -ctx.plan.farY[size_t(k)], ctx.MVin(k));
        board.atAlpha(x, y); addMove(out, p, x, y, ctx.C(k), +ctx.plan.farX[size_t(k)], +ctx.plan.farY[size_t(k)], ctx.MVout(k));
    }
}

// Arranque de las partes que empiezan cerca de la camara (en regimen) pero se COLOCAN lejos (no se ven en el frame 0, o anti-kick): un Spawn de
// posicion por parte, apilado sobre los dos de arranque (x = trigX, 30 u de separacion), lanza el grupo de su Move de entrada. Asi el estado de
// cada parte al empezar el bucle es el de siempre y los Move siguen yendo en parejas (sin deriva), pero lo que se coloca cerca del origen es solo
// lo que se ve en el frame 0 en vez de todas las partes que entran en los primeros segundos.
inline void emitLagStart(std::string& out, const GifExportParams& p, const TrigBoard& board, const LagCtx& ctx, double sx) {
    if (!ctx.on) return;
    int j = 0;
    for (int k : ctx.plan.startIn) addSpawn(out, p, sx, board.rowY() + 60.0 + 30.0 * double(j++), ctx.MVin(k), 0, 0);
}
} // namespace detail

namespace detail {
// Triggers de los frames planos (compartido por buildGifString y buildGifStringCh).  Grupos: G0+i frame i, F0+i paso i, L bucle, I inicio.
//   L : Spawn(F_i, t_i) + Spawn(F_i, t_i + d) [segunda ejecucion] + Spawn(L, total) + Spawn(I, 0)
//   F_i: Alpha(G_src(i), 1) y luego Alpha(G_j, 0) para los demas frames (ver hidesPerFrame); nunca se oculta y muestra el mismo grupo.
//   I : Alpha(G_j, 0) para todos los frames distintos del grupo del frame 0.
inline void emitFlatTriggers(std::string& out, const GifExportParams& p, const GifPlan& plan, TrigBoard& board,
                             int G0, int F0, int L, int I, const std::vector<int>& src) {
    const int N = plan.count();
    const int H = hidesPerFrame(N);
    double x, y, t = 0;
    std::vector<double> start(size_t(N), 0.0);
    for (int i = 0; i < N; ++i) { board.atSpawn(x, y); addSpawn(out, p, x, y, F0 + i, t, L); start[size_t(i)] = t; t += plan.delay[size_t(i)]; }
    for (int i = 0; i < N; ++i) {                                              // segunda ejecucion (idempotente) de cada paso
        board.atSpawn(x, y);
        addSpawn(out, p, x, y, F0 + i, start[size_t(i)] + reassertDelay(plan.delay[size_t(i)]), L);
    }
    board.atSpawn(x, y); addSpawn(out, p, x, y, L, plan.total, L);
    board.atSpawn(x, y); addSpawn(out, p, x, y, I, 0, L);                      // autocorreccion en cada vuelta
    board.newBlock();

    for (int i = 0; i < N; ++i) {
        std::set<int> done; done.insert(src[size_t(i)]);
        board.atAlpha(x, y); addAlpha(out, p, x, y, G0 + src[size_t(i)], 1, F0 + i);       // primero MOSTRAR el frame nuevo
        for (int k = 1; k <= H; ++k) {
            // todos los demas (en orden de cercania al frame actual hacia atras) o los H anteriores
            const int j = ((i - k) % N + N) % N;
            const int s = src[size_t(j)];
            if (!done.insert(s).second) continue;
            board.atAlpha(x, y); addAlpha(out, p, x, y, G0 + s, 0, F0 + i);
        }
    }
    board.newBlock();
    {
        std::set<int> done; done.insert(src[0]);
        for (int i = 1; i < N; ++i) {
            if (!done.insert(src[size_t(i)]).second) continue;
            board.atAlpha(x, y); addAlpha(out, p, x, y, G0 + src[size_t(i)], 0, I);
        }
    }
    board.newBlock();
}
} // namespace detail

// results = un Result por frame del plan. Devuelve "" si algo no cuadra (errmsg explica).
inline std::string buildGifString(const std::vector<Result>& results, const GifPlan& plan,
                                  const GifExportParams& p, std::string* errmsg = nullptr) {
    auto fail = [&](const char* m) { if (errmsg) *errmsg = m; return std::string(); };
    const int N = plan.count();
    if (N < 2 || int(results.size()) != N) return fail("Hacen falta al menos 2 frames");
    if (p.baseGroup < 1 || p.baseGroup + gifGroupCount(N) - 1 > 9999)
        return fail("No quedan grupos libres suficientes (max. 9999)");
    const int G0 = p.baseGroup, F0 = G0 + N, L = G0 + 2 * N, I = G0 + 2 * N + 1;

    std::string out;
    size_t total = 0;
    for (auto& r : results) total += r.shapes.size();
    if (total == 0) return fail("Ningun frame genero objetos");
    out.reserve(total * 100 + size_t(gifTriggerCount(N)) * 90);

    // El editor no ejecuta triggers: todos los frames se ven apilados. El frame 0 va ENCIMA (z-order mayor) para que en el
    // editor se vea limpio; en el juego solo hay un frame visible a la vez, asi que el orden entre frames no importa.
    const std::vector<int> zBands = detail::frameBands(results, p.eo.zBase);

    // --- objetos de cada frame, cada uno en su grupo G_i (con anti-lag: los grupos que esperan lejos van desplazados y llevan el grupo de su parte)
    const std::vector<int> src = detail::frameSources(results);          // frames vacios: se repite el anterior (sin hueco)
    const Result& r0 = results[size_t(src[0])];
    const GdSize sz = gdImageSize(r0, p.eo);
    std::vector<detail::LagItem> items;
    for (int i = 0; i < N; ++i) {
        if (results[size_t(i)].shapes.empty()) continue;
        detail::LagItem it; it.group = G0 + i;
        it.vis.assign(size_t(N), 0);
        for (int f = 0; f < N; ++f) it.vis[size_t(f)] = src[size_t(f)] == i ? 1 : 0;
        it.make = [&, i](double dx, double dy, int extra) {
            const Result& r = results[size_t(i)];
            GdExportOptions eo = p.eo;
            eo.groupStr = std::to_string(G0 + i);
            if (extra > 0) { eo.groupStr += '.'; eo.groupStr += std::to_string(extra); }
            eo.originX += dx; eo.originY += dy;
            eo.zBase = zBands[size_t(i)];
            eo.monoFastPath = r.mono && !r.colored;
            return toGdString(r, eo);
        };
        items.push_back(std::move(it));
    }
    detail::LagCtx lagCtx;
    if (!detail::emitItems(out, items, p, plan, G0 + gifGroupCount(N), sz.w, lagCtx, errmsg)) return std::string();

    // --- triggers (se mueven al principio de la cadena al final: ver triggersFirst)
    const size_t objEnd = out.size();
    detail::TrigBoard board(detail::rowLeft(p.eo.originX - sz.w * 0.5, p.trigX), p.eo.originY + sz.h * 0.5 + 90.0);
    detail::emitFlatTriggers(out, p, plan, board, G0, F0, L, I, src);
    detail::emitLagTriggers(out, p, board, lagCtx, L);                  // anti-lag: Spawn de entrada / salida de cada parte + sus Move
    // arranque (triggers de posicion): lanzan L e I
    double sx = p.trigX, sy = board.nextY();
    detail::addSpawn(out, p, sx, board.rowY(), L, 0, 0);          // arranque: lanza L
    detail::addSpawn(out, p, sx, board.rowY() + 30.0, I, 0, 0);   // y lanza I, justo ENCIMA (los dos de arranque van apilados)
    detail::emitLagStart(out, p, board, lagCtx, sx);              // anti-lag: trae al instante 0 las partes que empiezan cerca pero se colocaron lejos

    detail::triggersFirst(out, objEnd);
    if (!out.empty() && out.back() == ';') out.pop_back();
    return out;
}

} // namespace gdx
