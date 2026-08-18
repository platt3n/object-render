#pragma once

#include <Geode/Geode.hpp>

using namespace geode::prelude;

enum class BackgroundMode {
	// Two-pass alpha solve. The default, and the only mode that costs a second pass.
	Transparent,

	// A chroma-key green rather than pure #00FF00, which fringes badly when keyed.
	Green,

	Black,
};

/**
 * Everything the renderer needs to know. Deliberately free of UI types so the render
 * pipeline can be driven from a popup, a keybind or a debug command alike.
 */
struct RenderSettings {
	// Multiplies the natural size. Note this stacks on top of the content scale factor
	// that CCRenderTexture applies internally, so 1.f is already a 4x render - and 1.f is
	// also already 1:1 with GD's highest-resolution textures. See hard part 5.
	float scale = 1.f;

	// Extra room around the selection bounds, in level units, per axis.
	//
	// Bounds come from each object's boundingBox(), which covers the sprite but not the
	// glow around it - a glowing object rendered at a tight crop gets its halo sliced off.
	// How far glow spills is not something the object reports, so this is left to the user
	// rather than guessed at.
	float paddingX = 15.f;
	float paddingY = 15.f;

	// Largest allowed output side in pixels, or 0 for uncapped. Used by the live preview
	// so dragging a slider does not repeatedly render a huge texture; saving is uncapped.
	int maxPixels = 0;

	BackgroundMode background = BackgroundMode::Transparent;
};

/**
 * A finished render.
 *
 * `bounds` and `pixelsPerUnit` together are the level-space -> pixel-space mapping that
 * produced the image. The popup needs these to draw the object highlight overlay without
 * re-rendering, so the renderer returns them rather than throwing them away.
 */
struct RenderOutput {
	// Owning reference - the caller must call release().
	CCImage* image = nullptr;

	CCRect bounds;
	float pixelsPerUnit = 1.f;
	int width = 0;
	int height = 0;

	// What the render would have been without maxPixels applied, so the UI can report the
	// size the user will actually get on save rather than the preview's reduced size.
	int fullWidth = 0;
	int fullHeight = 0;

	// Maps a point in level space to a pixel in the output image.
	CCPoint levelToPixel(CCPoint const& point) const {
		return {
			(point.x - bounds.origin.x) * pixelsPerUnit,
			(point.y - bounds.origin.y) * pixelsPerUnit
		};
	}
};

/**
 * Render the given objects to an image, isolated from the rest of the level.
 *
 * Editor state (object visibility, selection, grid, layer transforms) is mutated for the
 * duration of the render and restored before returning, including on failure.
 */
Result<RenderOutput> renderObjects(
	LevelEditorLayer* editorLayer,
	CCArray* objects,
	RenderSettings const& settings
);
