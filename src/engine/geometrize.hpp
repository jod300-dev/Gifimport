// ============================================================================
//  7) Geometrize: rectángulos rotados colocados por búsqueda aleatoria +
//     escalada de colina, guiada por el mapa de error (estilo "primitive").
//  8) Híbrido: base BSP + refinado con rectángulos rotados en los residuos.
//  Optimizado para 1000-2000 obj/frame:
//   - Sin sin/cos duplicados, atajo exacto para rot=0, acumuladores enteros
//   - Muestreo 2D O(ty+tx) por filas (evita reconstruir O(tx*ty) en cada forma)
//   - Tensor de orientacion perezoso (solo si orientP > 0)
//   - En Hibrido (8): solo prueba BSP completo si la base del 30 % ya es >= 34 dB
//   - Arranque de busqueda mas denso con escalada adaptativa de paciencia larga
//   - Soporte opcional de warm-start temporal (anti-hervir entre frames)
// ============================================================================
#pragma once
#include "partition.hpp"

namespace gdx {

struct Cand { float cx, cy, w, h, rot; };

class Geo {
public:
    Geo(const Image& target, uint32_t seed) : W(target.w), H(target.h), rng(seed) {
        px.resize(size_t(W) * H);
        canvas.assign(size_t(W) * H * 3, 0);
        for (int i = 0; i < W * H; ++i) {
            px[i].r = target.rgba[size_t(i) * 4]; px[i].g = target.rgba[size_t(i) * 4 + 1]; px[i].b = target.rgba[size_t(i) * 4 + 2];
            px[i].r0 = px[i].r; px[i].g0 = px[i].g; px[i].b0 = px[i].b;
            px[i].tt = px[i].r * px[i].r + px[i].g * px[i].g + px[i].b * px[i].b;
        }
        tx = (W + kTile - 1) / kTile; ty = (H + kTile - 1) / kTile;
        tileErr.assign(size_t(tx) * ty, 0.0);
        rowErr.assign(size_t(ty), 0.0);
        L = float(std::max(W, H));
        targetRef = &target;
        pre.assign(size_t(W + 1) * H, Acc{});
        rebuildStatic();
    }
    void rebuildStatic() {
        for (int y = 0; y < H; ++y) {
            Acc a{}; Acc* row = &pre[size_t(y) * (W + 1)];
            const size_t yoff = size_t(y) * W;
            for (int x = 0; x < W; ++x) { const Px& q = px[yoff + x]; a.r += q.r; a.g += q.g; a.b += q.b; a.w += q.w; a.tt += q.tt; row[x + 1] = a; }
        }
    }
    void setSizeFloor(float k) { sizeK = k; }
    void setOrient(float p) {
        orientP = p;
        if (orientP > 0.f && !orientBuilt && targetRef) {
            buildOrientation(*targetRef);
            orientBuilt = true;
        }
    }
    void setWeights(const std::vector<uint8_t>& w) {
        for (int i = 0; i < W * H; ++i) { const int k = std::clamp<int>(w[size_t(i)], 1, 8); px[i].w = k; px[i].r = px[i].r0 * k; px[i].g = px[i].g0 * k; px[i].b = px[i].b0 * k; px[i].tt = (px[i].r0 * px[i].r0 + px[i].g0 * px[i].g0 + px[i].b0 * px[i].b0) * k; }
        rebuildStatic();
    }
    void setValid(const std::vector<uint8_t>& valid) {
        hasMask = true;
        invPrefix.assign(size_t(W + 1) * H, 0);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                invPrefix[size_t(y) * (W + 1) + x + 1] = invPrefix[size_t(y) * (W + 1) + x] + (valid[size_t(y) * W + x] ? 0 : 1);
        mask = valid;
    }
    void setCanvasFlat(uint8_t r, uint8_t g, uint8_t b) {
        for (int i = 0; i < W * H; ++i) { canvas[i * 3] = r; canvas[i * 3 + 1] = g; canvas[i * 3 + 2] = b; }
        recomputeAll();
    }
    void setCanvasImage(const Image& c, uint8_t bgR, uint8_t bgG, uint8_t bgB) {
        for (int i = 0; i < W * H; ++i) {
            bool has = c.rgba[size_t(i) * 4 + 3] > 0;
            canvas[i * 3]     = has ? c.rgba[size_t(i) * 4]     : bgR;
            canvas[i * 3 + 1] = has ? c.rgba[size_t(i) * 4 + 1] : bgG;
            canvas[i * 3 + 2] = has ? c.rgba[size_t(i) * 4 + 2] : bgB;
        }
        recomputeAll();
    }
    double getTotalErr() const { return totalErr; }

