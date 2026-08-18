#include "RenderPopup.hpp"

#include <algorithm>

namespace {

// GD's design resolution is 320 tall, so a 320-tall popup fills the screen exactly and
// pushes its own close button off the top edge. Stay well inside that.
constexpr float POPUP_WIDTH = 440.f;
constexpr float POPUP_HEIGHT = 280.f;

constexpr float CELL_SIZE = 46.f;
constexpr float CELL_GAP = 6.f;

constexpr float SCALE_MIN = 0.25f;
constexpr float SCALE_MAX = 4.f;

// Level units. Generous enough for a large glow halo without making the slider useless
// at the small end, where most renders sit.
constexpr float PAD_MAX = 120.f;

constexpr float DEFAULT_SCALE = 1.f;
constexpr float DEFAULT_PAD = 15.f;

// Tags let one callback serve every cell; the object is looked up by index.
constexpr int TAG_EYE_BASE = 10000;
constexpr int TAG_BODY_BASE = 20000;

/**
 * A tiled light/dark checkerboard, so transparent regions of the preview read as
 * transparent rather than as black or as the popup background.
 *
 * Built from a 2x2 texture with GL_REPEAT rather than by emitting hundreds of quads.
 */
CCSprite* createCheckerboard(CCSize const& size, float square) {
	static const unsigned char pixels[] = {
		0xCC, 0xCC, 0xCC, 0xFF,   0x99, 0x99, 0x99, 0xFF,
		0x99, 0x99, 0x99, 0xFF,   0xCC, 0xCC, 0xCC, 0xFF,
	};

	auto texture = new CCTexture2D();
	texture->initWithData(pixels, kCCTexture2DPixelFormat_RGBA8888, 2, 2, CCSize(2.f, 2.f));

	// GL_REPEAT needs a power-of-two texture, which 2x2 is. GL_NEAREST keeps the squares
	// crisp instead of smearing them together.
	ccTexParams params = { GL_NEAREST, GL_NEAREST, GL_REPEAT, GL_REPEAT };
	texture->setTexParameters(&params);

	auto sprite = CCSprite::createWithTexture(texture);
	texture->release();

	// One texel per square: ask for size/square texels, then scale each up to `square`.
	sprite->setTextureRect(CCRect(0.f, 0.f, size.width / square, size.height / square));
	sprite->setScale(square);

	return sprite;
}

CCLayerColor* createPanel(CCSize const& size, CCPoint const& bottomLeft) {
	auto panel = CCLayerColor::create({ 0, 0, 0, 90 }, size.width, size.height);
	panel->setPosition(bottomLeft);
	return panel;
}

/**
 * ScrollLayer only maps the wheel onto vertical movement, so a horizontal strip ignores
 * it entirely. This translates wheel delta into horizontal scrolling.
 */
class HorizontalScroll : public ScrollLayer {
protected:
	HorizontalScroll(CCRect const& rect) : ScrollLayer(rect, true, false) {}

public:
	static HorizontalScroll* create(CCSize const& size) {
		auto layer = new HorizontalScroll(CCRect(0.f, 0.f, size.width, size.height));
		layer->autorelease();
		return layer;
	}

	void scrollWheel(float y, float x) override {
		if (!m_contentLayer) {
			return;
		}

		auto viewWidth = this->getContentSize().width;
		auto contentWidth = m_contentLayer->getContentSize().width;

		// Content narrower than the view has nowhere to go.
		auto minX = std::min(0.f, viewWidth - contentWidth);
		auto delta = (y != 0.f) ? y : x;

		m_contentLayer->setPositionX(
			std::clamp(m_contentLayer->getPositionX() - delta, minX, 0.f)
		);
	}
};

// Characters Windows rejects in a filename, plus the path separators - a name containing
// one of these would otherwise fail deep inside saveToFile with no useful message.
constexpr std::string_view INVALID_NAME_CHARS = "\\/:*?\"<>|";

constexpr const char* DEFAULT_FILE_NAME = "render";

std::string sanitiseFileName(std::string name) {
	std::erase_if(name, [](char c) {
		return INVALID_NAME_CHARS.find(c) != std::string_view::npos
			|| static_cast<unsigned char>(c) < 0x20;
	});

	// Trailing dots and spaces are legal to type but not to write on Windows.
	while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
		name.pop_back();
	}

