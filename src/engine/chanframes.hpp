// ============================================================================
//  gdx :: Colores en CANALES (sin HSV) para los metodos 1-17 (un Result por frame)
//  Sin dependencias de Geode. No modifica gifanim.hpp: es un exportador gemelo de buildGifString.
//
//   * una paleta comun a TODOS los frames (corte mediano + Lloyd, ponderada por area)
//   * cada objeto lleva solo  21,<canal>  (sin claves HSV 41/43)
//   * los canales son  2 .. 1 + K : el canal 1 NUNCA se usa y siempre se empieza por el 2
//   * el color de cada canal lo fija un Color trigger (id 899) al inicio del nivel
// ============================================================================
#pragma once
#include "layered.hpp"

namespace gdx {

constexpr int kFirstColorChannel = 2;                       // el canal 1 nunca se usa

// Cuantiza los colores de todos los frames a <= K colores y los marca como `colored`. Devuelve la paleta usada.
// (Conserva r.mono: los estilos de tinta siguen separando base y tinta en capas.)
inline std::vector<std::array<uint8_t, 3>> quantizeFrames(std::vector<Result>& results, int K) {
    K = std::clamp(K, 2, 999 - kFirstColorChannel + 1);
    std::map<uint32_t, double> hist;
    for (auto& r : results) for (auto& sh : r.shapes) hist[lay::colKey(sh.r, sh.g, sh.b)] += double(sh.w) * sh.h + 1.0;
    const std::vector<Shape>* fx = detail::fixedLayer(results);
    std::vector<Shape> fixedCopy;
    if (fx) { fixedCopy = *fx; for (auto& sh : fixedCopy) hist[lay::colKey(sh.r, sh.g, sh.b)] += (double(sh.w) * sh.h + 1.0) * double(results.size()); }
    std::vector<std::array<uint8_t, 3>> out;
    if (hist.empty()) return out;
    auto pal = lay::buildPalette(hist, K);
    std::map<uint32_t, int> cache; std::vector<char> used(pal.size(), 0);
    auto nearest = [&](uint8_t r, uint8_t g, uint8_t b) {
        uint32_t k = lay::colKey(r, g, b);
        auto it = cache.find(k); if (it != cache.end()) return it->second;
        double c[3] = {double(r), double(g), double(b)}; int bi = 0; double bd = 1e300;
        for (size_t j = 0; j < pal.size(); ++j) { double pc[3] = {double(pal[j][0]), double(pal[j][1]), double(pal[j][2])}; double d = lay::colDist(c, pc); if (d < bd) { bd = d; bi = int(j); } }
        cache[k] = bi; return bi;
    };
    for (auto& r : results) {
        for (auto& sh : r.shapes) { int bi = nearest(sh.r, sh.g, sh.b); sh.r = pal[size_t(bi)][0]; sh.g = pal[size_t(bi)][1]; sh.b = pal[size_t(bi)][2]; used[size_t(bi)] = 1; }
        r.colored = true;
    }
    if (fx) {
        for (auto& sh : fixedCopy) { int bi = nearest(sh.r, sh.g, sh.b); sh.r = pal[size_t(bi)][0]; sh.g = pal[size_t(bi)][1]; sh.b = pal[size_t(bi)][2]; used[size_t(bi)] = 1; }
        const auto shared = std::make_shared<const std::vector<Shape>>(std::move(fixedCopy));
        for (auto& r : results) if (r.fixed) r.fixed = shared;
    }
    for (size_t j = 0; j < pal.size(); ++j) if (used[j]) out.push_back(pal[j]);
    return out;
}

// Un Color trigger (id 899) por canal de la paleta, a la izquierda del inicio (se ejecutan al empezar el nivel).
inline void appendColorTriggers(std::string& out, const std::vector<std::array<uint8_t, 3>>& palette, int firstChannel, double trigX, double sy) {
    for (size_t i = 0; i < palette.size(); ++i) {
        double cx, cy; detail::colorTriggerPos(int(i), trigX, sy, cx, cy);
        detail::addTriggerHead(out, 899, cx, cy);
        out += ",7,"; out += std::to_string(palette[i][0]);
        out += ",8,"; out += std::to_string(palette[i][1]);
        out += ",9,"; out += std::to_string(palette[i][2]);
        out += ",10,0,35,1,17,0,23,"; out += std::to_string(firstChannel + int(i));
        out += ';';
    }
}

// Igual que buildGifString, pero con colores en canales (results ya pasados por quantizeFrames).
inline std::string buildGifStringCh(const std::vector<Result>& results, const GifPlan& plan, const GifExportParams& p,
                                    const std::vector<std::array<uint8_t, 3>>& palette, std::string* errmsg = nullptr) {
    auto fail = [&](const char* m) { if (errmsg) *errmsg = m; return std::string(); };
    const int N = plan.count();
    if (N < 2 || int(results.size()) != N) return fail("Hacen falta al menos 2 frames");
    if (p.baseGroup < 1 || p.baseGroup + gifGroupCount(N) - 1 > 9999) return fail("No quedan grupos libres suficientes (max. 9999)");
    if (palette.empty() || kFirstColorChannel + int(palette.size()) - 1 > 999) return fail("No caben los canales de color (2..999)");
    const int G0 = p.baseGroup, F0 = G0 + N, L = G0 + 2 * N, I = G0 + 2 * N + 1;
    std::map<uint32_t, int> chOf;
    for (size_t i = 0; i < palette.size(); ++i) chOf[lay::colKey(palette[i][0], palette[i][1], palette[i][2])] = kFirstColorChannel + int(i);

    std::string out; size_t total = 0;
    for (auto& r : results) total += r.shapes.size();
    if (total == 0) return fail("Ningun frame genero objetos");
    out.reserve(total * 100 + size_t(gifTriggerCount(N) + int(palette.size())) * 90);
    const std::vector<Shape>* fixed = detail::fixedLayer(results);
    const std::vector<int> zBands = detail::frameBands(results, p.eo.zBase + detail::fixedSpan(fixed));   // bandas de z disjuntas por frame (frame 0 arriba)
    const std::vector<int> src = detail::frameSources(results);          // frames vacios: se repite el anterior (sin hueco)
    const Result& r0 = results[size_t(src[0])];
    const GdSize sz = gdImageSize(r0, p.eo);
    std::vector<detail::LagItem> items;                                  // objetos de cada frame en su grupo G_i (con anti-lag: ver emitItems)
    if (fixed) {                                                        // fondo fijo: sin grupo de frame, siempre visible, debajo
        detail::LagItem it;
        it.make = [&, fixed](double dx, double dy, int extra) {
            Result r; r.rasterW = r0.rasterW; r.rasterH = r0.rasterH; r.aspect = r0.aspect; r.shapes = *fixed; r.colored = true;
            GdExportOptions eo = p.eo;
            eo.groupStr = extra > 0 ? std::to_string(extra) : std::string();
            eo.originX += dx; eo.originY += dy; eo.monoFastPath = false; eo.bleed = 0.0;   // debajo hay un fondo completo: sin rendijas
            ChannelMap cm = buildChannelMap(r);
            eo.channels.assign(cm.colors.size(), 0);
            for (size_t k = 0; k < cm.colors.size(); ++k) eo.channels[k] = chOf.at(lay::colKey(cm.colors[k][0], cm.colors[k][1], cm.colors[k][2]));
            return toGdString(r, eo);
        };
        items.push_back(std::move(it));
    }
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
            eo.monoFastPath = false;
            if (fixed) eo.bleed = 0.0;                                // engordar los rectangulos solo emborrona: el fondo fijo tapa las rendijas
            ChannelMap cm = buildChannelMap(r);                          // orden de aparicion de los colores de ESTE frame -> canal global
            eo.channels.assign(cm.colors.size(), 0);
            for (size_t k = 0; k < cm.colors.size(); ++k) eo.channels[k] = chOf.at(lay::colKey(cm.colors[k][0], cm.colors[k][1], cm.colors[k][2]));
            return toGdString(r, eo);
        };
        items.push_back(std::move(it));
    }
    detail::LagCtx lagCtx;
    if (!detail::emitItems(out, items, p, plan, G0 + gifGroupCount(N), sz.w, lagCtx, errmsg)) return std::string();
    const size_t objEnd = out.size();
    detail::TrigBoard board(detail::rowLeft(p.eo.originX - sz.w * 0.5, p.trigX), p.eo.originY + sz.h * 0.5 + 90.0);
    detail::emitFlatTriggers(out, p, plan, board, G0, F0, L, I, src);
    detail::emitLagTriggers(out, p, board, lagCtx, L);                   // anti-lag: Spawn de entrada / salida de cada parte + sus Move
    double sx = p.trigX, sy = board.nextY();
    detail::addSpawn(out, p, sx, board.rowY(), L, 0, 0);          // arranque: lanza L
    detail::addSpawn(out, p, sx, board.rowY() + 30.0, I, 0, 0);   // y lanza I, justo ENCIMA (los dos de arranque van apilados)
    detail::emitLagStart(out, p, board, lagCtx, sx);              // anti-lag: partes que empiezan cerca pero se colocaron lejos
    appendColorTriggers(out, palette, kFirstColorChannel, p.trigX, sy);
    detail::triggersFirst(out, objEnd);
    if (!out.empty() && out.back() == ';') out.pop_back();
    return out;
}

} // namespace gdx
