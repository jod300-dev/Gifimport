#include "ZonePopup.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <unordered_set>

namespace {
    constexpr float kW = 420.f, kH = 318.f;
    constexpr float kPrev = 100.f;                // lado de la vista previa de la zona
    constexpr size_t kMaxSelect = 30000;          // seleccionar decenas de miles de objetos cuelga el editor

    std::vector<double> parseList(std::string const& s) {
        std::vector<double> v;
        size_t pos = 0;
        while (pos < s.size()) {
            size_t e = s.find(',', pos);
            if (e == std::string::npos) e = s.size();
            if (e > pos) v.push_back(std::atof(s.substr(pos, e - pos).c_str()));
            pos = e + 1;
        }
        return v;
    }

    // grupos del objeto (escrito con "requires", igual que GifPopup::maxUsedGroup, para compilar aunque los bindings cambien m_groups)
    std::vector<int> groupsOf(GameObject* obj) {
        std::vector<int> out;
        auto scan = [&](auto* o) {
            if constexpr (requires { o->m_groups; o->m_groupCount; }) {
                auto* arr = o->m_groups;
                if (arr) {
                    int cnt = std::min(int(o->m_groupCount), 10);
                    for (int i = 0; i < cnt; ++i) {
                        int v;
                        if constexpr (requires { (*arr)[0]; }) v = int((*arr)[size_t(i)]);
                        else v = int(arr[i]);
                        out.push_back(v);
                    }
                }
            }
        };
        scan(obj);
        return out;
    }
}