	while (!name.empty() && name.front() == ' ') {
		name.erase(name.begin());
	}

	return name.empty() ? DEFAULT_FILE_NAME : name;
}

/**
 * Clear a CCMenu's in-progress touch after a button opens a native window.
 *
 * Opening a system dialog takes focus, so the mouse-up that would have ended the touch is
 * delivered to the dialog and never reaches the game. CCMenu is left holding the button in
 * `m_pSelectedItem` with state `kCCMenuStateTrackingTouch`, and the next click anywhere
 * arrives as that pending touch-end, re-activating the button. The visible symptom is the
 * folder dialog reopening on every subsequent click.
 */
void releaseMenuTouch(CCObject* sender) {
	auto node = typeinfo_cast<CCNode*>(sender);
	if (!node) {
		return;
	}

	auto menu = typeinfo_cast<CCMenu*>(node->getParent());
	if (!menu) {
		return;
	}

	if (menu->m_pSelectedItem) {
		menu->m_pSelectedItem->unselected();
		menu->m_pSelectedItem = nullptr;
	}

	menu->m_eState = kCCMenuStateWaiting;
}

/**
 * Find a path that does not already exist, by appending _2, _3 and so on.
 *
 * Saving used to clobber the previous render silently. Numbering rather than prompting
 * keeps an iterative workflow uninterrupted while making the old file impossible to lose;
 * the caller reports the name actually used.
 */
std::filesystem::path uniquePath(std::filesystem::path const& dir, std::string const& base) {
	auto candidate = dir / (base + ".png");

	for (int suffix = 2; std::filesystem::exists(candidate); ++suffix) {
		candidate = dir / fmt::format("{}_{}.png", base, suffix);
	}

	return candidate;
}

} // namespace

RenderPopup::~RenderPopup() {
	CC_SAFE_RELEASE(m_objects);
}

RenderPopup* RenderPopup::create(LevelEditorLayer* editorLayer, CCArray* objects) {
	auto popup = new RenderPopup();

	if (popup->init(editorLayer, objects)) {
		popup->autorelease();
		return popup;
	}

	delete popup;
	return nullptr;
}

bool RenderPopup::init(LevelEditorLayer* editorLayer, CCArray* objects) {
	if (!Popup::init(POPUP_WIDTH, POPUP_HEIGHT)) {
		return false;
	}

	m_editorLayer = editorLayer;
	m_objects = objects;
	CC_SAFE_RETAIN(m_objects);

	this->setTitle("Render Objects");

	this->loadSettings();

	m_previewSize = CCSize(250.f, 112.f);
	m_previewCentre = CCPoint(140.f, 192.f);

	this->buildPreview();
	this->buildStrip();
	this->buildSettings();
	this->buildBackground();
	this->buildOutputRow();

	this->refreshPreview();

	return true;
}

void RenderPopup::loadSettings() {
	auto mod = Mod::get();

	m_fileName = sanitiseFileName(mod->getSavedValue<std::string>("file-name", DEFAULT_FILE_NAME));

	auto stored = mod->getSavedValue<std::string>("output-dir", "");
	m_outputDir = stored.empty() ? mod->getSaveDir() : std::filesystem::path(stored);

	m_settings.scale = std::clamp(
		mod->getSavedValue<float>("scale", 1.f), SCALE_MIN, SCALE_MAX
	);

	m_settings.paddingX = std::clamp(mod->getSavedValue<float>("pad-x", 15.f), 0.f, PAD_MAX);
	m_settings.paddingY = std::clamp(mod->getSavedValue<float>("pad-y", 15.f), 0.f, PAD_MAX);

	auto background = mod->getSavedValue<int>("background", static_cast<int>(BackgroundMode::Transparent));
	if (background >= 0 && background <= static_cast<int>(BackgroundMode::Black)) {
		m_settings.background = static_cast<BackgroundMode>(background);
	}
}

void RenderPopup::saveSettings() {
	auto mod = Mod::get();

	mod->setSavedValue("file-name", m_fileName);
	mod->setSavedValue("output-dir", m_outputDir.string());
	mod->setSavedValue("scale", m_settings.scale);
	mod->setSavedValue("pad-x", m_settings.paddingX);
	mod->setSavedValue("pad-y", m_settings.paddingY);
	mod->setSavedValue("background", static_cast<int>(m_settings.background));
}

