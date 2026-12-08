#pragma once
#include <Geode/Geode.hpp>
#include <string>
#include <vector>

using namespace geode::prelude;

// Ventana "Partes": selecciona en el editor los objetos de una o varias PARTES del anti-lag (todos los frames / capas de esa parte, tambien los que
// esperan lejos) IGNORANDO los triggers. Usa los datos de la ultima colocacion con anti-lag (primer grupo y numero de partes): los objetos de la
// parte k llevan el grupo  primerGrupo + 3 k.
class PartsPopup : public geode::Popup {
public:
    static PartsPopup* create();

protected:
    bool init();
    void onPrev(CCObject*) { step(-1); }
    void onNext(CCObject*) { step(+1); }
    void onSelect(CCObject*) { apply(false, false); }
    void onAdd(CCObject*) { apply(true, false); }
    void onAll(CCObject*) { apply(false, true); }
    void step(int dir);
    void refresh();
    void apply(bool add, bool all);

    int m_first = 0;                    // primer grupo del anti-lag de la ultima colocacion
    int m_count = 0;                    // partes (0 = la ultima colocacion no uso anti-lag o aun no hay ninguna)
    int m_cur = 0;                      // parte elegida (0..m_count-1)
    std::vector<long> m_objs;           // objetos de cada parte (informativo)
    CCLabelBMFont* m_partLabel = nullptr;
    CCLabelBMFont* m_sizeLabel = nullptr;
};