    // Añade `count` formas; z de la primera = z0.
    // `maxSInitFrac`: permite iniciar con formas mas pequenas en pasadas de refinado/residuo.
    std::vector<Shape> run(int count, int z0, int quality, Progress* prog, float progBase, float progSpan, float maxSInitFrac = 0.6f, int kMulPct = 100) {
        std::vector<Shape> out;
        out.reserve(size_t(count));
        static const int kM[6] = {16, 32, 64, 128, 256, 512};
        static const int kK[6] = {32, 64, 128, 256, 512, 1024};
        int qi = std::clamp(quality, 0, 5);
        const int M = std::max(8, kM[qi] * kMulPct / 100);
        const int K = std::max(16, kK[qi] * kMulPct / 100);
        const int patience = std::max(28, K * 2 / 3);
        const float area = float(W) * float(H);
        const float fin = sizeK > 0.f
            ? std::clamp(std::max(2.0f, sizeK * std::sqrt(area / float(std::max(1, count)))) / (L * 0.6f), 0.012f, 0.6f)
            : 0.012f;

        for (int i = 0; i < count; ++i) {
            if ((i & 63) == 0) {
                report(prog, progBase + progSpan * float(i) / std::max(1, count));
                if (isCancelled(prog)) break;
            }
            const float frac = float(i) / std::max(1, count);
            const float maxS = std::max(2.0f, L * maxSInitFrac * std::pow(fin, frac));
            const float minS = std::max(0.75f, maxS * 0.1f);

            Cand best{}; Ev bestEv; bestEv.gain = -1e300;
            for (int m = 0; m < M; ++m) {
                Cand c = randomCand(minS, maxS);
                Ev e = eval(c);
                if (e.gain > bestEv.gain) { bestEv = e; best = c; }
            }
            if (bestEv.gain <= -1e299) continue;

            int stale = 0;
            for (int k = 0; k < K; ++k) {
                const float amp = std::max(0.5f, maxS * 0.35f * (1.0f - float(k) / float(K)));
                Cand c = mutate(best, amp);
                Ev e = eval(c);
                if (e.gain > bestEv.gain) { bestEv = e; best = c; stale = 0; }
                else if (++stale >= patience) break;
            }
            if (bestEv.gain <= 0) continue;
            uint8_t R = uint8_t(std::clamp(bestEv.mr + 0.5, 0.0, 255.0));
            uint8_t G = uint8_t(std::clamp(bestEv.mg + 0.5, 0.0, 255.0));
            uint8_t B = uint8_t(std::clamp(bestEv.mb + 0.5, 0.0, 255.0));
            commit(best, R, G, B);
            Shape s; s.cx = best.cx; s.cy = best.cy; s.w = best.w; s.h = best.h; s.rot = best.rot;
            s.r = R; s.g = G; s.b = B; s.z = int16_t(std::min(32000, z0 + int(out.size())));
            out.push_back(s);
        }
        return out;
    }

private:
    static constexpr int kTile = 8;
    static constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;
    struct Px { int32_t r, g, b, tt, e; int32_t w = 1, r0 = 0, g0 = 0, b0 = 0; };
    struct Acc { int32_t r = 0, g = 0, b = 0, w = 0; int64_t tt = 0, e = 0; };
    std::vector<Acc> pre;
    struct Ev { double gain = -1e300, mr = 0, mg = 0, mb = 0; };
    int W, H; float L; float sizeK = 0.f; float orientP = 0.f;
    bool orientBuilt = false;
    const Image* targetRef = nullptr;
    std::vector<float> tileAng, tileCoh;
    Rng rng;
    std::vector<Px> px;
    std::vector<uint8_t> canvas;
    int tx = 0, ty = 0;
    std::vector<double> tileErr;
    std::vector<double> rowErr;
    double totalErr = 0.0;
    bool hasMask = false;
    std::vector<uint8_t> mask;
    std::vector<int32_t> invPrefix;

