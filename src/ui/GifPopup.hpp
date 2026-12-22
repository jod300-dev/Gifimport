#pragma once
#include <Geode/Geode.hpp>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "engine.hpp"
#include "gdexport.hpp"
#include "gifanim.hpp"
#include "calib.hpp"          // patron de calibracion (diagnostico)
#include "sheet.hpp"          // modo de diagnostico: hoja de frames sin triggers
#include "chanframes.hpp"     // colores en canales (sin HSV) para los metodos 1-17
#include "deltatree.hpp"     // metodos 18 (capas: fondo + rests + parches) y 19 (arbol de deltas)

using namespace geode::prelude;

// Ventana del importador de GIF (430x290):
//   izquierda: vista previa del frame 0 convertido + estado
//   derecha: metodo, objetos por frame, lado largo, frames maximos, gris
class GifPopup : public geode::Popup {
public:
    static GifPopup* create(EditorUI* editor);
    ~GifPopup();

protected:
    // Calculo del frame 0 (vista previa) en un hilo aparte
    struct PreviewJob {
        gdx::Progress prog;
        std::shared_ptr<const gdx::GifData> gif;
        int frameIdx = 0;
        gdx::Method method = gdx::Method::BSP;
        gdx::Options opt;
        int id = 0;
        gdx::Result result;
        gdx::GifPlan plan;                                   // metodo 18
        bool inkStable = false;                              // anti-ruido en los estilos 9-17
        int tol = 28, threads = 2;
        bool quick = false;                                  // vista previa rapida: solo unos frames repartidos
        int fullFrames = 0;
        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        std::shared_ptr<gdx::LayeredAnim> layered;           // metodo 18: capas completas (el result es el frame 0 montado)
        std::atomic<bool> done{false};
    };
    // Conversion de todos los frames (al pulsar Colocar)
    struct BuildJob {
        gdx::Progress prog;
        std::shared_ptr<const gdx::GifData> gif;
        gdx::GifPlan plan;
        gdx::Method method = gdx::Method::BSP;
        gdx::Options opt;
        int threads = 2;
        bool inkStable = false;                              // anti-ruido en los estilos 9-17
        int tol = 28;
        std::vector<gdx::Result> results;
        bool useCh = false;                                  // check "canales": sin HSV, canal 1 nunca, desde el 2
        int paletteK = 128;
        std::vector<std::array<uint8_t, 3>> palette;         // paleta comun (metodos 1-17)
        std::shared_ptr<gdx::LayeredAnim> layered;           // metodos 18-19
        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();   // inicio del calculo (informe de diagnostico)
        bool reused = false;                                 // las capas ya venian de la vista previa
        std::atomic<bool> done{false};
    };

    bool init(EditorUI* editor);

    void onPick(CCObject*);
    void onPlace(CCObject*);
    void onInfo(CCObject*);
    void onSettings(CCObject*);
    void onDumpUi(CCObject*);                                  // boton "UI" (ajuste "ui-dump"): guarda el volcado de la interfaz ahora mismo
    void onPrev(CCObject*) { stepMethod(-1); }
    void onNext(CCObject*) { stepMethod(+1); }
    void onPerFrameSlider(CCObject* sender);
    void onSizeSlider(CCObject* sender);
    void onFramesSlider(CCObject* sender);
    void onGray(CCObject*);
    void onChan(CCObject*);

    void stepMethod(int dir);
    void refreshLabels();
    void loadGifBytes(std::vector<uint8_t> const& bytes);
    void scheduleRecompute();
    void recompute(float = 0.f);
    void tick(float);
    void applyPreview(std::shared_ptr<PreviewJob> job);
    void finishBuild(std::shared_ptr<BuildJob> job);
    void saveDiagnostics(std::shared_ptr<BuildJob> const& job, gdx::GifExportParams const& p, std::string const& chain, std::string const& note);   // ajuste "save-report"
    void buildPreview();
    // --- diagnostico de la interfaz (ajustes "ui-dump", "ui-dump-auto", "ui-dump-scene") ---
    void dumpUi(std::string const& reason, bool manual);        // escribe ui_<fecha>_<motivo>.txt (+ _escena.txt) en <carpeta del mod>/ui-dumps/
    void autoDump(float);                                       // volcado automatico (con espera: la ventana se anima al abrir y el calculo cambia textos)
    void scheduleAutoDump(char const* reason, float delay);
    void refreshDumpButton();                                   // muestra/oculta el boton UI segun el ajuste
    std::string settingsText() const;                           // todos los ajustes del mod + estado de la ventana (informe y volcado)
    std::string uiStateText() const;                            // estado interno de la ventana: textos, sliders, checks, vista previa
    void setStatus(std::string const& a, std::string const& b = "", std::string const& note = "");

