#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>

#include <filesystem>
#include <string>
#include <unordered_set>

#include "ObjectRenderer.hpp"

using namespace geode::prelude;

/**
 * The render popup, laid out per the sketch:
 *
 *   preview            | settings
 *   objects (h-scroll) | background
 *
 * Owns the working copy of RenderSettings and the per-object include/highlight state.
 */
class RenderPopup : public geode::Popup {
protected:
	LevelEditorLayer* m_editorLayer = nullptr;

	// The full selection. Retained, because the popup outlives the call that built it.
	CCArray* m_objects = nullptr;

	// Objects the eye toggle has switched off. Excluded from the render but still listed.
	std::unordered_set<GameObject*> m_excluded;

	// Objects the user clicked to highlight. Purely a "which one is this?" aid; must
	// never influence the rendered image.
	std::unordered_set<GameObject*> m_highlighted;

	RenderSettings m_settings;

	CCSize m_previewSize;
	CCPoint m_previewCentre;

	// Where renders are written, and under what name. Both persist across sessions.
	std::string m_fileName;
	std::filesystem::path m_outputDir;

	CCSprite* m_previewSprite = nullptr;
	CCDrawNode* m_highlightOverlay = nullptr;
	CCLabelBMFont* m_sizeLabel = nullptr;
	CCLabelBMFont* m_scaleLabel = nullptr;
	CCLabelBMFont* m_padXLabel = nullptr;
	CCLabelBMFont* m_padYLabel = nullptr;
	Slider* m_scaleSlider = nullptr;
	Slider* m_padXSlider = nullptr;
	Slider* m_padYSlider = nullptr;

	// Cached once: GD's texture quality bounds output detail more than our scale does.
	bool m_lowTextureQuality = false;
	TextInput* m_folderInput = nullptr;
	TextInput* m_nameInput = nullptr;
	ScrollLayer* m_strip = nullptr;
	CCNode* m_backgroundPanel = nullptr;
	CCMenu* m_outputMenu = nullptr;

	// Background list is collapsed by default, so the panel costs one row instead of
	// three and leaves room for future settings.
	bool m_backgroundExpanded = false;

	// Bounds and pixel density of the last successful render, needed to place the
	// highlight overlay without re-rendering.
	CCRect m_lastBounds;
	float m_lastPointsPerUnit = 1.f;
	bool m_hasRender = false;

	~RenderPopup() override;

	bool init(LevelEditorLayer* editorLayer, CCArray* objects);

	void buildPreview();
	void buildStrip();
	void buildSettings();
	void buildBackground();
	void buildOutputRow();
	void updateSettingLabels();

	void loadSettings();
	void saveSettings();

	// Refreshes the preview after a short delay, so dragging the slider does not fire a
	// full render on every tick.
	void requestPreview();
	void onPreviewTick(float);

	// The selection minus anything the eye toggles have switched off.
	CCArray* includedObjects();

	void refreshPreview();
	void refreshOverlay();
	void refreshStrip();

	GameObject* objectAt(int index);

	void onScale(CCObject*);
	void onPadX(CCObject*);
	void onPadY(CCObject*);
	void onResetSettings(CCObject*);
	void onBackground(CCObject*);
	void onToggleBackgroundList(CCObject*);
	void onToggleEye(CCObject*);
	void onToggleHighlight(CCObject*);
	void onSave(CCObject*);
	void onOpenFolder(CCObject* sender);

public:
	static RenderPopup* create(LevelEditorLayer* editorLayer, CCArray* objects);
};
