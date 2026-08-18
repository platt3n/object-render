#include "ObjectRenderer.hpp"
#include "AlphaSolve.hpp"

#include <unordered_set>
#include <vector>

namespace {

/**
 * Restores editor state on scope exit, however we leave the function.
 *
 * A half-restored editor - objects left invisible, grid hidden, layers transformed -
 * looks like data loss to the user, so restoration must not depend on reaching the
 * end of the happy path.
 */
struct StateGuard {
	std::vector<std::function<void()>> actions;

	~StateGuard() {
		// Reverse order, so state unwinds the way it was applied.
		for (auto it = actions.rbegin(); it != actions.rend(); ++it) {
			(*it)();
		}
	}
};

CCRect unionRect(CCRect const& a, CCRect const& b) {
	auto minX = std::min(a.getMinX(), b.getMinX());
	auto minY = std::min(a.getMinY(), b.getMinY());
	auto maxX = std::max(a.getMaxX(), b.getMaxX());
	auto maxY = std::max(a.getMaxY(), b.getMaxY());

	return CCRect(minX, minY, maxX - minX, maxY - minY);
}

// Cap in level units, before the content scale factor multiplies it. At the usual
// factor of 4 this lands on the 16384 texture limit most drivers report.
constexpr int MAX_DIMENSION = 4000;

} // namespace