void RenderPopup::buildOutputRow() {
	// Typed rather than picked. A native folder dialog steals focus from the game, and GD
	// mishandles regaining it badly enough that the button re-fires on later clicks; three
	// attempts at containing that failed. A text field has none of those problems and
	// accepts a pasted path, which is how people usually supply one anyway.
	m_folderInput = TextInput::create(250.f, "Output folder");
	m_folderInput->setPosition({ 140.f, 56.f });
	m_folderInput->setMaxCharCount(260);

	// Default filters drop the very characters a Windows path is made of - the colon and
	// the backslashes - so a path could not be typed or pasted at all.
	m_folderInput->setCommonFilter(CommonFilter::Any);
	m_folderInput->setString(m_outputDir.string());
	m_folderInput->setCallback([this](std::string const& value) {
		m_outputDir = std::filesystem::path(value);
		this->saveSettings();
	});
	m_mainLayer->addChild(m_folderInput);

	m_nameInput = TextInput::create(140.f, "File name");
	m_nameInput->setPosition({ 85.f, 22.f });
	m_nameInput->setMaxCharCount(48);

	// Anything goes on the way in; sanitiseFileName strips what Windows rejects on save,
	// which gives a better result than silently refusing keystrokes.
	m_nameInput->setCommonFilter(CommonFilter::Any);
	m_nameInput->setString(m_fileName);
	m_nameInput->setCallback([this](std::string const& value) {
		m_fileName = value;
	});
	m_mainLayer->addChild(m_nameInput);

	auto menu = CCMenu::create();
	menu->setPosition({ 0.f, 0.f });
	m_mainLayer->addChild(menu);
	m_outputMenu = menu;

	auto saveButton = CCMenuItemSpriteExtra::create(
		ButtonSprite::create("Save PNG", 80, true, "bigFont.fnt", "GJ_button_01.png", 28.f, 0.5f),
		this,
		menu_selector(RenderPopup::onSave)
	);
	saveButton->setPosition({ 295.f, 22.f });
	menu->addChild(saveButton);

	auto openButton = CCMenuItemSpriteExtra::create(
		ButtonSprite::create("Open", 50, true, "bigFont.fnt", "GJ_button_04.png", 26.f, 0.45f),
		this,
		menu_selector(RenderPopup::onOpenFolder)
	);
	openButton->setPosition({ 385.f, 22.f });
	menu->addChild(openButton);
}

void RenderPopup::onOpenFolder(CCObject* sender) {
	// Explorer takes focus the same way the picker does.
	releaseMenuTouch(sender);

	if (!std::filesystem::exists(m_outputDir)) {
		FLAlertLayer::create(
			"Object Render",
			fmt::format("That folder no longer exists:\n{}", m_outputDir.string()),
			"OK"
		)->show();
		return;
	}

	file::openFolder(m_outputDir);
}

void RenderPopup::requestPreview() {
	// Collapse a burst of changes into one render. Without this a slider drag fires a
	// full multi-pass render every tick, which at high scale is visibly janky.
	this->unschedule(schedule_selector(RenderPopup::onPreviewTick));
	this->scheduleOnce(schedule_selector(RenderPopup::onPreviewTick), 0.12f);
}

void RenderPopup::onPreviewTick(float) {
	this->refreshPreview();
}

void RenderPopup::buildPreview() {
	auto bottomLeft = m_previewCentre - CCPoint(m_previewSize.width / 2.f, m_previewSize.height / 2.f);

	auto checkerboard = createCheckerboard(m_previewSize, 10.f);
	checkerboard->setAnchorPoint({ 0.f, 0.f });
	checkerboard->setPosition(bottomLeft);
	m_mainLayer->addChild(checkerboard);

	m_highlightOverlay = CCDrawNode::create();
	m_highlightOverlay->setPosition({ 0.f, 0.f });
	m_mainLayer->addChild(m_highlightOverlay, 10);
}

void RenderPopup::buildStrip() {
	CCSize stripSize = { 250.f, 50.f };
	CCPoint bottomLeft = { 13.f, 82.f };

	m_mainLayer->addChild(createPanel(stripSize, bottomLeft));

	m_strip = HorizontalScroll::create(stripSize);
	m_strip->setPosition(bottomLeft);
	m_mainLayer->addChild(m_strip);

	this->refreshStrip();
}

