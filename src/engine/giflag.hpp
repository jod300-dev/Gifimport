// ============================================================================
//  gdx :: ANTI-LAG por partes y ANTI-KICK para el GIF importer (comun a TODOS los metodos: planos 1-17, capas 18, arbol 19 y LSA 20-29)
//  Sin dependencias de Geode ni de gifanim.hpp (solo datos: se prueba en cualquier PC).
//
//  ANTI-LAG. Los grupos de objetos que se muestran y ocultan (frames, capas, parches...) se agrupan en PARTES de ~N objetos. Solo las partes que
//  se ven AHORA (o dentro de poco) estan cerca de la camara: las demas esperan lejos, fuera de juego, asi GD no recorre todos los objetos en
//  cada fotograma. Una parte entra con un Move instantaneo (-D) un rato ANTES de que se vea su primer frame (sus grupos siguen ocultos por
//  Alpha / Toggle) y vuelve a irse con otro Move (+D) un poco DESPUES de que se oculte su ultimo frame. Cada Move vive en su propio grupo, que
//  lanza el Spawn del bucle en su instante: los pasos de frames (y su segunda ejecucion de autocorreccion) NO se tocan.
//
//  Las partes se calculan sobre el HORARIO del bucle (una vuelta = plan.total): cada grupo dice en que frames se ve. Una parte esta "cerca"
//  mientras se ve alguno de sus grupos; si lo hace en varias rachas separadas, entra y sale una vez por racha (Move relativos y alternados:
//  siempre en pareja, asi que no hay deriva). Una parte que se ve casi todo el bucle (o un grupo que se ve en todos los frames) no se mueve.
//
//  ANTI-KICK. GD 2.2081 (PlayLayer::setupHasCompleted -> GJBaseGameLayer::shouldExitHackedLevel) cuenta los objetos de cada celda de 100 x 100 u
//  segun su posicion INICIAL (indice = trunc(pos * 0.01f), 0 si pos <= 0). Si la celda mas llena pasa de 8000 objetos -- de 4000 si las celdas
//  vacias son mas de 0.9 por cada celda con objetos -- te expulsa del nivel. Aqui se simula igual: se fuerzan las partes, cada una a una
//  distancia distinta (cuadricula en X e Y) y se hacen mas pequenas hasta que ninguna celda pase del maximo pedido.
// ============================================================================
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace gdx {

// Anti-lag: partes que esperan lejos y entran/salen con un Move instantaneo.
struct LagParams {
    bool enable = false;
    int chunkObjects = 25000;         // objetos por parte (una parte = grupos consecutivos hasta sumar al menos esto; ~1 frame = flujo continuo)
    double leadSeconds = 0.5;         // el Move de entrada va tanto tiempo ANTES del primer frame de la parte
    double guardSeconds = 0.15;       // el Move de salida va tanto tiempo DESPUES de que se oculte el ultimo frame de la parte
    double farDistance = 30000.0;     // unidades X a las que esperan (30000 = 1000 bloques; se agranda sola si el GIF es muy ancho)
    // Cada parte a una distancia DISTINTA (parte k a farDistance + k * farStep) en vez de todas juntas en el mismo sitio. El paso se reduce
    // solo para que ninguna parte pase de farMax.
    bool spread = false;
    double farStep = 30000.0;
    double farMax = 300000.0;
    bool grid2D = false;              // anti-kick: las partes esperan en una CUADRICULA en X e Y (no solo en una fila a la derecha)
    double farStepMinY = 0.0;         // separacion minima en Y entre filas de la cuadricula (alto de la imagen + margen)
    double farMaxY = 20000.0;         // altura maxima (u) de la cuadricula: si no cabe en filas, se ensancha en X
    double farStepMin = 0.0;          // separacion MINIMA entre partes con spread (anti-kick: ancho de la imagen + margen), aunque pase de farMax
    int objectIdMove = 901;
};

// Anti-kick (parametros; los pone la ventana a partir de los ajustes).
struct KickParams {
    bool on = false;
    double maxY = 20000.0;            // altura maxima (u) de la cuadricula de espera de las partes (por encima del origen)
    int safeCell = 1000;              // objetos por celda exigidos (el limite de GD es 4000 u 8000: margen grande por si GD cuenta mas de lo simulado)
    int maxChunks = 400;              // tope de partes (cada una cuesta 3 grupos)
    int minChunkObjects = 250;        // partes de, como minimo, estos objetos
    long extraPerCell = 16;           // triggers de la cadena que pueden caer en una celda (filas de triggers, Color triggers...)
};

// Resultado de la planificacion (para el mensaje final y los tests).
struct LagInfo {
    bool requested = false, active = false;
    int chunks = 0;
    long moveTriggers = 0;            // Move triggers (2 por parte)
    long extraTriggers = 0;           // TODOS los triggers que suma el anti-lag (Spawn de entrada / salida + Move)
    int extraGroups = 0;              // grupos que usa (3 por parte: grupo de la parte + grupo del Move de entrada + grupo del Move de salida)
    int firstGroup = 0;               // primer grupo que usa el anti-lag
    double farDist = 0;
    std::vector<long> partObjects;    // objetos de cada parte (para el mensaje final)
    int fixedParts = 0;               // partes que se ven casi todo el bucle y no se mueven (no ahorran nada)
    int wantedParts = 0;              // partes que salian segun "objetos por parte" (las que de verdad se alejan son `chunks`; la diferencia son `fixedParts`)
    long movableObjects = 0;          // objetos que se reparten en partes (los que se pueden alejar)
    long startNearObjects = 0;        // objetos que quedan cerca del origen al COLOCAR (fijos + partes que se ven en el frame 0)
    std::vector<double> partOffX, partOffY;   // desplazamiento con que se COLOCA cada parte (0 si se coloca cerca): posicion real = posicion en el frame + este valor
    int maxNearParts = 0;             // maximo de partes cerca de la camara a la vez (a lo largo de la vuelta)
    long maxNearObjects = 0;          // y objetos de esas partes en el peor instante
    int startMoves = 0;               // Spawn de arranque que traen su parte al instante 0 (partes cerca al empezar el bucle pero colocadas lejos)
    long fixedObjects = 0;            // objetos que NO se pueden alejar (se ven todo el bucle, fondo, base...) o que estan en partes fijas
    std::string note;                 // por que no se aplico (si se pidio y no se pudo)
    // Anti-kick: resultado de la simulacion de las celdas de 100x100 u (la colocacion INICIAL, la que mira GD al cargar)
    bool kickOn = false, kickOk = true;
    long kickMaxCell = 0;             // objetos de la celda mas llena
    int kickLimit = 0;                // limite que aplicaria GD con la proporcion de celdas vacias simulada (8000 o 4000)
    int kickSafe = 0;                 // limite que se exige (con margen)
    int kickChunkObjects = 0;         // objetos por parte con los que se cumplio
    double kickEmptyRatio = 0;        // celdas vacias / celdas con objetos (si pasa de 0.9 el limite de GD baja a 4000)
    std::string kickNote;
};

namespace lag {

// ---------------------------------------------------------------------------------------------------------------------------------
//  Celdas de 100 x 100 u
// ---------------------------------------------------------------------------------------------------------------------------------
inline int secIdx(double v) { if (!(v > 0.0)) return 0; if (v > 1e7) v = 1e7; return int(v * double(0.01f)); }

// Posiciones (clave 2 y 3) de los objetos de una cadena de nivel.
inline void parseXY(const std::string& s, std::vector<float>& xs, std::vector<float>& ys) {
    const size_t n = s.size(); size_t i = 0; double x = 0, y = 0; bool hx = false, hy = false;
    while (i < n) {
        const size_t c = s.find(',', i); if (c == std::string::npos) break;
        size_t e = s.find_first_of(",;", c + 1); if (e == std::string::npos) e = n;
        const size_t kl = c - i;
        if (kl == 1 && s[i] == '2') { x = std::strtod(s.c_str() + c + 1, nullptr); hx = true; }
        else if (kl == 1 && s[i] == '3') { y = std::strtod(s.c_str() + c + 1, nullptr); hy = true; }
        if (e < n && s[e] == ';') { if (hx && hy) { xs.push_back(float(x)); ys.push_back(float(y)); } hx = hy = false; }
        i = e + 1;
    }
    if (hx && hy) { xs.push_back(float(x)); ys.push_back(float(y)); }          // ultimo objeto sin ';' final
}

struct CellStats { long maxCell = 0; double ratio = 0; int limit = 8000; };

// Una lista de posiciones con el desplazamiento inicial (X, Y) con el que se colocan.
struct Placed { const std::vector<float>* xs; const std::vector<float>* ys; double dx, dy; };
inline CellStats cellStats(const std::vector<Placed>& placed, long extra) {
    std::unordered_map<unsigned long long, int> cnt;
    for (const Placed& p : placed) {
        const auto& X = *p.xs; const auto& Y = *p.ys;
        for (size_t i = 0; i < X.size() && i < Y.size(); ++i)
            ++cnt[(static_cast<unsigned long long>(secIdx(double(X[i]) + p.dx)) << 32) | static_cast<unsigned int>(secIdx(double(Y[i]) + p.dy))];
    }
    CellStats st;
    std::unordered_map<int, std::pair<int, int>> col;                       // columna -> (cy maximo, celdas ocupadas)
    for (auto& kv : cnt) {
        st.maxCell = std::max<long>(st.maxCell, kv.second);
        auto& c = col[int(kv.first >> 32)];
        c.first = std::max(c.first, int(kv.first & 0xffffffffu)); ++c.second;
    }
    long zeros = 0, occ = 0;
    for (auto& kv : col) { zeros += long(kv.second.first) + 1 - kv.second.second; occ += kv.second.second; }
    st.ratio = occ > 0 ? double(zeros) / double(occ) : 0.0;
    st.limit = st.ratio > 0.9 ? 4000 : 8000;
    st.maxCell += extra;
    return st;
}

// ---------------------------------------------------------------------------------------------------------------------------------
//  Planificacion de partes
// ---------------------------------------------------------------------------------------------------------------------------------
struct Item {                         // un grupo de objetos que se muestra / oculta
    size_t objs = 0;
    std::vector<char> vis;            // por frame: 1 si se ve en ese frame. Vacio = siempre cerca (objetos fijos o sin grupo)
    std::vector<float> xs, ys;        // posiciones iniciales de sus objetos (solo con anti-kick)
};

struct Timing {                       // horario de UNA vuelta del bucle
    std::vector<double> t0, dur;      // inicio y duracion de cada frame (s)
    double total = 0;                 // duracion de la vuelta
    int N() const { return int(t0.size()); }
};

struct Ev { double t; int part; bool in; };      // Spawn del Move de entrada (in) o de salida de una parte, t segundos despues de empezar la vuelta

struct Plan {
    bool active = false;
    std::string note;
    int parts = 0;
    std::vector<int> partOf;          // por item: parte (0..parts-1) o -1 (fijo: nunca se mueve)
    std::vector<char> startsNear;     // por parte: al empezar cada vuelta (en regimen) esta cerca
    std::vector<char> placedNear;     // por parte: se COLOCA cerca del origen (solo si se ve en el frame 0 y no hay anti-kick); las demas se colocan lejos
    std::vector<int> startIn;         // partes que empiezan cerca pero se colocan lejos: un Spawn de arranque lanza su Move de entrada en t = 0
    std::vector<double> farX, farY;   // por parte: desplazamiento de espera
    std::vector<Ev> ev;               // ordenados por t
    std::vector<long> partObjs;       // objetos de cada parte
    int fixedParts = 0;               // partes que no se pueden alejar (se ven casi todo el bucle)
    int wantedParts = 0;              // partes pedidas por el reparto (antes de descartar las que no caben en el bucle)
    int maxNearParts = 0; long maxNearObjs = 0;   // pico de partes (y de objetos) cerca de la camara a la vez
    long movableObjs = 0;             // objetos de los grupos que se repartieron en partes
    long fixedObjs = 0;               // objetos que se quedan cerca de la camara todo el bucle
    double farDist = 0;
};

namespace detail {
struct Run { int a, b; };            // frames a..b (cierra por el final del bucle) ambos incluidos
inline std::vector<Run> runsOf(const std::vector<char>& need) {
    const int N = int(need.size()); std::vector<Run> r;
    for (int f = 0; f < N; ++f) if (need[size_t(f)] && !need[size_t((f + N - 1) % N)]) {
        int g = f; while (need[size_t((g + 1) % N)] && (g + 1) % N != f) g = (g + 1) % N;
        r.push_back({f, g});
    }
    return r;
}
inline double runStart(const Timing& tm, const Run& r) { return tm.t0[size_t(r.a)]; }
inline double runEnd(const Timing& tm, const Run& r) { return tm.t0[size_t(r.b)] + tm.dur[size_t(r.b)]; }
} // namespace detail

// Reparte los pesos `w` (objetos de cada grupo, ya en orden) en EXACTAMENTE K partes contiguas lo mas parejas posible: minimiza la suma de
// (objetos de la parte - total / K)^2 (un grupo nunca se parte). Devuelve el indice de parte de cada grupo, o vacio si no hay reparto (K > grupos).
// Programacion dinamica con ventana: una parte no se estira a mas de ~1,7 veces lo ideal (salvo un grupo suelto, que puede ser mas grande).
inline std::vector<int> balancedParts(const std::vector<size_t>& w, size_t K) {
    const size_t M = w.size();
    std::vector<int> out;
    if (K < 1 || K > M) return out;
    std::vector<double> S(M + 1, 0.0);
    for (size_t i = 0; i < M; ++i) S[i + 1] = S[i] + double(w[i]);
    const double T = S[M] / double(K), win = 1.7 * T;
    const double INF = 1e300;
    std::vector<std::vector<double>> f(K + 1, std::vector<double>(M + 1, INF));
    std::vector<std::vector<int>> from(K + 1, std::vector<int>(M + 1, -1));
    f[0][0] = 0.0;
    for (size_t k = 1; k <= K; ++k) {
        for (size_t j = k; j <= M; ++j) {                       // las partes 1..k cubren los grupos 0..j-1
            for (size_t i = j; i-- > k - 1;) {                  // la parte k = grupos i..j-1
                const double sum = S[j] - S[i];
                if (j - i > 1 && sum > win) break;              // ventana (un grupo suelto siempre vale)
                if (f[k - 1][i] >= INF) continue;
                const double c = f[k - 1][i] + (sum - T) * (sum - T);
                if (c < f[k][j]) { f[k][j] = c; from[k][j] = int(i); }
            }
        }
    }
    if (f[K][M] >= INF) return out;
    out.assign(M, 0);
    size_t j = M;
    for (size_t k = K; k >= 1; --k) {
        const size_t i = size_t(from[k][j]);
        for (size_t g = i; g < j; ++g) out[g] = int(k - 1);
        j = i;
    }
    return out;
}

// Agrupa los items en partes y calcula cuando entra y sale cada una. `chunkObjects` = objetos por parte (anti-kick lo va reduciendo).
inline Plan planPartsOrd(const std::vector<Item>& items, const Timing& tm, const LagParams& lp, int chunkObjects, double imageWidthUnits, int ord) {
    Plan pl;
    const int N = tm.N(), M = int(items.size());
    pl.partOf.assign(size_t(M), -1);
    if (!lp.enable) { pl.note = "desactivado"; return pl; }
    if (N < 2 || tm.total < 0.3) { pl.note = "el GIF dura muy poco (menos de 0,3 s)"; return pl; }
    double lead = std::max(0.05, lp.leadSeconds), guard = std::max(0.05, lp.guardSeconds);
    // BUCLES CORTOS: con un bucle de menos de ~1,6 s la entrada (0,5 s) + la salida (0,15 s) ocupaban casi todo el bucle y TODAS las partes se
    // descartaban en silencio ("se ven casi todo el bucle"), da igual lo que pusieras en "objetos por parte". Ahora se encogen a como mucho el 40 %
    // del bucle (minimos 0,08 s y 0,05 s: GD necesita unos fotogramas para ejecutar el Move antes de que se vea / se oculte el frame).
    if (lead + guard > 0.40 * tm.total) {
        const double sc = (0.40 * tm.total) / (lead + guard);
        lead = std::max(0.08, lead * sc); guard = std::max(0.05, guard * sc);
    }
    const double awayMin = std::max(0.08, 0.15 * tm.total);       // una parte esta lejos, como minimo, este tiempo por vuelta (para que el Move de salida y el de entrada no se pisen)

    // items movibles: se ven en algun frame pero no en todos. Se ordenan por el frame en que EMPIEZA su racha mas compacta
    // (justo despues del hueco mas grande del bucle).
    struct Mv { int item; int start; double key = 0; };
    std::vector<Mv> mv;
    for (int i = 0; i < M; ++i) {
        const auto& v = items[size_t(i)].vis;
        if (int(v.size()) != N) continue;
        int cnt = 0; for (char c : v) cnt += c ? 1 : 0;
        if (cnt == 0 || cnt == N) continue;
        int bestGap = -1, start = 0;                              // hueco = frames consecutivos en que NO se ve
        for (int f = 0; f < N; ++f) if (v[size_t(f)] && !v[size_t((f + N - 1) % N)]) {
            int g = (f + N - 1) % N, len = 0; while (!v[size_t(g)]) { ++len; g = (g + N - 1) % N; }
            if (len > bestGap) { bestGap = len; start = f; }
        }
        int last = 0; for (int d = 0; d < N; ++d) if (v[size_t((start + d) % N)]) last = d;   // hasta donde llega (desde su inicio) lo que se ve
        // ord 0: por el frame en que empieza; 1: por el frame en que acaba; 2: por la mitad. Los items de capas que se acumulan se ven desde su
        // inicio hasta el final de su rama: agruparlos por fin (o por la mitad) deja menos partes cerca a la vez que agruparlos solo por inicio.
        mv.push_back({i, start, ord == 0 ? double(start) : ord == 1 ? double(start + last) : double(start) + 0.5 * double(last)});
    }
    if (mv.empty()) { pl.note = "todos los grupos se ven durante todo el bucle"; return pl; }
    std::stable_sort(mv.begin(), mv.end(), [](const Mv& a, const Mv& b) { return a.key < b.key; });

    // partes: grupos consecutivos (por inicio de su racha), repartidos de forma EQUILIBRADA en K = total / chunkObjects partes (un grupo / frame
    // nunca se parte: cada parte se pasa o se queda corta unos pocos objetos, lo que haga falta para no cortar un frame). 32000 objetos con
    // chunkObjects = 8000 -> 4 partes de ~8000. Con un resto menor de un cuarto de parte, el resto se reparte entre las demas (no sale una parte enana).
    // El reparto es EXACTO (programacion dinamica: partes lo mas parejas posible), y si por culpa de un frame grande alguna parte se pasa mas de un
    // 25 % del limite se prueba con una parte mas (mientras eso la acerque al limite).
    const size_t target = size_t(std::max(1, chunkObjects));
    size_t totalObjs = 0, allObjs = 0, biggest = 0;
    for (const Mv& m : mv) { const size_t o = items[size_t(m.item)].objs; totalObjs += o; biggest = std::max(biggest, o); }
    for (const auto& it : items) allObjs += it.objs;
    const double q = double(totalObjs) / double(target);
    size_t K0 = size_t(std::floor(q)); if (q - double(K0) >= 0.25) ++K0; if (K0 < 1) K0 = 1;
    K0 = std::min(K0, mv.size());
    std::vector<size_t> wts; for (const Mv& m : mv) wts.push_back(items[size_t(m.item)].objs);
    std::vector<int> cut = balancedParts(wts, K0);
    auto maxPart = [&](const std::vector<int>& c, size_t K) { std::vector<size_t> sm(K, 0); for (size_t g = 0; g < c.size(); ++g) sm[size_t(c[g])] += wts[g]; return *std::max_element(sm.begin(), sm.end()); };
    size_t Kuse = K0;
    if (!cut.empty()) {
        for (int guardK = 0; guardK < 12 && Kuse < mv.size(); ++guardK) {
            const size_t mx = maxPart(cut, Kuse);
            if (double(mx) <= 1.25 * double(target) || mx <= biggest) break;              // dentro de lo razonable, o ya es un solo frame
            std::vector<int> c2 = balancedParts(wts, Kuse + 1);
            if (c2.empty() || maxPart(c2, Kuse + 1) >= mx) break;
            cut = std::move(c2); ++Kuse;
        }
    }
    if (cut.empty() && K0 >= 2) {                                                             // (no deberia pasar) reparto simple por orden
        cut.assign(wts.size(), 0); size_t cum = 0;
        for (size_t g = 0; g < wts.size(); ++g) { const size_t k = std::min(K0 - 1, size_t(double(cum) * double(K0) / double(totalObjs))); cut[g] = int(k); cum += wts[g]; }
        Kuse = K0;
    }
    pl.wantedParts = int(Kuse); pl.movableObjs = long(totalObjs); pl.fixedObjs = long(allObjs - totalObjs);
    if (cut.empty() || Kuse < 2) { pl.note = "todo el GIF cabe en una sola parte (baja \"objetos por parte\")"; return pl; }
    std::vector<std::vector<int>> parts(Kuse);
    for (size_t g = 0; g < cut.size(); ++g) parts[size_t(cut[g])].push_back(mv[g].item);

    // rachas de cada parte y eventos
    struct Built { std::vector<int> items; std::vector<Ev> ev; bool near0 = false; };
    std::vector<Built> built;
    int tooBusy = 0;
    for (auto& grp : parts) {
        std::vector<char> need(size_t(N), 0);
        for (int it : grp) for (int f = 0; f < N; ++f) if (items[size_t(it)].vis[size_t(f)]) need[size_t(f)] = 1;
        std::vector<detail::Run> runs;
        // ENTRADA / SALIDA de cada parte, como en el Video Importer: la parte entra justo antes de su primer frame y sale en cuanto su ultimo frame
        // ya esta oculto, asi hay UNA sola parte cerca de la camara (dos, un instante, al pasar de una a la siguiente). La anticipacion del ajuste es un
        // MAXIMO: con partes cortas (un GIF de 3 s en 8 partes dura 0,4 s cada una) 0,5 s de anticipacion dejaba 3 partes amontonadas cerca; ahora la
        // anticipacion es como mucho 1/4 de lo que dura la racha (min. 0,08 s) y la salida como mucho 1/7 (min. 0,05 s).
        auto leadGuard = [&](const std::vector<detail::Run>& rs, double& Lx, double& Gx) {
            double rt = 0; for (auto& r : rs) { double d = detail::runEnd(tm, r) - detail::runStart(tm, r); if (d < 0) d += tm.total; rt += d; }
            const double avg = rs.empty() ? 0.0 : rt / double(rs.size());
            Lx = std::max(0.08, std::min(lead, 0.25 * avg)); Gx = std::max(0.05, std::min(guard, 0.15 * avg));
        };
        double L = lead, G = guard;
        for (int guardIt = 0; guardIt <= N; ++guardIt) {          // une las rachas separadas por un hueco menor que entrada + salida (+ margen)
            runs = detail::runsOf(need);
            const int R = int(runs.size());
            leadGuard(runs, L, G);
            if (R < 2) break;
            const double minGapNow = L + G + 0.05;
            bool merged = false;
            for (int i = 0; i < R && !merged; ++i) {
                const detail::Run& r1 = runs[size_t(i)]; const detail::Run& r2 = runs[size_t((i + 1) % R)];
                double gap = detail::runStart(tm, r2) - detail::runEnd(tm, r1); if (gap < 0) gap += tm.total;
                if (gap < minGapNow) { for (int f = (r1.b + 1) % N; f != r2.a; f = (f + 1) % N) need[size_t(f)] = 1; merged = true; }
            }
            if (!merged) break;
        }
        runs = detail::runsOf(need);
        leadGuard(runs, L, G);
        int cnt = 0; for (char c : need) cnt += c ? 1 : 0;
        double runTime = 0;
        for (auto& r : runs) { double d = detail::runEnd(tm, r) - detail::runStart(tm, r); if (d < 0) d += tm.total; runTime += d; }
        if (runs.empty() || cnt == N) { ++tooBusy; continue; }                                  // se ve en todos los frames: no se puede alejar
        // si con la entrada y la salida la parte pasa de ~85 % del bucle (GIF corto) se acortan (no menos de 0,08 y 0,05 s) en vez de descartar la parte
        {
            const double room = tm.total - awayMin - runTime, want = double(runs.size()) * (L + G);
            if (want > room) { const double sc = std::max(0.0, room) / want; L = std::max(0.08, L * sc); G = std::max(0.05, G * sc); }
        }
        if (runTime + double(runs.size()) * (L + G) > tm.total - awayMin + 1e-9) { ++tooBusy; continue; }  // ni acortando cabe entrada + salida: se ve casi todo el bucle
        Built b; b.items = grp;
        for (auto& r : runs) {
            double tin = detail::runStart(tm, r) - L, tout = detail::runEnd(tm, r) + G;
            if (tin < 0) tin += tm.total;                                                  // entra al final de la vuelta anterior
            if (tin >= tm.total) tin -= tm.total;
            if (tout >= tm.total) tout -= tm.total;                                         // sale al principio de la vuelta siguiente
            b.ev.push_back({tin, 0, true}); b.ev.push_back({tout, 0, false});
        }
        std::stable_sort(b.ev.begin(), b.ev.end(), [](const Ev& a, const Ev& c) { return a.t < c.t; });
        b.near0 = b.ev.back().in;                                                           // el ultimo evento de la vuelta fue una ENTRADA: empieza cerca
        built.push_back(std::move(b));
    }
    if (built.empty()) { pl.note = tooBusy ? "todas las partes se ven casi todo el bucle (el GIF es muy corto para repartirlo)" : "sin partes"; return pl; }

    const int K = int(built.size());
    pl.parts = K; pl.fixedParts = tooBusy;
    for (int k = 0; k < K; ++k) {
        for (int it : built[size_t(k)].items) pl.partOf[size_t(it)] = k;
        pl.startsNear.push_back(built[size_t(k)].near0 ? 1 : 0);
        {   // se ve algo de esta parte en el frame 0? -> se coloca cerca; si no, se coloca lejos y un Spawn de arranque la trae en t = 0
            bool v0 = false; for (int it : built[size_t(k)].items) if (!items[size_t(it)].vis.empty() && items[size_t(it)].vis[0]) v0 = true;
            const bool placeNear = built[size_t(k)].near0 && v0;   // la parte del frame 0 SIEMPRE se coloca cerca (tambien con anti-kick): sus primeros frames se ven desde el instante 0, sin depender de un Move
            pl.placedNear.push_back(placeNear ? 1 : 0);
            if (built[size_t(k)].near0 && !placeNear) pl.startIn.push_back(k);
        }
        { long o = 0; for (int it : built[size_t(k)].items) o += long(items[size_t(it)].objs); pl.partObjs.push_back(o); }
        for (Ev e : built[size_t(k)].ev) { e.part = k; pl.ev.push_back(e); }
    }
    std::stable_sort(pl.ev.begin(), pl.ev.end(), [](const Ev& a, const Ev& b) { return a.t < b.t; });
    {   // pico de partes cerca a la vez: estado al empezar la vuelta (startsNear) y barrido de las entradas / salidas
        std::vector<char> nr(size_t(K), 0); int cntN = 0; long ob = 0;
        for (int k = 0; k < K; ++k) if (pl.startsNear[size_t(k)]) { nr[size_t(k)] = 1; ++cntN; ob += pl.partObjs[size_t(k)]; }
        pl.maxNearParts = cntN; pl.maxNearObjs = ob;
        for (const Ev& e : pl.ev) {
            const size_t k = size_t(e.part);
            if (e.in && !nr[k]) { nr[k] = 1; ++cntN; ob += pl.partObjs[k]; } else if (!e.in && nr[k]) { nr[k] = 0; --cntN; ob -= pl.partObjs[k]; }
            pl.maxNearParts = std::max(pl.maxNearParts, cntN); pl.maxNearObjs = std::max(pl.maxNearObjs, ob);
        }
    }

    // distancias de espera
    const double base = std::max(lp.farDistance, 2.0 * imageWidthUnits + 1500.0);
    double stepU = 0.0;
    if (lp.spread && K > 1) {
        stepU = std::max(0.0, lp.farStep);
        if (lp.farMax > base) stepU = std::min(stepU, (lp.farMax - base) / double(K - 1));   // la ultima parte no pasa de farMax
        else stepU = 0.0;
        if (lp.farStepMin > 0.0) {                                                              // anti-kick: las partes NUNCA se pisan (mas lejos que farMax si hace falta, hasta 1.5 M)
            stepU = std::max(stepU, lp.farStepMin);
            if (base + double(K - 1) * stepU > 1500000.0) stepU = std::max(0.0, (1500000.0 - base) / double(K - 1));
        }
    }
    if (lp.grid2D && K > 1) {
        // cuadricula: columnas a la derecha (desde `base`) y filas hacia arriba; ninguna celda de espera se comparte ni se pisa con otra parte
        const double sx = std::max(1.0, lp.farStepMin), sy = std::max(1.0, lp.farStepMinY);
        const long maxRows = std::max(1L, long(std::floor(lp.farMaxY / sy)));
        long cols = std::max(1L, long(std::ceil(std::sqrt(double(K) * sy / sx))));
        cols = std::max(cols, (long(K) + maxRows - 1) / maxRows);
        for (int k = 0; k < K; ++k) {
            pl.farX.push_back(base + double(long(k) % cols) * sx);
            pl.farY.push_back(double(long(k) / cols) * sy);
        }
    } else {
        for (int k = 0; k < K; ++k) { pl.farX.push_back(base + double(k) * stepU); pl.farY.push_back(0.0); }
    }
    pl.farDist = *std::max_element(pl.farX.begin(), pl.farX.end());
    { long moved = 0; for (long o : pl.partObjs) moved += o; pl.fixedObjs = long(allObjs) - moved; pl.movableObjs = moved; }   // fijos = todo lo que NO se aleja
    pl.active = true;
    return pl;
}

// Planifica las partes probando tres ordenes de los grupos (por inicio, por fin, por la mitad de su racha) y se queda con el que deja MENOS objetos
// cerca de la camara a la vez (partes en curso + fijos). Con frames planos (cada frame se ve una sola vez) los tres dan lo mismo y solo se prueba el primero.
inline Plan planParts(const std::vector<Item>& items, const Timing& tm, const LagParams& lp, int chunkObjects, double imageWidthUnits) {
    Plan best = planPartsOrd(items, tm, lp, chunkObjects, imageWidthUnits, 0);
    if (!best.active || best.maxNearParts <= 2) return best;
    auto load = [](const Plan& q) { return q.maxNearObjs + q.fixedObjs; };
    for (int ord = 1; ord <= 2; ++ord) {
        Plan c = planPartsOrd(items, tm, lp, chunkObjects, imageWidthUnits, ord);
        if (c.active && (load(c) < load(best) || (load(c) == load(best) && c.fixedParts < best.fixedParts))) best = std::move(c);
    }
    return best;
}

// ---------------------------------------------------------------------------------------------------------------------------------
//  Planificacion completa: anti-lag + anti-kick
// ---------------------------------------------------------------------------------------------------------------------------------
struct Result { Plan plan; LagParams lp; LagInfo info; };

// Desplazamiento inicial de cada item segun el plan (las partes que empiezan cerca no se mueven).
inline std::vector<Placed> placedOf(const std::vector<Item>& items, const Plan& pl) {
    std::vector<Placed> v;
    for (size_t i = 0; i < items.size(); ++i) {
        const int k = i < pl.partOf.size() ? pl.partOf[i] : -1;
        double dx = 0, dy = 0;
        if (pl.active && k >= 0 && !pl.placedNear[size_t(k)]) { dx = pl.farX[size_t(k)]; dy = pl.farY[size_t(k)]; }
        v.push_back({&items[i].xs, &items[i].ys, dx, dy});
    }
    return v;
}

// `groupsFixed` = primer grupo libre para las partes (para no pasarse de 9999 grupos: cada parte gasta 3).
inline Result planAll(const std::vector<Item>& items, const Timing& tm, const LagParams& lp0, const KickParams& kick, double imageWidthUnits, long groupsFixed) {
    Result R; R.lp = lp0;
    LagParams& lp = R.lp;
    LagInfo& li = R.info;
    if (kick.on) { lp.enable = true; lp.spread = true; }           // anti-kick: las partes lejanas no se apilan en un mismo sitio
    li.requested = lp.enable; li.kickOn = kick.on;
    if (!lp.enable) { R.plan.partOf.assign(items.size(), -1); R.plan.note = "desactivado"; return R; }

    std::vector<Placed> origin;                                     // todo en el origen (sin partes)
    for (auto& it : items) origin.push_back({&it.xs, &it.ys, 0.0, 0.0});
    int chunk = lp.chunkObjects, applied = lp.chunkObjects;         // chunk = talla que se prueba; applied = talla del plan que de verdad se usa
    if (kick.on) {
        // ancho / alto reales ocupados por la imagen -> separacion entre partes (media imagen de aire, minimo 1000 u)
        double mnx = 1e18, mxx = -1e18, mny = 1e18, mxy = -1e18;
        for (auto& it : items) {
            for (float x : it.xs) { mnx = std::min(mnx, double(x)); mxx = std::max(mxx, double(x)); }
            for (float y : it.ys) { mny = std::min(mny, double(y)); mxy = std::max(mxy, double(y)); }
        }
        const double wImg = mxx > mnx ? mxx - mnx : 0.0, hImg = mxy > mny ? mxy - mny : 0.0;
        lp.farStepMin = wImg + std::max(1000.0, 0.5 * wImg);
        lp.farStepMinY = hImg + std::max(1000.0, 0.5 * hImg);
        lp.farMaxY = kick.maxY;
        lp.grid2D = true;                                           // las partes esperan en una cuadricula X e Y
    }
    R.plan = planParts(items, tm, lp, chunk, imageWidthUnits);
    if (kick.on) {
        CellStats st = cellStats(placedOf(items, R.plan), kick.extraPerCell);
        // mas partes con menos objetos cada una (y cada una mas lejos de las demas) hasta que ninguna celda pase del limite exigido;
        // tambien cuando el plan inicial no podia partir el GIF (una sola parte): se prueba con partes mas pequenas
        for (int it = 0; it < 14 && st.maxCell > kick.safeCell && chunk > kick.minChunkObjects; ++it) {
            const int nc = std::max(kick.minChunkObjects, chunk / 2);
            Plan c2 = planParts(items, tm, lp, nc, imageWidthUnits);
            chunk = nc;
            if (!c2.active) continue;                                                           // con esta talla no sale un plan: se sigue con partes mas pequenas
            if (c2.parts > kick.maxChunks) break;                                               // demasiadas partes (grupos y triggers)
            if (groupsFixed + 3L * long(c2.parts) > 9990) break;                                // no quedan grupos para tantas partes
            R.plan = std::move(c2); applied = nc;
            st = cellStats(placedOf(items, R.plan), kick.extraPerCell);
        }
        li.kickMaxCell = st.maxCell; li.kickLimit = st.limit; li.kickEmptyRatio = st.ratio; li.kickSafe = kick.safeCell;
        li.kickChunkObjects = R.plan.active ? applied : 0;
        li.kickOk = st.maxCell <= kick.safeCell;
        if (!R.plan.active) li.kickNote = "no se pudo repartir en partes (" + R.plan.note + ")";
        else if (!li.kickOk) li.kickNote = "ni con partes de " + std::to_string(applied) + " objetos baja de " + std::to_string(kick.safeCell) + " por celda";
    }
    li.active = R.plan.active; li.note = R.plan.note; li.chunks = R.plan.parts; li.farDist = R.plan.farDist; li.partObjects = R.plan.partObjs; li.fixedParts = R.plan.fixedParts;
    li.wantedParts = R.plan.wantedParts; li.movableObjects = R.plan.movableObjs; li.fixedObjects = R.plan.fixedObjs;
    if (R.plan.active) {
        for (size_t k = 0; k < R.plan.partObjs.size(); ++k) {
            const bool nr = R.plan.placedNear[k] != 0;
            li.partOffX.push_back(nr ? 0.0 : R.plan.farX[k]); li.partOffY.push_back(nr ? 0.0 : R.plan.farY[k]);
        }
        li.startMoves = int(R.plan.startIn.size()); li.maxNearParts = R.plan.maxNearParts; li.maxNearObjects = R.plan.maxNearObjs;
        long nearObjs = R.plan.fixedObjs; for (size_t k = 0; k < R.plan.partObjs.size(); ++k) if (R.plan.placedNear[k]) nearObjs += R.plan.partObjs[k];
        li.startNearObjects = nearObjs;
    }
    R.lp.chunkObjects = applied;
    return R;
}

} // namespace lag
} // namespace gdx
