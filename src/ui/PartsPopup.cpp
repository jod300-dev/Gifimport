#include "PartsPopup.hpp"

#include <algorithm>
#include <cstdlib>
#include <unordered_set>

namespace {
    constexpr float kW = 300.f, kH = 200.f;
    constexpr size_t kMaxSelect = 30000;          // seleccionar decenas de miles de objetos cuelga el editor

    // true si el objeto lleva alguno de los grupos de `want` (escrito con "requires", igual que GifPopup::maxUsedGroup, para compilar aunque los bindings cambien m_groups)
    bool inGroups(GameObject* obj, std::unordered_set<int> const& want) {
        bool hit = false;
        auto scan = [&](auto* o) {
            if constexpr (requires { o->m_groups; o->m_groupCount; }) {
                auto* arr = o->m_groups;
                if (arr) {
                    int cnt = std::min(int(o->m_groupCount), 10);
                    for (int i = 0; i < cnt; ++i) {
                        int v;
                        if constexpr (requires { (*arr)[0]; }) v = int((*arr)[size_t(i)]);
                        else v = int(arr[i]);
                        if (want.count(v)) hit = true;
                    }
                }
            }
        };
        scan(obj);
        return hit;
    }
}

PartsPopup* PartsPopup::create() {
    auto ret = new PartsPopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

bool PartsPopup::init() {
    if (!Popup::init(kW, kH)) return false;
    this->setTitle("Seleccionar partes");

    auto* mod = Mod::get();
    m_first = mod->getSavedValue<int>("parts-first-group", 0);
    m_count = mod->getSavedValue<int>("parts-count", 0);
    {   // objetos de cada parte: "2750,2800,..."
        std::string s = mod->getSavedValue<std::string>("parts-objects", "");
        size_t pos = 0;
        while (pos < s.size()) {
            size_t e = s.find(',', pos);
            if (e == std::string::npos) e = s.size();
            if (e > pos) m_objs.push_back(std::atol(s.substr(pos, e - pos).c_str()));
            pos = e + 1;
        }
    }

    auto put = [&](CCNode* n, float x, float y) { m_mainLayer->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };
    auto putBtn = [&](CCNode* n, float x, float y) { m_buttonMenu->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };

    std::string info = m_count > 0
        ? "Ultima colocacion: " + std::to_string(m_count) + " partes (grupos " + std::to_string(m_first) + " a " + std::to_string(m_first + 3 * m_count - 1) + ")"
        : "Coloca antes un GIF con Anti-lag activado (Ajustes)";
    auto infoLabel = CCLabelBMFont::create(info.c_str(), "chatFont.fnt");
    infoLabel->setScale(0.75f);
    infoLabel->limitLabelWidth(kW - 30.f, 0.75f, 0.4f);
    if (m_count <= 0) infoLabel->setColor({255, 200, 80});
    put(infoLabel, kW / 2.f, 44.f);

    auto arrow = [&](bool flip, SEL_MenuHandler cb, float x, float y) {
        auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png");
        spr->setScale(0.6f);
        spr->setFlipX(flip);
        putBtn(CCMenuItemSpriteExtra::create(spr, this, cb), x, y);
    };
    arrow(false, menu_selector(PartsPopup::onPrev), 56.f, 80.f);
    arrow(true,  menu_selector(PartsPopup::onNext), kW - 56.f, 80.f);

    m_partLabel = CCLabelBMFont::create("-", "bigFont.fnt");
    m_partLabel->setScale(0.6f);
    put(m_partLabel, kW / 2.f, 74.f);
    m_sizeLabel = CCLabelBMFont::create("", "chatFont.fnt");
    m_sizeLabel->setScale(0.8f);
    put(m_sizeLabel, kW / 2.f, 96.f);

    auto mk = [&](char const* text, char const* frame, SEL_MenuHandler cb) {
        return CCMenuItemSpriteExtra::create(ButtonSprite::create(text, "bigFont.fnt", frame, 0.55f), this, cb);
    };
    putBtn(mk("Seleccionar", "GJ_button_01.png", menu_selector(PartsPopup::onSelect)), 84.f, 130.f);
    putBtn(mk("Anadir", "GJ_button_02.png", menu_selector(PartsPopup::onAdd)), 214.f, 130.f);
    putBtn(mk("Todas las partes", "GJ_button_04.png", menu_selector(PartsPopup::onAll)), kW / 2.f, 165.f);

    auto note = CCLabelBMFont::create("Se ignoran los triggers. 'Anadir' suma la parte a lo ya seleccionado.", "chatFont.fnt");
    note->setScale(0.6f);
    note->setOpacity(170);
    note->limitLabelWidth(kW - 24.f, 0.6f, 0.3f);
    put(note, kW / 2.f, kH - 14.f);

    this->refresh();
    return true;
}

void PartsPopup::step(int dir) {
    if (m_count <= 0) return;
    m_cur = ((m_cur + dir) % m_count + m_count) % m_count;
    this->refresh();
}

void PartsPopup::refresh() {
    if (m_count <= 0) {
        m_partLabel->setString("Sin partes");
        m_sizeLabel->setString("");
        return;
    }
    m_partLabel->setString(("Parte " + std::to_string(m_cur + 1) + " / " + std::to_string(m_count)).c_str());
    if (size_t(m_cur) < m_objs.size()) m_sizeLabel->setString((std::to_string(m_objs[size_t(m_cur)]) + " objetos").c_str());
    else m_sizeLabel->setString("");
}

// Selecciona los objetos (no triggers) de la parte elegida o de todas. add = suma a lo que ya hay seleccionado.
void PartsPopup::apply(bool add, bool all) {
    if (m_count <= 0) {
        Notification::create("No hay partes: coloca un GIF con Anti-lag activado", NotificationIcon::Error, 3.f)->show();
        return;
    }
    auto lel = LevelEditorLayer::get();
    auto ed = EditorUI::get();
    if (!lel || !lel->m_objects || !ed) {
        Notification::create("El editor no esta abierto", NotificationIcon::Error, 3.f)->show();
        return;
    }
    std::unordered_set<int> want;                                  // el grupo C(k) = primerGrupo + 3 k lo llevan TODOS los objetos de la parte k
    if (all) { for (int k = 0; k < m_count; ++k) want.insert(m_first + 3 * k); }
    else want.insert(m_first + 3 * m_cur);

    auto* found = CCArray::create();
    std::unordered_set<GameObject*> seen;
    for (auto* obj : CCArrayExt<GameObject*>(lel->m_objects)) {
        if (!obj) continue;
        if (typeinfo_cast<EffectGameObject*>(obj)) continue;        // ignora los triggers
        if (!inGroups(obj, want)) continue;
        if (seen.insert(obj).second) found->addObject(obj);
    }
    if (found->count() == 0) {
        Notification::create("No hay objetos de esa parte en el nivel (se borraron o cambiaron de grupo?)", NotificationIcon::Error, 4.f)->show();
        return;
    }
    if (add) {
        if (auto* cur = ed->getSelectedObjects()) {
            for (auto* o : CCArrayExt<GameObject*>(cur)) if (o && seen.insert(o).second) found->addObject(o);
        }
    }
    if (size_t(found->count()) > kMaxSelect) {
        Notification::create("Demasiados objetos (" + std::to_string(found->count()) + "): maximo " + std::to_string(kMaxSelect) + ". Elige menos partes.", NotificationIcon::Error, 5.f)->show();
        return;
    }
    ed->selectObjects(found, true);
    Notification::create(std::to_string(found->count()) + " objetos seleccionados" + (all ? " (todas las partes)" : add ? " (parte anadida)" : ""), NotificationIcon::Success, 2.5f)->show();
}