void RenderPopup::refreshStrip() {
	if (!m_strip) {
		return;
	}

	// Toggling a cell rebuilds the whole strip, so the scroll position has to survive it -
	// otherwise every click throws the user back to the first object.
	auto previousX = m_strip->m_contentLayer->getPositionX();

	m_strip->m_contentLayer->removeAllChildren();

	auto count = static_cast<int>(m_objects->count());
	auto width = std::max(250.f, CELL_GAP + count * (CELL_SIZE + CELL_GAP));

	m_strip->m_contentLayer->setContentSize({ width, 50.f });

	auto menu = CCMenu::create();
	menu->setPosition({ 0.f, 0.f });
	menu->setContentSize({ width, 50.f });
	m_strip->m_contentLayer->addChild(menu);

	for (int i = 0; i < count; ++i) {
		auto object = this->objectAt(i);
		if (!object) {
			continue;
		}

		auto centreX = CELL_GAP + i * (CELL_SIZE + CELL_GAP) + CELL_SIZE / 2.f;

		auto highlighted = m_highlighted.count(object) > 0;
		auto excluded = m_excluded.count(object) > 0;

		// Body and toggle are stacked, never overlapping. Overlapping them meant the
		// two menu items fought over the same touch and the body usually won.
		//
		// Dark rather than white: these sprites are mostly pale, and a light cell left
		// them invisible against it.
		auto body = CCScale9Sprite::create("square02b_001.png");
		body->setContentSize({ CELL_SIZE, 32.f });
		body->setColor(highlighted ? ccColor3B { 255, 200, 60 } : ccColor3B { 30, 30, 38 });
		body->setOpacity(excluded ? 90 : 190);

		// Show the object itself rather than its ID. GameObject derives from CCSpritePlus,
		// so its current sprite frame is available directly - far cheaper than rendering a
		// thumbnail per object, which would mean tearing the editor down once per cell.
		CCSprite* thumbnail = nullptr;

		if (auto frame = object->displayFrame()) {
			thumbnail = CCSprite::createWithSpriteFrame(frame);
		}

		if (thumbnail) {
			auto spriteSize = thumbnail->getContentSize();

			if (spriteSize.width > 0.f && spriteSize.height > 0.f) {
				constexpr float inner = 24.f;

				thumbnail->setScale(std::min(
					inner / spriteSize.width,
					inner / spriteSize.height
				));
			}

			// Deliberately not tinted with object->getColor(). The objects are still
			// selected while this popup is open, so that colour is the editor's green
			// selection tint - it multiplied through and outlined every thumbnail green.
			thumbnail->setOpacity(excluded ? 110 : 255);
			thumbnail->setPosition({ CELL_SIZE / 2.f, 19.f });
			body->addChild(thumbnail);
		}

		// Always labelled, not just when the thumbnail is missing: some objects - glow
		// sprites in particular - have frames that render as nothing recognisable here,
		// and a blank cell with no ID is unidentifiable.
		auto idLabel = CCLabelBMFont::create(
			fmt::format("{}", object->m_objectID).c_str(), "bigFont.fnt"
		);
		idLabel->setScale(0.22f);
		idLabel->setPosition({ CELL_SIZE / 2.f, 5.f });
		idLabel->setOpacity(excluded ? 110 : 200);
		body->addChild(idLabel);

		auto bodyButton = CCMenuItemSpriteExtra::create(
			body, this, menu_selector(RenderPopup::onToggleHighlight)
		);
		bodyButton->setPosition({ centreX, 33.f });
		bodyButton->setTag(TAG_BODY_BASE + i);
		menu->addChild(bodyButton);

		// GD ships no clean eye icon - `edit_eLinkVisibleBtn_001.png` is the whole
		// labelled editor button, text and all - so a checkbox stands in for it.
		auto toggle = CCSprite::createWithSpriteFrameName(
			excluded ? "GJ_checkOff_001.png" : "GJ_checkOn_001.png"
		);
		toggle->setScale(0.5f);

		auto toggleButton = CCMenuItemSpriteExtra::create(
			toggle, this, menu_selector(RenderPopup::onToggleEye)
		);
		toggleButton->setPosition({ centreX, 10.f });
		toggleButton->setTag(TAG_EYE_BASE + i);
		menu->addChild(toggleButton);
	}

	// Re-clamp rather than restoring blindly: the content may have got narrower, which
	// would otherwise leave it scrolled past its own end.
	auto minX = std::min(0.f, m_strip->getContentSize().width - width);
	m_strip->m_contentLayer->setPositionX(std::clamp(previousX, minX, 0.f));
}

