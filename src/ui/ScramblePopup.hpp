#pragma once
#include <Geode/Geode.hpp>
#include "GifManifest.hpp"

using namespace geode::prelude;

// Ventana "Desorden": reparte AL AZAR todos los objetos del ultimo GIF en 10 partes lejanas y pone debajo del GIF 10 Move triggers con "Touch trigger"
// que las devuelven a su sitio cuando el cubo los toca (ver src/engine/scramble.hpp). "Restaurar" deshace el desorden en el editor.
// Zona y Partes siguen funcionando con el GIF desordenado: el manifiesto (GifManifest.hpp) guarda los desplazamientos.
class ScramblePopup : public geode::Popup {
public:
    static ScramblePopup* create();

protected:
    bool init();
    void onScramble(CCObject*);
    void onRestore(CCObject*);
    void refreshState();

    CCLabelBMFont* m_state = nullptr;
};