    void buildOrientation(const Image& t) {
        tileAng.assign(size_t(tx) * ty, 0.f); tileCoh.assign(size_t(tx) * ty, 0.f);
        std::vector<float> lum(size_t(W) * H);
        for (int i = 0; i < W * H; ++i) lum[size_t(i)] = 0.299f * t.rgba[size_t(i) * 4] + 0.587f * t.rgba[size_t(i) * 4 + 1] + 0.114f * t.rgba[size_t(i) * 4 + 2];
        auto L_ = [&](int x, int y) { return lum[size_t(std::clamp(y, 0, H - 1)) * W + size_t(std::clamp(x, 0, W - 1))]; };
        for (int tyy = 0; tyy < ty; ++tyy) for (int txx = 0; txx < tx; ++txx) {
            double jxx = 0, jyy = 0, jxy = 0, mag = 0;
            for (int y = std::max(0, (tyy - 1) * kTile); y < std::min(H, (tyy + 2) * kTile); ++y)
                for (int x = std::max(0, (txx - 1) * kTile); x < std::min(W, (txx + 2) * kTile); ++x) {
                    const double gx = (L_(x + 1, y - 1) + 2 * L_(x + 1, y) + L_(x + 1, y + 1)) - (L_(x - 1, y - 1) + 2 * L_(x - 1, y) + L_(x - 1, y + 1));
                    const double gy = (L_(x - 1, y + 1) + 2 * L_(x, y + 1) + L_(x + 1, y + 1)) - (L_(x - 1, y - 1) + 2 * L_(x, y - 1) + L_(x + 1, y - 1));
                    jxx += gx * gx; jyy += gy * gy; jxy += gx * gy; mag += std::sqrt(gx * gx + gy * gy);
                }
            const double tr = jxx + jyy, df = jxx - jyy, rt = std::sqrt(df * df + 4 * jxy * jxy);
            const size_t k = size_t(tyy) * tx + txx;
            tileCoh[k] = tr > 1e-6 ? float(rt / tr) : 0.f;
            if (mag < 60.0) tileCoh[k] = 0.f;
            double a = 0.5 * std::atan2(2 * jxy, df) * 180.0 / 3.14159265358979323846;
            a += 90.0; while (a < 0) a += 180.0; while (a >= 180.0) a -= 180.0;
            tileAng[k] = float(a);
        }
    }

    void recomputeAll() {
        std::fill(tileErr.begin(), tileErr.end(), 0.0);
        std::fill(rowErr.begin(), rowErr.end(), 0.0);
        totalErr = 0.0;
        for (int y = 0; y < H; ++y) {
            const int tyy = y / kTile;
            const size_t yoff = size_t(y) * W;
            for (int x = 0; x < W; ++x) {
                const size_t idx = yoff + x;
                Px& p = px[idx];
                int dr = p.r0 - canvas[idx * 3], dg = p.g0 - canvas[idx * 3 + 1], db = p.b0 - canvas[idx * 3 + 2];
                p.e = (hasMask && !mask[idx]) ? 0 : (dr * dr + dg * dg + db * db) * p.w;
                tileErr[size_t(tyy) * tx + x / kTile] += p.e;
            }
        }
        for (int tyy = 0; tyy < ty; ++tyy) {
            double rs = 0.0;
            const size_t roff = size_t(tyy) * tx;
            for (int txx = 0; txx < tx; ++txx) rs += tileErr[roff + txx];
            rowErr[size_t(tyy)] = rs;
            totalErr += rs;
        }
        for (int y = 0; y < H; ++y) rebuildRowE(y, 0);
    }