    // Indice del metodo 18 (capas) en la lista de la ventana: va despues de los 17 metodos de imagen.
    static constexpr int kLayeredIndex = int(gdx::Method::Ascii);      // 18: capas (fondo + rests + parches)
    static constexpr int kTreeIndex = kLayeredIndex + 1;               // 19: arbol de deltas
    bool layered() const { return m_method >= kLayeredIndex; }         // 18 y 19 comparten el flujo por capas
    bool treeMode() const { return m_method == kTreeIndex; }
    int lsaKind() const { return m_method > kTreeIndex ? m_method - kTreeIndex : 0; }   // 1..10 = metodos 20..29
    gdx::Method method() const { return layered() ? gdx::Method::BSP : gdx::Method(m_method); }
    gdx::LayeredOptions makeLayeredOptions() const;
    // v0.5.16 anti-ruido (ajuste "anti-noise"): 1-8 y 21/23/24/29 pasan al flujo por capas con fondo anclado; 9-17 fijan los trazos quietos.
    bool antiOn() const;
    bool anchored() const { return antiOn() && gdx::anti::anchorable(m_method + 1); }
    bool inkStable() const { return antiOn() && gdx::anti::stabilizable(m_method + 1); }
    bool useLayers() const { return layered() || anchored(); }
    int threadCount() const;
    std::string layeredKey() const;
    gdx::Options makeOptions(int perFrame) const;
    gdx::GdExportOptions makeExportOptions() const;
    gdx::GifPlan makePlan(int maxFrames = 0) const;                 // 0 = el del slider
    int effectivePerFrame(int frames) const;
    int lagReserve(int frames) const;                        // triggers que reserva el anti-lag / anti-kick (ajustes) en el presupuesto
    int maxTotal() const;
    int editorRoom() const;                                  // objetos que aun caben en el editor (limite de GD - los que ya hay)
    void startPlacement(std::string const& chain, size_t objectCount, std::string const& doneMsg);   // coloca por tandas (no congela ni revienta)
    CCPoint placementOrigin() const;
    int maxUsedGroup() const;

    EditorUI* m_editor = nullptr;
    std::shared_ptr<const gdx::GifData> m_gif;
    std::shared_ptr<const std::vector<uint8_t>> m_gifBytes;   // bytes del archivo GIF (se copian al informe de diagnostico)
    std::shared_ptr<PreviewJob> m_job;
    std::shared_ptr<BuildJob> m_build;
    int m_jobCounter = 0;
    std::shared_ptr<gdx::LayeredAnim> m_layered;   // metodo 18: capas calculadas por la vista previa (se reutilizan al colocar)
    gdx::GifPlan m_layeredPlan;
    std::string m_layeredKey;
    gdx::Result m_result;                 // frame 0 convertido (vista previa)
    bool m_hasResult = false;

    int m_quickFrames = 0, m_fullFrames = 0;   // vista previa rapida actual (0 = completa)
    int m_shownSecond = -1;                    // para refrescar el progreso de la vista previa una vez por segundo
    int m_method = 2;                     // 0..18 (17 = capas, 18 = arbol; BSP por defecto)
    int m_perFrame = 300;                 // objetos por frame
    int m_sizeU = 600;                    // lado largo, unidades GD
    int m_maxFrames = 40;                 // frames maximos a usar
    bool m_gray = false;
    bool m_chan = false;                  // colores en canales (sin HSV) en los 19 metodos; por defecto HSV
    int paletteSize() const;

    CCLabelBMFont* m_methodLabel = nullptr;
    CCLabelBMFont* m_descLabel = nullptr;
    CCLabelBMFont* m_perFrameValue = nullptr;
    CCLabelBMFont* m_sizeValue = nullptr;
    CCLabelBMFont* m_framesValue = nullptr;
    Slider* m_perFrameSlider = nullptr;
    Slider* m_sizeSlider = nullptr;
    Slider* m_framesSlider = nullptr;
    CCMenuItemToggler* m_chkGray = nullptr;
    CCMenuItemToggler* m_chkChan = nullptr;
    CCLabelBMFont* m_statA = nullptr;
    CCLabelBMFont* m_statB = nullptr;
    CCLabelBMFont* m_noteLabel = nullptr;
    CCNode* m_previewHolder = nullptr;
    CCMenuItemSpriteExtra* m_dumpBtn = nullptr;   // boton "UI"
    std::string m_dumpReason;                     // motivo del proximo volcado automatico
    std::string m_lastDesc;                       // ultima descripcion de metodo encajada (para no recalcularla al mover los sliders)
    CCSprite* m_preview = nullptr;
};
