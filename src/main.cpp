#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/modify/EditorUI.hpp>

#include "RenderPopup.hpp"

using namespace geode::prelude;

/**
 * Collect the current editor selection into a single array.
 *
 * GD stores a lone selected object in `m_selectedObject` and multi-selections in
 * `m_selectedObjects`. Either can be populated depending on how the user selected,
 * and in some states both are, so they get merged here with the single object
 * de-duplicated against the array.
 *
 * Free function rather than a method so the render pipeline can reuse it without
 * depending on which layer happens to be driving.
 */
static CCArray* gatherSelection(EditorUI* ui) {
	auto out = CCArray::create();
	if (!ui) {
		return out;
	}

	if (ui->m_selectedObject) {
		out->addObject(ui->m_selectedObject);
	}

	if (ui->m_selectedObjects) {
		for (auto obj : CCArrayExt<GameObject*>(ui->m_selectedObjects)) {
			if (obj != ui->m_selectedObject) {
				out->addObject(obj);
			}
		}
	}

	return out;
}

class $modify(ObjectRenderPauseLayer, EditorPauseLayer) {
	bool init(LevelEditorLayer* editorLayer) {
		if (!EditorPauseLayer::init(editorLayer)) {
			return false;
		}

		// "actions-menu" is the grey right-hand column (Build Helper, Copy+Color,
		// Create Extras, ...). It is a node-ids construct, not a GD one: node-ids
		// detaches those buttons from the pause layer's bottom menu and re-parents
		// them into a ColumnLayout menu of its own.
		auto actionsMenu = this->getChildByID("actions-menu");
		if (!actionsMenu) {
			log::warn("actions-menu missing - is geode.node-ids loaded?");
			return true;
		}

		auto sprite = ButtonSprite::create(
			"Render PNG", 100, true, "bigFont.fnt", "GJ_button_04.png", 28.f, 0.5f
		);

		// Hardcoded ButtonSprite metrics do not reproduce GD's own sizing for these
		// buttons, so scale to an existing neighbour instead of trusting the numbers.
		if (auto reference = actionsMenu->getChildByID("build-helper-button")) {
			auto refSize = reference->getContentSize();
			auto sprSize = sprite->getContentSize();

			if (sprSize.width > 0.f && sprSize.height > 0.f) {
				sprite->setScale(std::min(
					refSize.width / sprSize.width,
					refSize.height / sprSize.height
				));
			}
		}

		auto button = CCMenuItemSpriteExtra::create(
			sprite, this, menu_selector(ObjectRenderPauseLayer::onRender)
		);
		button->setID("render-button"_spr);

		actionsMenu->addChild(button);

		// node-ids sizes this column for exactly eight buttons. A ninth needs the
		// column to grow upward, which runs it into the settings gear, so that moves
		// up by the same amount.
		constexpr float extraHeight = 36.f;

		auto menuSize = actionsMenu->getContentSize();
		actionsMenu->setContentSize({ menuSize.width, menuSize.height + extraHeight });
		actionsMenu->setPositionY(actionsMenu->getPositionY() + extraHeight / 2.f);
		actionsMenu->updateLayout();

		if (auto settingsMenu = this->getChildByID("settings-menu")) {
			settingsMenu->setPositionY(settingsMenu->getPositionY() + extraHeight);
		}

		return true;
	}

	void onRender(CCObject*) {
		auto ui = m_editorLayer ? m_editorLayer->m_editorUI : nullptr;
		auto selection = gatherSelection(ui);
		auto count = static_cast<int>(selection->count());

		log::info("Render requested: {} object(s) selected", count);

		if (count == 0) {
			FLAlertLayer::create(
				"Object Render",
				"Select some objects first.",
				"OK"
			)->show();
			return;
		}

		RenderPopup::create(m_editorLayer, selection)->show();
	}
};

/**
 * Keyboard shortcut so a render can be started without going through the pause menu.
 *
 * A fixed key rather than a configurable binding: `geode.custom-keybinds` ships no headers
 * with its package, so using its API would mean vendoring its header and sorting out
 * import-lib linking - disproportionate for one shortcut. Revisit if the key clashes with
 * something or people ask to rebind it.
 */
class $modify(ObjectRenderEditorUI, EditorUI) {
	void keyDown(enumKeyCodes key, double timestamp) {
		if (key != KEY_F2) {
			EditorUI::keyDown(key, timestamp);
			return;
		}

		auto selection = gatherSelection(this);
		if (selection->count() == 0) {
			Notification::create("Select some objects first", NotificationIcon::Warning)->show();
			return;
		}

		RenderPopup::create(m_editorLayer, selection)->show();
	}
};
