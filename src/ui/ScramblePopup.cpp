#include "ScramblePopup.hpp"

#include "scramble.hpp"

#include <algorithm>
#include <chrono>
#include <random>

namespace {
    constexpr float kW = 380.f, kH = 250.f;
    constexpr size_t kBatchBytes = 600000;        // objetos que se crean de una vez (crear 100k-200k de golpe congela el juego)
    constexpr int kParts = 10;
}

ScramblePopup* ScramblePopup::create() {
    auto ret = new ScramblePopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

bool ScramblePopup::init() {
    if (!Popup::init(kW, kH)) return false;
    this->setTitle("Desordenar GIF (10 partes)");

    auto put = [&](CCNode* n, float x, float y) { m_mainLayer->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };
    auto putBtn = [&](CCNode* n, float x, float y) { m_buttonMenu->addChildAtPosition(n, Anchor::TopLeft, ccp(x, -y)); };
    auto line = [&](char const* text, float y, float scale, ccColor3B col) {
        auto l = CCLabelBMFont::create(text, "chatFont.fnt");
        l->setScale(scale);
        l->setColor(col);
        l->limitLabelWidth(kW - 28.f, scale, 0.3f);
        put(l, kW / 2.f, y);
        return l;
    };
    const ccColor3B white{255, 255, 255}, grey{190, 190, 190};
    line("1. Reparte AL AZAR todos los objetos del ultimo GIF en 10 partes lejanas.", 50.f, 0.8f, white);
    line("2. Pone debajo del GIF 10 Move triggers con \"Touch trigger\" activado.", 70.f, 0.8f, white);
    line("3. Al tocarlos el cubo, el GIF se reordena completo y exacto en su sitio.", 90.f, 0.8f, white);

    m_state = line("", 124.f, 0.9f, {255, 220, 120});

    auto mk = [&](char const* text, char const* frame, SEL_MenuHandler cb) {
        return CCMenuItemSpriteExtra::create(ButtonSprite::create(text, "bigFont.fnt", frame, 0.55f), this, cb);
    };
    auto b1 = mk("Desordenar", "GJ_button_06.png", menu_selector(ScramblePopup::onScramble));
    auto b2 = mk("Restaurar", "GJ_button_02.png", menu_selector(ScramblePopup::onRestore));
    const float gap = 12.f, total = b1->getContentSize().width + b2->getContentSize().width + gap;
    putBtn(b1, (kW - total) / 2.f + b1->getContentSize().width / 2.f, 164.f);
    putBtn(b2, (kW - total) / 2.f + b1->getContentSize().width + gap + b2->getContentSize().width / 2.f, 164.f);

    line("Zona y Partes siguen funcionando con el GIF desordenado.", 204.f, 0.7f, grey);
    line("Restaurar lo devuelve a su sitio en el editor y borra los 10 Move.", 222.f, 0.7f, grey);

    this->refreshState();
    return true;
}

void ScramblePopup::refreshState() {
    auto man = gifman::Manifest::load();
    if (!man.hasGif()) { m_state->setString("Coloca antes un GIF"); return; }
    if (man.scrambled()) {
        m_state->setString(("Estado: DESORDENADO (" + std::to_string(man.sCount) + " partes, grupos " + std::to_string(man.sFirst) + " a " + std::to_string(man.sFirst + man.sCount - 1) + ")").c_str());
    } else {
        m_state->setString("Estado: ordenado");
    }
}

void ScramblePopup::onScramble(CCObject*) {
    auto man = gifman::Manifest::load();
    auto lel = LevelEditorLayer::get();
    auto ed = EditorUI::get();
    if (!lel || !lel->m_objects || !ed) { Notification::create("El editor no esta abierto", NotificationIcon::Error, 3.f)->show(); return; }
    if (!man.hasGif()) { Notification::create("Coloca antes un GIF", NotificationIcon::Error, 3.f)->show(); return; }
    if (man.scrambled()) { Notification::create("El GIF ya esta desordenado: pulsa Restaurar antes", NotificationIcon::Error, 4.f)->show(); return; }

    // objetos del GIF (sin triggers) con su posicion en la imagen, y el grupo mas alto del nivel
    struct Hit { GameObject* obj; };
    std::vector<Hit> hits;
    double minX = 0, maxX = 0, minY = 0, maxY = 0; bool first = true;
    int maxGroup = 0;
    for (auto* obj : CCArrayExt<GameObject*>(lel->m_objects)) {
        if (!obj) continue;
        for (int g : gifman::groupsOf(obj)) maxGroup = std::max(maxGroup, g);
        double x, y;
        if (!man.canon(obj, x, y)) continue;
        hits.push_back({obj});
        if (first) { minX = maxX = x; minY = maxY = y; first = false; }
        else { minX = std::min(minX, x); maxX = std::max(maxX, x); minY = std::min(minY, y); maxY = std::max(maxY, y); }
    }
    if (hits.empty()) { Notification::create("No quedan objetos del GIF en el nivel", NotificationIcon::Error, 3.f)->show(); return; }
    const int firstGroup = std::max(maxGroup, man.hi) + 1;
    if (firstGroup + kParts > 9999) { Notification::create("No quedan 10 grupos libres", NotificationIcon::Error, 4.f)->show(); return; }

    const unsigned seed = unsigned(std::chrono::steady_clock::now().time_since_epoch().count());
    gdx::scr::Plan plan = gdx::scr::makePlan(firstGroup, maxX - minX, maxY - minY, seed, kParts);
    std::mt19937 rng(seed ^ 0x9e3779b9u);

    ed->deselectAll();
    std::string batch;
    std::vector<GameObject*> pending;
    size_t moved = 0, failed = 0;
    auto flush = [&]() {
        if (batch.empty()) return;
        lel->createObjectsFromString(batch.c_str(), true, true);          // los objetos desordenados (ya con su parte y su desplazamiento)...
        for (auto* o : pending) lel->removeObject(o, true);               // ...sustituyen a los originales
        batch.clear(); pending.clear();
    };
    for (auto const& h : hits) {
        const int part = int(rng() % unsigned(kParts));
        std::string s = h.obj->getSaveString(lel);
        std::string t = gdx::scr::shiftObject(s, part, plan, false);
        if (t.empty()) { ++failed; continue; }                            // (p. ej. ya lleva 10 grupos): se queda donde esta
        batch += t; pending.push_back(h.obj); ++moved;
        if (batch.size() > kBatchBytes) flush();
    }
    flush();

    // los 10 Move touch, en una fila debajo del GIF
    const double ty = std::max(15.0, minY - 120.0);
    lel->createObjectsFromString(gdx::scr::touchMoves(plan, (minX + maxX) / 2.0, ty).c_str(), true, true);

    gifman::Manifest::saveScramble(plan.first, plan.dx, plan.dy);
    this->refreshState();
    std::string msg = std::to_string(moved) + " objetos desordenados en " + std::to_string(kParts) + " partes + 10 Move touch debajo del GIF";
    if (failed) msg += " (" + std::to_string(failed) + " no se pudieron desordenar)";
    Notification::create(msg, NotificationIcon::Success, 4.f)->show();
}

void ScramblePopup::onRestore(CCObject*) {
    auto man = gifman::Manifest::load();
    auto lel = LevelEditorLayer::get();
    auto ed = EditorUI::get();
    if (!lel || !lel->m_objects || !ed) { Notification::create("El editor no esta abierto", NotificationIcon::Error, 3.f)->show(); return; }
    if (!man.scrambled()) { Notification::create("El GIF no esta desordenado", NotificationIcon::Error, 3.f)->show(); return; }

    gdx::scr::Plan plan;
    plan.first = man.sFirst; plan.count = man.sCount; plan.dx = man.sOffX; plan.dy = man.sOffY;

    std::vector<GameObject*> objs;
    for (auto* obj : CCArrayExt<GameObject*>(lel->m_objects)) if (obj) objs.push_back(obj);

    ed->deselectAll();
    std::string batch;
    std::vector<GameObject*> pending;
    size_t restored = 0, triggers = 0;
    auto flush = [&]() {
        if (batch.empty()) return;
        lel->createObjectsFromString(batch.c_str(), true, true);
        for (auto* o : pending) lel->removeObject(o, true);
        batch.clear(); pending.clear();
    };
    for (auto* obj : objs) {
        if (typeinfo_cast<EffectGameObject*>(obj)) {                      // los 10 Move touch se borran
            std::string s = obj->getSaveString(lel);
            if (gdx::scr::isTouchMoveOf(s, plan)) { lel->removeObject(obj, true); ++triggers; }
            continue;
        }
        const int part = gdx::scr::partOf(gifman::groupsOf(obj), plan);
        if (part < 0) continue;
        std::string t = gdx::scr::shiftObject(obj->getSaveString(lel), part, plan, true);
        if (t.empty()) continue;
        batch += t; pending.push_back(obj); ++restored;
        if (batch.size() > kBatchBytes) flush();
    }
    flush();

    gifman::Manifest::clearScramble();
    this->refreshState();
    Notification::create(std::to_string(restored) + " objetos devueltos a su sitio, " + std::to_string(triggers) + " Move borrados", NotificationIcon::Success, 4.f)->show();
}