    void rebuildRowE(int y, int x0) {
        Acc* row = &pre[size_t(y) * (W + 1)];
        int64_t acc = row[x0].e;
        const size_t yoff = size_t(y) * W;
        for (int x = x0; x < W; ++x) { acc += px[yoff + x].e; row[x + 1].e = acc; }
    }

    static inline bool isAxisZero(float rot) { return std::abs(rot) < 0.01f; }

    inline void sampleTile(int& outTx, int& outTy) {
        const double eps = 1e-3;
        const double tot = totalErr + eps * double(tx) * double(ty);
        double r = rng.f() * tot;
        int tyy = 0;
        const double rowEps = eps * double(tx);
        for (; tyy < ty - 1; ++tyy) {
            const double w = rowErr[size_t(tyy)] + rowEps;
            if (r < w) break;
            r -= w;
        }
        const size_t roff = size_t(tyy) * tx;
        int txx = 0;
        for (; txx < tx - 1; ++txx) {
            const double w = tileErr[roff + txx] + eps;
            if (r < w) break;
            r -= w;
        }
        outTx = txx; outTy = tyy;
    }

    template <class F>
    void forSpansRot(const Cand& c, double cs, double sn, F&& f) const {
        const double hx = c.w * 0.5, hy = c.h * 0.5;
        const double ey = std::abs(hx * sn) + std::abs(hy * cs);
        int y0 = std::max(0, int(std::ceil(c.cy - ey - 0.5))), y1 = std::min(H - 1, int(std::floor(c.cy + ey - 0.5)));
        const bool hasCs = std::abs(cs) >= 1e-9;
        const bool hasSn = std::abs(sn) >= 1e-9;
        const double invCs = hasCs ? 1.0 / cs : 0.0;
        const double invSn = hasSn ? 1.0 / (-sn) : 0.0;
        for (int y = y0; y <= y1; ++y) {
            const double dy = y + 0.5 - c.cy;
            double xmin = -1e18, xmax = 1e18;
            if (hasCs) {
                const double b = dy * sn;
                double l = (-hx - b) * invCs, r = (hx - b) * invCs;
                if (l > r) std::swap(l, r);
                if (l > xmin) xmin = l;
                if (r < xmax) xmax = r;
            } else if (std::abs(dy * sn) > hx) continue;
            if (hasSn) {
                const double b = dy * cs;
                double l = (-hy - b) * invSn, r = (hy - b) * invSn;
                if (l > r) std::swap(l, r);
                if (l > xmin) xmin = l;
                if (r < xmax) xmax = r;
            } else if (std::abs(dy * cs) > hy) continue;
            if (xmin > xmax) continue;
            int xs = std::max(0, int(std::ceil(c.cx + xmin - 0.5))), xe = std::min(W - 1, int(std::floor(c.cx + xmax - 0.5)));
            if (xs <= xe) f(y, xs, xe);
        }
    }

    template <class F>
    void forSpans(const Cand& c, F&& f) const {
        if (isAxisZero(c.rot)) {
            const double hx = c.w * 0.5, hy = c.h * 0.5;
            const int xs = std::max(0, int(std::ceil(c.cx - hx - 0.5)));
            const int xe = std::min(W - 1, int(std::floor(c.cx + hx - 0.5)));
            if (xs > xe) return;
            const int y0 = std::max(0, int(std::ceil(c.cy - hy - 0.5)));
            const int y1 = std::min(H - 1, int(std::floor(c.cy + hy - 0.5)));
            for (int y = y0; y <= y1; ++y) f(y, xs, xe);
            return;
        }
        const double rad = c.rot * kDeg2Rad;
        forSpansRot(c, std::cos(rad), std::sin(rad), std::forward<F>(f));
    }

