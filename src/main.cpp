#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include "ui/GifPopup.hpp"
#include "ui/PartsPopup.hpp"
#include "ui/ZonePopup.hpp"
#include "ui/ScramblePopup.hpp"

using namespace geode::prelude;

// Boton en la barra "Edit" del editor que abre el importador de GIFs (mismo enganche que Image Exporter).
class $modify(GifImportEditorUI, EditorUI) {
    void onOpenGifImporter(CCObject*) {
        GifPopup::create(this)->show();
    }

    void onOpenPartsSelector(CCObject*) {
        PartsPopup::create()->show();
    }

    void onOpenZoneSelector(CCObject*) {
        ZonePopup::create()->show();
    }

    void onOpenScramble(CCObject*) {
        ScramblePopup::create()->show();
    }

    void createMoveMenu() {
        EditorUI::createMoveMenu();

        CCMenuItemSpriteExtra* btn = this->getSpriteButton(
            "gdGifBtn.png"_spr,
            menu_selector(GifImportEditorUI::onOpenGifImporter),
            nullptr, 0.9f
        );
        btn->setID("gif-import-button"_spr);
        m_editButtonBar->m_buttonArray->addObject(btn);

        // segundo boton: seleccionar partes del anti-lag (sin triggers)
        CCMenuItemSpriteExtra* partsBtn = this->getSpriteButton(
            "gdPartsBtn.png"_spr,
            menu_selector(GifImportEditorUI::onOpenPartsSelector),
            nullptr, 0.9f
        );
        partsBtn->setID("gif-parts-button"_spr);
        m_editButtonBar->m_buttonArray->addObject(partsBtn);

        // tercer boton: seleccionar una zona (un cuarto, una mitad...) de TODOS los frames, esten donde esten y sin triggers
        CCMenuItemSpriteExtra* zoneBtn = this->getSpriteButton(
            "gdZoneBtn.png"_spr,
            menu_selector(GifImportEditorUI::onOpenZoneSelector),
            nullptr, 0.9f
        );
        zoneBtn->setID("gif-zone-button"_spr);
        m_editButtonBar->m_buttonArray->addObject(zoneBtn);

        // cuarto boton: desordenar el GIF en 10 partes + 10 Move touch que lo reordenan
        CCMenuItemSpriteExtra* scrBtn = this->getSpriteButton(
            "gdScrambleBtn.png"_spr,
            menu_selector(GifImportEditorUI::onOpenScramble),
            nullptr, 0.9f
        );
        scrBtn->setID("gif-scramble-button"_spr);
        m_editButtonBar->m_buttonArray->addObject(scrBtn);

        int rows = GameManager::sharedState()->getIntGameVariable("0049");
        int cols = GameManager::sharedState()->getIntGameVariable("0050");
        m_editButtonBar->reloadItems(rows, cols);
    }
};
