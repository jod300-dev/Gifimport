#pragma once
#include <Geode/Geode.hpp>
#include <string>
#include <vector>

using namespace geode::prelude;

// Ventana "Zona": selecciona en el editor UNA ZONA (un cuarto, una mitad, lo que quieras) de TODOS los frames del ultimo GIF colocado, aunque los
// frames esten repartidos en partes del anti-lag a mucha distancia, e IGNORANDO los triggers. La zona se mide sobre la imagen (no sobre donde
// esta colocada cada parte): a cada objeto se le resta el desplazamiento con que se coloco su parte.
class ZonePopup : public geode::Popup {
public:
    static ZonePopup* create();

protected:
    bool init();
    void onX0(CCObject* s);
    void onX1(CCObject* s);
    void onY0(CCObject* s);
    void onY1(CCObject* s);
    void onPreset(CCObject* s);                 // tag del boton = preset
    void onFromSelection(CCObject*);
    void onSelect(CCObject*) { apply(false); }
    void onAdd(CCObject*) { apply(true); }

    struct Hit { GameObject* obj; double x, y; };   // objeto del GIF y su posicion en la IMAGEN (sin el desplazamiento de su parte)
    // recorre el nivel: objetos del ultimo GIF (no triggers) con su posicion en la imagen; devuelve false si no hay datos
    bool scan(std::vector<Hit>& hits, double& minX, double& maxX, double& minY, double& maxY) const;
    bool canon(GameObject* obj, double& x, double& y) const;

    void setRange(double x0, double x1, double y0, double y1);   // fracciones 0..1 (Y desde abajo)
    void refresh();
    void apply(bool add);

    int m_lo = 0, m_hi = -1;                    // grupos que ocupa el ultimo GIF (frames + capas + partes)
    int m_first = 0, m_count = 0;               // partes del anti-lag: la parte k lleva el grupo m_first + 3 k
    std::vector<double> m_offX, m_offY;         // desplazamiento con que se coloco cada parte
    double m_x0 = 0, m_x1 = 1, m_y0 = 0, m_y1 = 1;

    Slider* m_sX0 = nullptr; Slider* m_sX1 = nullptr; Slider* m_sY0 = nullptr; Slider* m_sY1 = nullptr;
    CCLabelBMFont* m_vX0 = nullptr; CCLabelBMFont* m_vX1 = nullptr; CCLabelBMFont* m_vY0 = nullptr; CCLabelBMFont* m_vY1 = nullptr;
    CCLayerColor* m_selRect = nullptr;
    CCLabelBMFont* m_info = nullptr;
};