    void clipAxis(Cand& c) const {
        double a = std::fmod(std::abs(double(c.rot)), 90.0);
        if (!(a < 0.05 || a > 89.95)) return;
        const bool swap = std::fmod(std::abs(double(c.rot)), 180.0) > 45.0 && std::fmod(std::abs(double(c.rot)), 180.0) < 135.0;
        float ex = (swap ? c.h : c.w) * 0.5f, ey = (swap ? c.w : c.h) * 0.5f;
        float x0 = std::max(0.f, c.cx - ex), x1 = std::min(float(W), c.cx + ex), y0 = std::max(0.f, c.cy - ey), y1 = std::min(float(H), c.cy + ey);
        if (x1 - x0 < 0.5f || y1 - y0 < 0.5f) return;
        c.cx = (x0 + x1) * 0.5f; c.cy = (y0 + y1) * 0.5f;
        (swap ? c.h : c.w) = x1 - x0; (swap ? c.w : c.h) = y1 - y0;
    }

    Ev eval(const Cand& c) const {
        const size_t stride = size_t(W) + 1;
        int64_t sr = 0, sg = 0, sb = 0, stt = 0, se = 0, n = 0;
        bool touchesHole = false;

        if (isAxisZero(c.rot)) {
            const double hx = c.w * 0.5, hy = c.h * 0.5;
            if (c.cx - hx < -0.25 || c.cx + hx > W + 0.25 || c.cy - hy < -0.25 || c.cy + hy > H + 0.25) return Ev{};
            const int xs = std::max(0, int(std::ceil(c.cx - hx - 0.5)));
            const int xe = std::min(W - 1, int(std::floor(c.cx + hx - 0.5)));
            if (xs > xe) return Ev{};
            const int y0 = std::max(0, int(std::ceil(c.cy - hy - 0.5)));
            const int y1 = std::min(H - 1, int(std::floor(c.cy + hy - 0.5)));
            const Acc* row = &pre[size_t(y0) * stride];
            if (!hasMask) {
                for (int y = y0; y <= y1; ++y, row += stride) {
                    const Acc& a0 = row[size_t(xs)];
                    const Acc& a1 = row[size_t(xe) + 1];
                    sr += int64_t(a1.r - a0.r); sg += int64_t(a1.g - a0.g); sb += int64_t(a1.b - a0.b);
                    stt += a1.tt - a0.tt; se += a1.e - a0.e; n += int64_t(a1.w - a0.w);
                }
            } else {
                const int32_t* ip = &invPrefix[size_t(y0) * stride];
                for (int y = y0; y <= y1; ++y, row += stride, ip += stride) {
                    if (ip[size_t(xe) + 1] - ip[size_t(xs)] > 0) { touchesHole = true; break; }
                    const Acc& a0 = row[size_t(xs)];
                    const Acc& a1 = row[size_t(xe) + 1];
                    sr += int64_t(a1.r - a0.r); sg += int64_t(a1.g - a0.g); sb += int64_t(a1.b - a0.b);
                    stt += a1.tt - a0.tt; se += a1.e - a0.e; n += int64_t(a1.w - a0.w);
                }
            }
        } else {
            const double rad = c.rot * kDeg2Rad;
            const double cs = std::cos(rad), sn = std::sin(rad), hx = c.w * 0.5, hy = c.h * 0.5;
            const double ex = std::abs(hx * cs) + std::abs(hy * sn), ey = std::abs(hx * sn) + std::abs(hy * cs);
            if (c.cx - ex < -0.25 || c.cx + ex > W + 0.25 || c.cy - ey < -0.25 || c.cy + ey > H + 0.25) return Ev{};
            forSpansRot(c, cs, sn, [&](int y, int xs, int xe) {
                if (touchesHole) return;
                if (hasMask && invPrefix[size_t(y) * stride + xe + 1] - invPrefix[size_t(y) * stride + xs] > 0) { touchesHole = true; return; }
                const Acc* row = &pre[size_t(y) * stride];
                const Acc& a0 = row[size_t(xs)];
                const Acc& a1 = row[size_t(xe) + 1];
                sr += int64_t(a1.r - a0.r); sg += int64_t(a1.g - a0.g); sb += int64_t(a1.b - a0.b);
                stt += a1.tt - a0.tt; se += a1.e - a0.e; n += int64_t(a1.w - a0.w);
            });
        }

        Ev e;
        if (touchesHole || n < 1) return e;
        const double dn = double(n);
        e.mr = double(sr) / dn; e.mg = double(sg) / dn; e.mb = double(sb) / dn;
        e.gain = double(se) - (double(stt) - (double(sr) * sr + double(sg) * sg + double(sb) * sb) / dn);
        return e;
    }