void RenderPopup::buildSettings() {
	CCSize size = { 155.f, 140.f };
	CCPoint bottomLeft = { 270.f, 108.f };

	auto centreX = bottomLeft.x + size.width / 2.f;

	m_mainLayer->addChild(createPanel(size, bottomLeft));

	auto title = CCLabelBMFont::create("Settings", "goldFont.fnt");
	title->setScale(0.36f);
	title->setPosition({ centreX, bottomLeft.y + 128.f });
	m_mainLayer->addChild(title);

	// Label directly above its own slider, pairs packed tightly so the reset button fits.
	struct Row {
		CCLabelBMFont** label;
		Slider** slider;
		SEL_MenuHandler handler;
		float labelY;
		float sliderY;
	};

	const Row rows[] = {
		{ &m_scaleLabel, &m_scaleSlider, menu_selector(RenderPopup::onScale), 113.f, 101.f },
		{ &m_padXLabel,  &m_padXSlider,  menu_selector(RenderPopup::onPadX),  86.f,  74.f  },
		{ &m_padYLabel,  &m_padYSlider,  menu_selector(RenderPopup::onPadY),  59.f,  47.f  },
	};

	for (auto const& row : rows) {
		auto label = CCLabelBMFont::create("", "bigFont.fnt");
		label->setScale(0.3f);
		label->setPosition({ centreX, bottomLeft.y + row.labelY });
		m_mainLayer->addChild(label);
		*row.label = label;

		auto slider = Slider::create(this, row.handler, 0.42f);
		slider->setPosition({ centreX, bottomLeft.y + row.sliderY });
		m_mainLayer->addChild(slider);
		*row.slider = slider;
	}

	m_scaleSlider->setValue((m_settings.scale - SCALE_MIN) / (SCALE_MAX - SCALE_MIN));
	m_padXSlider->setValue(m_settings.paddingX / PAD_MAX);
	m_padYSlider->setValue(m_settings.paddingY / PAD_MAX);

	m_sizeLabel = CCLabelBMFont::create("", "bigFont.fnt");
	m_sizeLabel->setScale(0.27f);
	m_sizeLabel->setPosition({ centreX, bottomLeft.y + 31.f });
	m_mainLayer->addChild(m_sizeLabel);

	// Folded into the size label rather than given its own node - there is no room left,
	// and it belongs next to the number it qualifies anyway.
	m_lowTextureQuality = CCDirector::sharedDirector()->getContentScaleFactor() < 3.9f;

	auto menu = CCMenu::create();
	menu->setPosition({ 0.f, 0.f });
	m_mainLayer->addChild(menu);

	auto resetButton = CCMenuItemSpriteExtra::create(
		ButtonSprite::create("Reset", 60, true, "bigFont.fnt", "GJ_button_04.png", 24.f, 0.4f),
		this,
		menu_selector(RenderPopup::onResetSettings)
	);
	resetButton->setPosition({ centreX, bottomLeft.y + 14.f });
	menu->addChild(resetButton);

	this->updateSettingLabels();
}

void RenderPopup::onResetSettings(CCObject*) {
	m_settings.scale = DEFAULT_SCALE;
	m_settings.paddingX = DEFAULT_PAD;
	m_settings.paddingY = DEFAULT_PAD;

	// Move the thumbs too, or the sliders would disagree with the values they set.
	if (m_scaleSlider) {
		m_scaleSlider->setValue((DEFAULT_SCALE - SCALE_MIN) / (SCALE_MAX - SCALE_MIN));
	}
	if (m_padXSlider) {
		m_padXSlider->setValue(DEFAULT_PAD / PAD_MAX);
	}
	if (m_padYSlider) {
		m_padYSlider->setValue(DEFAULT_PAD / PAD_MAX);
	}

	this->updateSettingLabels();
	this->refreshPreview();
	this->saveSettings();
}

void RenderPopup::updateSettingLabels() {
	if (m_scaleLabel) {
		m_scaleLabel->setString(fmt::format("Scale: {:.2f}x", m_settings.scale).c_str());
	}
	if (m_padXLabel) {
		m_padXLabel->setString(fmt::format("Pad X: {:.0f}", m_settings.paddingX).c_str());
	}
	if (m_padYLabel) {
		m_padYLabel->setString(fmt::format("Pad Y: {:.0f}", m_settings.paddingY).c_str());
	}
}