ZonePopup* ZonePopup::create() {
    auto ret = new ZonePopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

bool ZonePopup::init() {
    if (!Popup::init(kW, kH)) return false;
    this->setTitle("Seleccionar zona de todos los frames");

    auto* mod = Mod::get();
    m_lo = mod->getSavedValue<int>("zone-group-lo", 0);
    m_hi = mod->getSavedValue<int>("zone-group-hi", -1);
    m_first = mod->getSavedValue<int>("parts-first-group", 0);
    m_count = mod->getSavedValue<int>("parts-count", 0);
    m_offX = parseList(mod->getSavedValue<std::string>("zone-off-x", ""));
    m_offY = parseList(mod->getSavedValue<std::string>("zone-off-y", ""));
    if (m_count > int(std::min(m_offX.size(), m_offY.size()))) m_count = int(std::min(m_offX.size(), m_offY.size()));

    auto put = [&](CCNode* n, float x, float y) { m_mainLayer->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };
    auto putBtn = [&](CCNode* n, float x, float y) { m_buttonMenu->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };
    auto label = [&](char const* text, char const* font, float scale, float x, float y, float ax) {
        auto l = CCLabelBMFont::create(text, font);
        l->setScale(scale);
        l->setAnchorPoint({ax, 0.5f});
        put(l, x, y);
        return l;
    };

    // ---- vista previa de la zona (la imagen entera es el cuadro negro; la zona elegida, el rectangulo azul)
    auto holder = CCNode::create();
    holder->setContentSize({kPrev, kPrev});
    holder->setAnchorPoint({0.5f, 0.5f});
    holder->addChild(CCLayerColor::create(ccc4(0, 0, 0, 170), kPrev, kPrev));
    m_selRect = CCLayerColor::create(ccc4(80, 200, 255, 170), kPrev, kPrev);
    holder->addChild(m_selRect);
    put(holder, 74.f, 100.f);
    label("Imagen completa", "chatFont.fnt", 0.7f, 74.f, 160.f, 0.5f);

    // ---- cuatro deslizadores: la zona va de X desde a X hasta y de Y desde (abajo) a Y hasta (arriba), en % de la imagen
    const float cx = 292.f, left = 156.f, right = kW - 16.f;
    struct Row { char const* name; Slider** s; CCLabelBMFont** v; SEL_MenuHandler cb; float y; };
    Row rows[4] = {
        {"X desde (izquierda)", &m_sX0, &m_vX0, menu_selector(ZonePopup::onX0), 50.f},
        {"X hasta (derecha)",   &m_sX1, &m_vX1, menu_selector(ZonePopup::onX1), 86.f},
        {"Y desde (abajo)",     &m_sY0, &m_vY0, menu_selector(ZonePopup::onY0), 122.f},
        {"Y hasta (arriba)",    &m_sY1, &m_vY1, menu_selector(ZonePopup::onY1), 158.f},
    };
    for (auto& r : rows) {
        label(r.name, "bigFont.fnt", 0.3f, left, r.y, 0.f);
        *r.v = label("", "bigFont.fnt", 0.3f, right, r.y, 1.f);
        *r.s = Slider::create(this, r.cb, 0.6f);
        put(*r.s, cx, r.y + 14.f);
    }
    m_sX0->setValue(0.f); m_sX1->setValue(1.f); m_sY0->setValue(0.f); m_sY1->setValue(1.f);

    // ---- botones: se centran en su fila segun su ancho real
    auto mk = [&](char const* text, char const* frame, float scale, SEL_MenuHandler cb) {
        return CCMenuItemSpriteExtra::create(ButtonSprite::create(text, "bigFont.fnt", frame, scale), this, cb);
    };
    auto rowOf = [&](std::vector<CCMenuItemSpriteExtra*> const& bs, float y, float startX, float gap) {
        float x = startX;
        for (auto* b : bs) { const float w = b->getContentSize().width; putBtn(b, x + w / 2.f, y); x += w + gap; }
    };
    auto preset = [&](char const* text, int tag) {
        auto b = mk(text, "GJ_button_04.png", 0.4f, menu_selector(ZonePopup::onPreset));
        b->setTag(tag);
        return b;
    };
    label("Mitades", "bigFont.fnt", 0.3f, 16.f, 190.f, 0.f);
    rowOf({preset("Todo", 0), preset("Izq", 1), preset("Der", 2), preset("Arriba", 3), preset("Abajo", 4)}, 190.f, 84.f, 6.f);
    label("Cuartos", "bigFont.fnt", 0.3f, 16.f, 222.f, 0.f);
    rowOf({preset("Sup-Izq", 5), preset("Sup-Der", 6), preset("Inf-Izq", 7), preset("Inf-Der", 8)}, 222.f, 84.f, 6.f);

    rowOf({mk("Mi seleccion", "GJ_button_05.png", 0.45f, menu_selector(ZonePopup::onFromSelection)),
           mk("Seleccionar", "GJ_button_01.png", 0.45f, menu_selector(ZonePopup::onSelect)),
           mk("Anadir", "GJ_button_02.png", 0.45f, menu_selector(ZonePopup::onAdd))}, 262.f, 16.f, 8.f);

    m_info = label("", "chatFont.fnt", 0.7f, kW / 2.f, 296.f, 0.5f);
    {
        std::vector<Hit> hits; double a, b, c, d;
        char buf[200];
        if (this->scan(hits, a, b, c, d)) {
            std::snprintf(buf, sizeof buf, "Ultimo GIF: %zu objetos (sin triggers), imagen de %.0f x %.0f u. Los triggers se ignoran.", hits.size(), b - a, d - c);
            m_info->setString(buf);
        } else {
            m_info->setString("Coloca antes un GIF (o no quedan sus objetos en el nivel).");
            m_info->setColor({255, 200, 80});
        }
        m_info->limitLabelWidth(kW - 24.f, 0.7f, 0.4f);
    }
    this->refresh();
    return true;
}

// posicion en la IMAGEN de un objeto del ultimo GIF; false si no es del GIF
bool ZonePopup::canon(GameObject* obj, double& x, double& y) const {
    if (!obj || m_hi < m_lo) return false;
    if (typeinfo_cast<EffectGameObject*>(obj)) return false;          // ignora los triggers
    bool mine = false; int part = -1;
    for (int g : groupsOf(obj)) {
        if (g >= m_lo && g <= m_hi) mine = true;
        if (m_count > 0 && g >= m_first && g < m_first + 3 * m_count && (g - m_first) % 3 == 0) part = (g - m_first) / 3;   // el grupo C(k) lo llevan todos los objetos de la parte k
    }
    if (!mine) return false;
    const CCPoint pos = obj->getPosition();
    x = pos.x; y = pos.y;
    if (part >= 0 && size_t(part) < m_offX.size() && size_t(part) < m_offY.size()) { x -= m_offX[size_t(part)]; y -= m_offY[size_t(part)]; }
    return true;
}

bool ZonePopup::scan(std::vector<Hit>& hits, double& minX, double& maxX, double& minY, double& maxY) const {
    hits.clear();
    auto lel = LevelEditorLayer::get();
    if (!lel || !lel->m_objects || m_hi < m_lo) return false;
    for (auto* obj : CCArrayExt<GameObject*>(lel->m_objects)) {
        double x, y;
        if (this->canon(obj, x, y)) hits.push_back({obj, x, y});
    }
    if (hits.empty()) return false;
    minX = maxX = hits[0].x; minY = maxY = hits[0].y;
    for (auto const& h : hits) { minX = std::min(minX, h.x); maxX = std::max(maxX, h.x); minY = std::min(minY, h.y); maxY = std::max(maxY, h.y); }
    return true;
}

void ZonePopup::onX0(CCObject* s) { m_x0 = static_cast<SliderThumb*>(s)->getValue(); if (m_x0 > m_x1) { m_x1 = m_x0; m_sX1->setValue(float(m_x1)); } this->refresh(); }
void ZonePopup::onX1(CCObject* s) { m_x1 = static_cast<SliderThumb*>(s)->getValue(); if (m_x1 < m_x0) { m_x0 = m_x1; m_sX0->setValue(float(m_x0)); } this->refresh(); }
void ZonePopup::onY0(CCObject* s) { m_y0 = static_cast<SliderThumb*>(s)->getValue(); if (m_y0 > m_y1) { m_y1 = m_y0; m_sY1->setValue(float(m_y1)); } this->refresh(); }
void ZonePopup::onY1(CCObject* s) { m_y1 = static_cast<SliderThumb*>(s)->getValue(); if (m_y1 < m_y0) { m_y0 = m_y1; m_sY0->setValue(float(m_y0)); } this->refresh(); }

void ZonePopup::setRange(double x0, double x1, double y0, double y1) {
    m_x0 = x0; m_x1 = x1; m_y0 = y0; m_y1 = y1;
    m_sX0->setValue(float(x0)); m_sX1->setValue(float(x1)); m_sY0->setValue(float(y0)); m_sY1->setValue(float(y1));
    this->refresh();
}

void ZonePopup::onPreset(CCObject* s) {
    switch (static_cast<CCNode*>(s)->getTag()) {
        case 0: setRange(0, 1, 0, 1); break;          // todo
        case 1: setRange(0, 0.5, 0, 1); break;        // mitad izquierda
        case 2: setRange(0.5, 1, 0, 1); break;        // mitad derecha
        case 3: setRange(0, 1, 0.5, 1); break;        // mitad de arriba
        case 4: setRange(0, 1, 0, 0.5); break;        // mitad de abajo
        case 5: setRange(0, 0.5, 0.5, 1); break;      // cuarto superior izquierdo
        case 6: setRange(0.5, 1, 0.5, 1); break;      // cuarto superior derecho
        case 7: setRange(0, 0.5, 0, 0.5); break;      // cuarto inferior izquierdo
        case 8: setRange(0.5, 1, 0, 0.5); break;      // cuarto inferior derecho
        default: break;
    }
}

// La zona = el rectangulo que ocupan, en la imagen, los objetos que tengas seleccionados (p. ej. lo que marcaste a mano en los frames cercanos).
void ZonePopup::onFromSelection(CCObject*) {
    auto ed = EditorUI::get();
    std::vector<Hit> hits; double minX, maxX, minY, maxY;
    if (!ed || !this->scan(hits, minX, maxX, minY, maxY)) {
        Notification::create("No hay un GIF colocado del que tomar la zona", NotificationIcon::Error, 3.f)->show();
        return;
    }
    auto* sel = ed->getSelectedObjects();
    bool any = false; double sx0 = 0, sx1 = 0, sy0 = 0, sy1 = 0;
    if (sel) {
        for (auto* o : CCArrayExt<GameObject*>(sel)) {
            double x, y;
            if (!this->canon(o, x, y)) continue;
            if (!any) { sx0 = sx1 = x; sy0 = sy1 = y; any = true; }
            else { sx0 = std::min(sx0, x); sx1 = std::max(sx1, x); sy0 = std::min(sy0, y); sy1 = std::max(sy1, y); }
        }
    }
    if (!any) {
        Notification::create("Selecciona antes objetos del GIF en el editor (no cuentan los triggers)", NotificationIcon::Error, 3.5f)->show();
        return;
    }
    const double w = std::max(1.0, maxX - minX), h = std::max(1.0, maxY - minY);
    auto cl = [](double v) { return std::clamp(v, 0.0, 1.0); };
    this->setRange(cl((sx0 - minX) / w), cl((sx1 - minX) / w), cl((sy0 - minY) / h), cl((sy1 - minY) / h));
}

void ZonePopup::refresh() {
    char b[24];
    auto pct = [&](CCLabelBMFont* l, double v) { std::snprintf(b, sizeof b, "%.0f%%", v * 100.0); l->setString(b); };
    pct(m_vX0, m_x0); pct(m_vX1, m_x1); pct(m_vY0, m_y0); pct(m_vY1, m_y1);
    m_selRect->setPosition({float(m_x0 * kPrev), float(m_y0 * kPrev)});
    m_selRect->setContentSize({std::max(1.f, float((m_x1 - m_x0) * kPrev)), std::max(1.f, float((m_y1 - m_y0) * kPrev))});
}

// Selecciona los objetos del GIF (todos los frames, esten donde esten) cuya posicion en la imagen cae dentro de la zona. add = suma a lo ya seleccionado.
void ZonePopup::apply(bool add) {
    auto ed = EditorUI::get();
    std::vector<Hit> hits; double minX, maxX, minY, maxY;
    if (!ed || !this->scan(hits, minX, maxX, minY, maxY)) {
        Notification::create("No hay un GIF colocado (o el editor no esta abierto)", NotificationIcon::Error, 3.f)->show();
        return;
    }
    const double w = maxX - minX, h = maxY - minY, eps = 0.5;      // los objetos del borde cuentan
    const double rx0 = minX + m_x0 * w - eps, rx1 = minX + m_x1 * w + eps, ry0 = minY + m_y0 * h - eps, ry1 = minY + m_y1 * h + eps;
    auto* found = CCArray::create();
    std::unordered_set<GameObject*> seen;
    for (auto const& hit : hits) {
        if (hit.x < rx0 || hit.x > rx1 || hit.y < ry0 || hit.y > ry1) continue;
        if (seen.insert(hit.obj).second) found->addObject(hit.obj);
    }
    if (found->count() == 0) {
        Notification::create("Esa zona no contiene objetos", NotificationIcon::Error, 3.f)->show();
        return;
    }
    if (add) {
        if (auto* cur = ed->getSelectedObjects()) {
            for (auto* o : CCArrayExt<GameObject*>(cur)) if (o && seen.insert(o).second) found->addObject(o);
        }
    }
    if (size_t(found->count()) > kMaxSelect) {
        Notification::create("Demasiados objetos (" + std::to_string(found->count()) + "): maximo " + std::to_string(kMaxSelect) + ". Elige una zona mas pequena.", NotificationIcon::Error, 5.f)->show();
        return;
    }
    ed->selectObjects(found, true);
    Notification::create(std::to_string(found->count()) + " objetos seleccionados" + (add ? " (zona anadida)" : ""), NotificationIcon::Success, 2.5f)->show();
}