    void commit(const Cand& c, uint8_t R, uint8_t G, uint8_t B) {
        int bx0 = W, bx1 = -1, by0 = H, by1 = -1;
        forSpans(c, [&](int y, int xs, int xe) {
            const size_t yoff = size_t(y) * W;
            for (int x = xs; x <= xe; ++x) {
                const size_t i = yoff + x;
                canvas[i * 3] = R; canvas[i * 3 + 1] = G; canvas[i * 3 + 2] = B;
                int dr = px[i].r0 - R, dg = px[i].g0 - G, db = px[i].b0 - B;
                px[i].e = (hasMask && !mask[i]) ? 0 : (dr * dr + dg * dg + db * db) * px[i].w;
            }
            rebuildRowE(y, xs);
            bx0 = std::min(bx0, xs); bx1 = std::max(bx1, xe); by0 = std::min(by0, y); by1 = std::max(by1, y);
        });
        if (bx1 < 0) return;
        for (int ty0 = by0 / kTile; ty0 <= by1 / kTile; ++ty0) {
            double rowDelta = 0.0;
            const size_t roff = size_t(ty0) * tx;
            for (int tx0 = bx0 / kTile; tx0 <= bx1 / kTile; ++tx0) {
                double s = 0;
                const int ye = std::min(H, (ty0 + 1) * kTile), xe = std::min(W, (tx0 + 1) * kTile);
                for (int y = ty0 * kTile; y < ye; ++y) {
                    const size_t yoff = size_t(y) * W;
                    for (int x = tx0 * kTile; x < xe; ++x) s += px[yoff + x].e;
                }
                const double prev = tileErr[roff + tx0];
                tileErr[roff + tx0] = s;
                rowDelta += (s - prev);
            }
            rowErr[size_t(ty0)] += rowDelta;
            totalErr += rowDelta;
        }
        if (totalErr < 0.0) totalErr = 0.0;
    }

    Cand randomCand(float minS, float maxS) {
        int tcx, tcy;
        sampleTile(tcx, tcy);
        Cand c;
        c.cx = (tcx + rng.f()) * kTile; c.cy = (tcy + rng.f()) * kTile;
        c.cx = std::min(c.cx, float(W)); c.cy = std::min(c.cy, float(H));
        float lmin = std::log(minS), lmax = std::log(maxS);
        c.w = std::exp(rng.range(lmin, lmax)); c.h = std::exp(rng.range(lmin, lmax));
        c.rot = rng.f() < 0.2f ? 0.f : rng.range(0.f, 180.f);
        if (orientP > 0.f && orientBuilt) {
            const size_t k = size_t(tcy) * tx + tcx;
            const float coh = tileCoh[k];
            if (coh > 0.35f && rng.f() < orientP) {
                c.rot = tileAng[k] + rng.gauss() * 6.f;
                const float len = std::exp(rng.range(std::log(std::max(minS, maxS * 0.25f)), lmax));
                const float thick = std::exp(rng.range(lmin, std::log(std::max(minS * 1.01f, maxS * 0.3f))));
                c.w = len; c.h = std::min(thick, len);
            }
        }
        clipAxis(c);
        return c;
    }