void RenderPopup::buildBackground() {
	CCSize size = { 155.f, 54.f };
	CCPoint bottomLeft = { 270.f, 50.f };

	auto centreX = bottomLeft.x + size.width / 2.f;

	// Rebuilt whenever the selection or expanded state changes, so it lives in a container
	// that gets cleared. Adding to m_mainLayer directly stacked translucent panels until
	// they compounded into solid black.
	if (!m_backgroundPanel) {
		m_backgroundPanel = CCNode::create();
		m_mainLayer->addChild(m_backgroundPanel, 20);
	}

	m_backgroundPanel->removeAllChildren();
	m_backgroundPanel->addChild(createPanel(size, bottomLeft));

	auto title = CCLabelBMFont::create("Background", "goldFont.fnt");
	title->setScale(0.36f);
	title->setPosition({ centreX, bottomLeft.y + size.height - 12.f });
	m_backgroundPanel->addChild(title);

	const std::pair<const char*, BackgroundMode> options[] = {
		{ "Transparent", BackgroundMode::Transparent },
		{ "Green",       BackgroundMode::Green       },
		{ "Black",       BackgroundMode::Black       },
	};

	auto currentLabel = "Transparent";
	for (auto const& [label, mode] : options) {
		if (m_settings.background == mode) {
			currentLabel = label;
		}
	}

	auto menu = CCMenu::create();
	menu->setPosition({ 0.f, 0.f });
	m_backgroundPanel->addChild(menu);

	// Collapsed: one row showing the current choice. Clicking it opens the list.
	auto selector = CCMenuItemSpriteExtra::create(
		ButtonSprite::create(
			currentLabel, 110, true, "bigFont.fnt",
			m_backgroundExpanded ? "GJ_button_02.png" : "GJ_button_04.png",
			24.f, 0.45f
		),
		this,
		menu_selector(RenderPopup::onToggleBackgroundList)
	);
	selector->setPosition({ centreX, bottomLeft.y + 18.f });
	menu->addChild(selector);

	if (!m_backgroundExpanded) {
		// Nothing is covering the row below, so the output controls stay live.
		if (m_outputMenu) {
			m_outputMenu->setEnabled(true);
		}
		return;
	}

	// Expanded: the list is drawn over whatever is beneath it. CCMenu touch priority is
	// not z-order based, so the controls underneath are disabled while it is open -
	// otherwise a click in the overlap could hit either one.
	if (m_outputMenu) {
		m_outputMenu->setEnabled(false);
	}

	// Opens upward. The selector sits near the bottom of the popup, so a downward list
	// would run off the edge.
	CCSize listSize = { size.width, 82.f };
	CCPoint listBottomLeft = { bottomLeft.x, bottomLeft.y + size.height };

	auto backdrop = CCLayerColor::create({ 0, 0, 0, 220 }, listSize.width, listSize.height);
	backdrop->setPosition(listBottomLeft);
	m_backgroundPanel->addChild(backdrop, 5);

	auto listMenu = CCMenu::create();
	listMenu->setPosition({ 0.f, 0.f });
	m_backgroundPanel->addChild(listMenu, 10);

	auto y = listBottomLeft.y + listSize.height - 16.f;

	for (auto const& [label, mode] : options) {
		auto selected = m_settings.background == mode;

		auto button = CCMenuItemSpriteExtra::create(
			ButtonSprite::create(
				label, 110, true, "bigFont.fnt",
				selected ? "GJ_button_02.png" : "GJ_button_04.png",
				24.f, 0.45f
			),
			this,
			menu_selector(RenderPopup::onBackground)
		);

		button->setPosition({ centreX, y });
		button->setTag(static_cast<int>(mode));
		listMenu->addChild(button);

		y -= 25.f;
	}
}

void RenderPopup::onToggleBackgroundList(CCObject*) {
	m_backgroundExpanded = !m_backgroundExpanded;
	this->buildBackground();
}

GameObject* RenderPopup::objectAt(int index) {
	if (index < 0 || index >= static_cast<int>(m_objects->count())) {
		return nullptr;
	}

	return static_cast<GameObject*>(m_objects->objectAtIndex(index));
}