Result<RenderOutput> renderObjects(
	LevelEditorLayer* editorLayer,
	CCArray* objects,
	RenderSettings const& settings
) {
	if (!editorLayer) {
		return Err("no editor layer");
	}
	if (!objects || objects->count() == 0) {
		return Err("nothing selected");
	}

	auto ui = editorLayer->m_editorUI;

	// --- work out what area to render -------------------------------------------------

	std::unordered_set<GameObject*> selected;
	CCRect bounds;
	bool haveBounds = false;

	for (auto object : CCArrayExt<GameObject*>(objects)) {
		selected.insert(object);

		// boundingBox() is in the parent's space, which for these objects is the same
		// coordinate space as the object layers, and it already accounts for rotation
		// and scale by returning the axis-aligned box.
		auto box = object->boundingBox();

		bounds = haveBounds ? unionRect(bounds, box) : box;
		haveBounds = true;
	}

	if (!haveBounds || bounds.size.width <= 0.f || bounds.size.height <= 0.f) {
		return Err("selection has no area");
	}

	bounds.origin.x -= settings.paddingX;
	bounds.origin.y -= settings.paddingY;
	bounds.size.width += settings.paddingX * 2.f;
	bounds.size.height += settings.paddingY * 2.f;

	auto contentScale = CCDirector::sharedDirector()->getContentScaleFactor();

	// Size the user would get on save, in real pixels.
	auto fullWidth = static_cast<int>(std::ceil(bounds.size.width * settings.scale) * contentScale);
	auto fullHeight = static_cast<int>(std::ceil(bounds.size.height * settings.scale) * contentScale);

	// The preview caps its own resolution so that dragging a slider does not re-render a
	// multi-megapixel texture every time. Reduce the scale rather than cropping, so the
	// preview still frames exactly what saving would produce.
	auto scale = settings.scale;

	if (settings.maxPixels > 0) {
		auto maxPoints = static_cast<float>(settings.maxPixels) / contentScale;

		auto limit = std::min(
			maxPoints / bounds.size.width,
			maxPoints / bounds.size.height
		);

		scale = std::min(scale, limit);
	}

	auto width = static_cast<int>(std::ceil(bounds.size.width * scale));
	auto height = static_cast<int>(std::ceil(bounds.size.height * scale));

	if (width <= 0 || height <= 0) {
		return Err("computed a zero-sized output");
	}
	if (width > MAX_DIMENSION || height > MAX_DIMENSION) {
		return Err(fmt::format(
			"selection too large to render in one pass ({}x{}, max {}) - lower the scale",
			width, height, MAX_DIMENSION
		));
	}

	// --- take the editor apart, remembering how to put it back ------------------------

	StateGuard guard;

	// Drop the selection so its green highlight does not bake into the output.
	if (ui) {
		auto restoreSelection = objects;
		restoreSelection->retain();

		guard.actions.push_back([ui, restoreSelection] {
			ui->selectObjects(restoreSelection, true);
			restoreSelection->release();
		});

		ui->deselectAll();
	}

	// Everything below mutates the editor. Cache the container transforms first: they are
	// needed both to restore afterwards and to fake a camera move before refreshing geometry.
	CCNode* containers[] = {
		editorLayer->m_objectLayer,
		editorLayer->m_inShaderObjectLayer,
		editorLayer->m_aboveShaderObjectLayer
	};

	for (auto layer : containers) {
		if (!layer) {
			continue;
		}

		auto position = layer->getPosition();
		auto scaleX = layer->getScaleX();
		auto scaleY = layer->getScaleY();

		guard.actions.push_back([layer, position, scaleX, scaleY] {
			layer->setPosition(position);
			layer->setScaleX(scaleX);
			layer->setScaleY(scaleY);
		});
	}

	// GD only refreshes object geometry near the camera, so a selection wider than the
	// viewport renders its off-screen part from stale data - a long row came out with only
	// the on-screen objects present until this was added.
	//
	// Rather than stepping the camera across the selection and stitching tiles, zoom the
	// containers out far enough that the whole selection falls inside the camera's idea of
	// "visible", and refresh once. The transform is overwritten by the framing pass below,
	// so this only has to survive long enough for updateVisibility to run.
	auto winSize = CCDirector::sharedDirector()->getWinSize();

	auto fitScale = std::min({
		winSize.width / bounds.size.width,
		winSize.height / bounds.size.height,
		1.f
	});

	auto centre = CCPoint(
		bounds.origin.x + bounds.size.width / 2.f,
		bounds.origin.y + bounds.size.height / 2.f
	);

	for (auto layer : containers) {
		if (!layer) {
			continue;
		}

		layer->setScale(fitScale);
		layer->setPosition({
			winSize.width / 2.f - centre.x * fitScale,
			winSize.height / 2.f - centre.y * fitScale
		});
	}

	editorLayer->updateVisibility(0.f);

	// Hide everything that is not selected. After updateVisibility, not before - that pass
	// sets visibility itself and would undo this.
	if (editorLayer->m_objects) {
		for (auto object : CCArrayExt<GameObject*>(editorLayer->m_objects)) {
			if (selected.count(object)) {
				continue;
			}

			if (object->isVisible()) {
				guard.actions.push_back([object] { object->setVisible(true); });
				object->setVisible(false);
			}
		}
	}

	// The grid is not excluded for free; it lands in the output unless hidden explicitly.
	if (auto grid = editorLayer->m_drawGridLayer) {
		if (grid->isVisible()) {
			guard.actions.push_back([grid] { grid->setVisible(true); });
			grid->setVisible(false);
		}
	}

	// Map the selection bounds onto the texture: a level point p lands at
	// (p - bounds.origin) * scale, which puts bounds.origin at the texture's origin.
	for (auto layer : containers) {
		if (!layer) {
			continue;
		}

		layer->setScale(scale);
		layer->setPosition({
			-bounds.origin.x * scale,
			-bounds.origin.y * scale
		});
	}

	// --- render -----------------------------------------------------------------------

	// One pass of the scene onto an opaque background of the given colour. Returns an
	// owning CCImage, or null if the render texture could not be created.
	auto renderPass = [&](float r, float g, float b) -> CCImage* {
		auto renderTexture = CCRenderTexture::create(width, height);
		if (!renderTexture) {
			return nullptr;
		}

		renderTexture->beginWithClear(r, g, b, 1.f);

		for (auto layer : containers) {
			if (layer) {
				layer->visit();
			}
		}

		renderTexture->end();

		return renderTexture->newCCImage(true);
	};

	CCImage* image = nullptr;

	if (settings.background == BackgroundMode::Transparent) {
		// Both passes must happen while the editor is still torn down, so they live
		// inside the guarded region rather than being deferred.
		auto overBlack = renderPass(0.f, 0.f, 0.f);
		if (!overBlack) {
			return Err(fmt::format("could not create a {}x{} render texture", width, height));
		}

		auto overWhite = renderPass(1.f, 1.f, 1.f);
		if (!overWhite) {
			overBlack->release();
			return Err("second alpha pass failed to render");
		}

		auto solved = solveStraightAlpha(overBlack, overWhite);
		overWhite->release();

		if (solved.isErr()) {
			overBlack->release();
			return Err(solved.unwrapErr());
		}

		image = overBlack;
	}
	else {
		auto colour = settings.background == BackgroundMode::Green
			// #00B140 - a standard key green. Pure #00FF00 fringes when keyed.
			? ccColor3B { 0, 177, 64 }
			: ccColor3B { 0, 0, 0 };

		image = renderPass(colour.r / 255.f, colour.g / 255.f, colour.b / 255.f);
		if (!image) {
			return Err(fmt::format("could not create a {}x{} render texture", width, height));
		}
	}

	RenderOutput output;
	output.image = image;
	output.bounds = bounds;

	// Derived from the actual image, not from settings.scale: CCRenderTexture applies the
	// content scale factor on top of our scale, so settings.scale alone understates this
	// by 4x on a UHD install. The overlay maths in the popup depends on it being right.
	output.pixelsPerUnit = static_cast<float>(image->getWidth()) / bounds.size.width;
	output.width = image->getWidth();
	output.height = image->getHeight();
	output.fullWidth = fullWidth;
	output.fullHeight = fullHeight;

	return Ok(output);
}