    Cand mutate(const Cand& in, float amp) {
        Cand c = in;
        switch (rng.below(4)) {
            case 0: c.cx += rng.gauss() * amp; c.cy += rng.gauss() * amp; break;
            case 1: c.w = std::max(0.75f, c.w * std::exp(rng.gauss() * 0.25f)); break;
            case 2: c.h = std::max(0.75f, c.h * std::exp(rng.gauss() * 0.25f)); break;
            default: c.rot += rng.gauss() * 18.f; break;
        }
        c.cx = std::clamp(c.cx, 0.f, float(W)); c.cy = std::clamp(c.cy, 0.f, float(H));
        c.w = std::min(c.w, 2.f * L); c.h = std::min(c.h, 2.f * L);
        clipAxis(c);
        return c;
    }
};

inline Image compositeOnMean(const Image& src, int alphaThr, uint8_t& mr, uint8_t& mg, uint8_t& mb) {
    double r = 0, g = 0, b = 0; size_t n = 0;
    for (size_t i = 0; i < src.rgba.size(); i += 4)
        if (src.rgba[i + 3] >= alphaThr) { r += src.rgba[i]; g += src.rgba[i + 1]; b += src.rgba[i + 2]; ++n; }
    if (n) { r /= n; g /= n; b /= n; }
    mr = uint8_t(r + 0.5); mg = uint8_t(g + 0.5); mb = uint8_t(b + 0.5);
    Image o = src;
    for (size_t i = 0; i < o.rgba.size(); i += 4)
        if (o.rgba[i + 3] < alphaThr) { o.rgba[i] = mr; o.rgba[i + 1] = mg; o.rgba[i + 2] = mb; }
    for (size_t i = 3; i < o.rgba.size(); i += 4) o.rgba[i] = 255;
    return o;
}

inline void geoRasterSize(const Image& src, const Options& o, bool hybrid, int& W, int& H) {
    int cap = std::min(o.maxRaster, hybrid ? 512 : 384);
    if (!hybrid) {
        static const double kPix[4] = {8.0, 12.0, 18.0, 22.0};
        double k = kPix[std::clamp(o.quality, 0, 3)];
        double a = double(src.w) / src.h;
        double pixels = std::max(1024.0, double(o.budget) * k);
        int w = int(std::lround(std::sqrt(pixels * a))), h = int(std::lround(w / a));
        int side = std::max(w, h);
        if (side > cap) { double s = double(cap) / side; w = int(std::lround(w * s)); h = int(std::lround(h * s)); }
        W = std::clamp(w, 1, src.w); H = std::clamp(h, 1, src.h);
    } else {
        fitSize(src.w, src.h, cap, W, H);
    }
}

inline int effectiveQuality(const Options& o) {
    int q = std::clamp(o.quality, 0, 3);
    if (o.budget <= 3000 && q < 3) ++q;
    return q;
}

inline double hybridFractionFor(const Options& o) {
    return o.hybridFraction > 0 ? double(o.hybridFraction) : 0.30;
}

inline std::vector<Shape> geometrizeShapes(const Image& src, const Options& o, double hybridBase,
                                           Progress* prog, int& outW, int& outH, Image* targetOut = nullptr) {
    const bool hybrid = hybridBase > 0.0;
    int W, H; geoRasterSize(src, o, true, W, H);
    Image ras = resizeArea(src, W, H);
    uint8_t mr, mg, mb;
    Image target = compositeOnMean(ras, o.alphaThreshold, mr, mg, mb);
    outW = W; outH = H;
    const bool alphaImg = hasTransparency(ras, o.alphaThreshold);
    if (targetOut) *targetOut = alphaImg ? ras : target;
    const int budget = std::max(1, o.budget);
    const int quality = effectiveQuality(o);

    std::vector<Shape> shapes;
    Geo geo(target, o.seed);
    const float effOrient = o.orient > 0.f ? o.orient : 0.65f;
    const float effSizeFloor = o.sizeFloor > 0.f ? o.sizeFloor : 0.35f;
    geo.setSizeFloor(effSizeFloor);
    geo.setOrient(effOrient);
    if (alphaImg) {
        std::vector<uint8_t> valid(size_t(W) * H, 0);
        for (size_t i = 0; i < valid.size(); ++i) valid[i] = ras.rgba[i * 4 + 3] >= o.alphaThreshold ? 1 : 0;
        geo.setValid(valid);
    }
    int z0 = 1;
    {
        if (hybrid) {
            int b1 = std::max(1, int(budget * hybridBase));
            shapes = treeShapes(ras, b1, o.alphaThreshold, true, nullptr);
            for (auto& s : shapes) s.z = 0;
            Image base = renderShapes(shapes, W, H);
            if (!alphaImg && !isCancelled(prog) && computePsnr(target, base, 1) >= 34.0) {
                std::vector<Shape> full = treeShapes(ras, budget, o.alphaThreshold, true, nullptr);
                Image r = renderShapes(full, W, H);
                if (computePsnr(target, r, 1) >= 45.0) {
                    for (auto& s : full) s.z = 0;
                    report(prog, 1.f);
                    return full;
                }
            }
            geo.setCanvasImage(base, mr, mg, mb);
        } else if (alphaImg) {
            shapes = treeShapes(ras, std::max(1, int(budget * 0.45)), o.alphaThreshold, true, nullptr);
            for (auto& s : shapes) s.z = 0;
            Image base = renderShapes(shapes, W, H);
            geo.setCanvasImage(base, mr, mg, mb);
        } else {
            Shape bg; bg.cx = W * 0.5f; bg.cy = H * 0.5f; bg.w = float(W); bg.h = float(H); bg.rot = 0;
            bg.r = mr; bg.g = mg; bg.b = mb; bg.z = 0;
            shapes.push_back(bg);
            geo.setCanvasFlat(mr, mg, mb);
        }
        report(prog, 0.05f);
        auto extra = geo.run(budget - int(shapes.size()), z0, quality, prog, 0.05f, 0.65f, 0.6f, 100);
        shapes.insert(shapes.end(), extra.begin(), extra.end());
    }
    for (int round = 0; round < 3 && !isCancelled(prog); ++round) {
        refitVisible(shapes, target, 255, true);
        int freed = budget - int(shapes.size());
        if (freed < std::max(6, budget / 150)) break;
        int zNext = 1; for (auto const& s : shapes) zNext = std::max<int>(zNext, s.z + 1);
        if (zNext > 31000) break;
        Image canvas = renderShapes(shapes, W, H);
        geo.setCanvasImage(canvas, mr, mg, mb);
        auto extra = geo.run(freed, zNext, quality, prog, 0.70f + 0.10f * round, 0.10f, 0.45f, 100);
        shapes.insert(shapes.end(), extra.begin(), extra.end());
    }
    refitVisible(shapes, target, 255, true);
    if (int(shapes.size()) > budget) shapes.resize(size_t(budget));
    if (alphaImg && !isCancelled(prog) && int(shapes.size()) < budget) {
        std::vector<Shape> full = treeShapes(ras, budget, o.alphaThreshold, true, nullptr);
        for (auto& s2 : full) s2.z = 0;
        const double pa = computePsnr(ras, renderShapes(shapes, W, H), o.alphaThreshold);
        const double pb = computePsnr(ras, renderShapes(full, W, H), o.alphaThreshold);
        if (pb > pa) shapes = std::move(full);
    }
    return shapes;
}

} // namespace gdx