CCArray* RenderPopup::includedObjects() {
	auto included = CCArray::create();

	for (auto object : CCArrayExt<GameObject*>(m_objects)) {
		if (!m_excluded.count(object)) {
			included->addObject(object);
		}
	}

	return included;
}

void RenderPopup::refreshPreview() {
	auto included = this->includedObjects();

	if (m_previewSprite) {
		m_previewSprite->removeFromParent();
		m_previewSprite = nullptr;
	}

	m_hasRender = false;

	if (included->count() == 0) {
		if (m_sizeLabel) {
			m_sizeLabel->setString("nothing to render");
		}
		this->refreshOverlay();
		return;
	}

	// Preview only: the cap keeps slider drags cheap. Saving uses m_settings untouched.
	auto previewSettings = m_settings;
	previewSettings.maxPixels = static_cast<int>(
		Mod::get()->getSettingValue<int64_t>("preview-max-px")
	);

	auto result = renderObjects(m_editorLayer, included, previewSettings);
	if (result.isErr()) {
		log::warn("Preview render failed: {}", result.unwrapErr());
		if (m_sizeLabel) {
			m_sizeLabel->setString("render failed");
		}
		this->refreshOverlay();
		return;
	}

	auto output = result.unwrap();

	auto texture = new CCTexture2D();
	texture->initWithImage(output.image);
	output.image->release();

	m_previewSprite = CCSprite::createWithTexture(texture);
	texture->release();

	// Fit against the sprite's own content size, which is in points. Using output.width
	// (pixels) here made the preview 4x too small on a UHD install and threw the
	// highlight overlay off by the same factor.
	auto contentSize = m_previewSprite->getContentSize();

	auto fit = std::min(
		m_previewSize.width / contentSize.width,
		m_previewSize.height / contentSize.height
	);

	m_previewSprite->setScale(fit);
	m_previewSprite->setPosition(m_previewCentre);
	m_mainLayer->addChild(m_previewSprite, 5);

	m_lastBounds = output.bounds;

	// Points per level unit, matching the sprite's units rather than the image's pixels.
	m_lastPointsPerUnit = contentSize.width / output.bounds.size.width;
	m_hasRender = true;

	if (m_sizeLabel) {
		m_sizeLabel->setString(
			m_lowTextureQuality
				? fmt::format("{} x {} px - low tex quality", output.fullWidth, output.fullHeight).c_str()
				: fmt::format("{} x {} px", output.fullWidth, output.fullHeight).c_str()
		);
	}

	this->refreshOverlay();
}

void RenderPopup::refreshOverlay() {
	if (!m_highlightOverlay) {
		return;
	}

	m_highlightOverlay->clear();

	if (!m_hasRender || !m_previewSprite || m_highlighted.empty()) {
		return;
	}

	auto fit = m_previewSprite->getScale();
	auto spriteSize = m_previewSprite->getContentSize() * fit;
	auto origin = m_previewCentre - CCPoint(spriteSize.width / 2.f, spriteSize.height / 2.f);

	// The render is upright, so level-space y and preview-space y both increase upward
	// and no flip is needed here.
	for (auto object : CCArrayExt<GameObject*>(m_objects)) {
		if (!m_highlighted.count(object) || m_excluded.count(object)) {
			continue;
		}

		auto box = object->boundingBox();

		auto bottomLeft = origin + CCPoint(
			(box.getMinX() - m_lastBounds.origin.x) * m_lastPointsPerUnit * fit,
			(box.getMinY() - m_lastBounds.origin.y) * m_lastPointsPerUnit * fit
		);
		auto topRight = origin + CCPoint(
			(box.getMaxX() - m_lastBounds.origin.x) * m_lastPointsPerUnit * fit,
			(box.getMaxY() - m_lastBounds.origin.y) * m_lastPointsPerUnit * fit
		);

		CCPoint corners[] = {
			{ bottomLeft.x, bottomLeft.y },
			{ topRight.x,   bottomLeft.y },
			{ topRight.x,   topRight.y   },
			{ bottomLeft.x, topRight.y   },
		};

		m_highlightOverlay->drawPolygon(
			corners, 4,
			{ 1.f, 0.85f, 0.35f, 0.18f },
			1.f,
			{ 1.f, 0.85f, 0.35f, 1.f }
		);
	}
}

void RenderPopup::onScale(CCObject* sender) {
	auto value = static_cast<SliderThumb*>(sender)->getValue();
	m_settings.scale = SCALE_MIN + value * (SCALE_MAX - SCALE_MIN);

	this->updateSettingLabels();

	// Debounced: a slider drag would otherwise fire a full render every tick.
	this->requestPreview();
	this->saveSettings();
}

void RenderPopup::onPadX(CCObject* sender) {
	m_settings.paddingX = static_cast<SliderThumb*>(sender)->getValue() * PAD_MAX;

	this->updateSettingLabels();
	this->requestPreview();
	this->saveSettings();
}

void RenderPopup::onPadY(CCObject* sender) {
	m_settings.paddingY = static_cast<SliderThumb*>(sender)->getValue() * PAD_MAX;

	this->updateSettingLabels();
	this->requestPreview();
	this->saveSettings();
}

void RenderPopup::onBackground(CCObject* sender) {
	m_settings.background = static_cast<BackgroundMode>(static_cast<CCNode*>(sender)->getTag());

	// Picking an option closes the list, which also re-enables the controls underneath.
	m_backgroundExpanded = false;

	// Cheapest way to restyle the panel is to rebuild it.
	this->buildBackground();
	this->refreshPreview();
	this->saveSettings();
}

void RenderPopup::onToggleEye(CCObject* sender) {
	auto index = static_cast<CCNode*>(sender)->getTag() - TAG_EYE_BASE;

	if (auto object = this->objectAt(index)) {
		if (m_excluded.count(object)) {
			m_excluded.erase(object);
		}
		else {
			m_excluded.insert(object);
		}

		this->refreshStrip();
		this->refreshPreview();
	}
}

void RenderPopup::onToggleHighlight(CCObject* sender) {
	auto index = static_cast<CCNode*>(sender)->getTag() - TAG_BODY_BASE;

	if (auto object = this->objectAt(index)) {
		if (m_highlighted.count(object)) {
			m_highlighted.erase(object);
		}
		else {
			m_highlighted.insert(object);
		}

		this->refreshStrip();
		this->refreshOverlay();
	}
}

void RenderPopup::onSave(CCObject*) {
	auto included = this->includedObjects();

	if (included->count() == 0) {
		FLAlertLayer::create("Object Render", "Nothing to render - every object is hidden.", "OK")->show();
		return;
	}

	auto result = renderObjects(m_editorLayer, included, m_settings);
	if (result.isErr()) {
		FLAlertLayer::create(
			"Object Render",
			fmt::format("Render failed:\n{}", result.unwrapErr()),
			"OK"
		)->show();
		return;
	}

	auto output = result.unwrap();

	// The folder is typed, so it may not exist yet - and it is remembered across sessions,
	// so it may have been deleted since. Create it if we can, and fail with a readable
	// message if we cannot, rather than falling into saveToFile.
	std::error_code error;

	if (m_outputDir.empty()) {
		m_outputDir = Mod::get()->getSaveDir();

		if (m_folderInput) {
			m_folderInput->setString(m_outputDir.string());
		}
	}

	if (!std::filesystem::exists(m_outputDir, error)) {
		std::filesystem::create_directories(m_outputDir, error);
	}

	if (!std::filesystem::is_directory(m_outputDir, error)) {
		output.image->release();

		FLAlertLayer::create(
			"Object Render",
			fmt::format("Not a usable output folder:\n{}", m_outputDir.string()),
			"OK"
		)->show();
		return;
	}

	m_fileName = sanitiseFileName(m_fileName);
	if (m_nameInput) {
		m_nameInput->setString(m_fileName);
	}

	// Never clobber an existing render: uniquePath numbers up instead.
	auto path = uniquePath(m_outputDir, m_fileName);

	// bIsToRGB must be false or the alpha channel is discarded on write.
	auto ok = output.image->saveToFile(path.string().c_str(), false);
	output.image->release();

	if (!ok) {
		FLAlertLayer::create(
			"Object Render",
			fmt::format("Could not write:\n{}", path.string()),
			"OK"
		)->show();
		return;
	}

	this->saveSettings();

	log::info("Wrote {} ({}x{} px)", path.string(), output.width, output.height);

	FLAlertLayer::create(
		"Object Render",
		fmt::format(
			"Saved <cg>{}</c>\n{} x {} px",
			path.filename().string(), output.width, output.height
		),
		"OK"
	)->show();
}
