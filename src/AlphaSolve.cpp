#include "AlphaSolve.hpp"

#include <algorithm>
#include <cmath>

namespace {

unsigned char toByte(float value) {
	return static_cast<unsigned char>(
		std::lround(std::clamp(value, 0.f, 1.f) * 255.f)
	);
}

// Below roughly half a byte of coverage there is no colour left to recover, and
// dividing by such a small alpha only amplifies noise into stray coloured pixels.
constexpr float MIN_ALPHA = 0.5f / 255.f;

} // namespace

Result<> solveStraightAlpha(CCImage* overBlack, CCImage* overWhite) {
	if (!overBlack || !overWhite) {
		return Err("alpha solve got a null image");
	}

	auto width = overBlack->getWidth();
	auto height = overBlack->getHeight();

	if (width != overWhite->getWidth() || height != overWhite->getHeight()) {
		return Err(fmt::format(
			"alpha solve passes disagree on size: {}x{} vs {}x{}",
			width, height, overWhite->getWidth(), overWhite->getHeight()
		));
	}

	if (overBlack->getBitsPerComponent() != 8 || overWhite->getBitsPerComponent() != 8) {
		return Err("alpha solve expects 8 bits per component");
	}

	auto black = overBlack->getData();
	auto white = overWhite->getData();

	if (!black || !white) {
		return Err("alpha solve got an image with no data");
	}

	auto pixels = static_cast<size_t>(width) * static_cast<size_t>(height);

	for (size_t i = 0; i < pixels; ++i) {
		auto offset = i * 4;

		auto blackR = black[offset + 0] / 255.f;
		auto blackG = black[offset + 1] / 255.f;
		auto blackB = black[offset + 2] / 255.f;

		auto whiteR = white[offset + 0] / 255.f;
		auto whiteG = white[offset + 1] / 255.f;
		auto whiteB = white[offset + 2] / 255.f;

		// (Cw - Cb) equals (1 - a) on every channel under normal blending, so the three
		// agree and averaging is free. Where they disagree - additive glow - the average
		// is steadier than trusting any single channel.
		auto difference = ((whiteR - blackR) + (whiteG - blackG) + (whiteB - blackB)) / 3.f;
		auto alpha = std::clamp(1.f - difference, 0.f, 1.f);

		// Additive glow breaks the "over" model: it deposits more light than any colour
		// with alpha <= 1 can account for, so Cb / a comes out above 1.0 and clamping it
		// silently discards the excess - the bright core of a glow loses its shape.
		//
		// Raising alpha to the brightest channel of Cb is the cheap correction. It keeps
		// C * a == Cb exactly, so the result recomposites over black perfectly, at the
		// cost of glow reading as more opaque than a strict solve would say. For emissive
		// content on a cutout that is the better trade - glow should stay bright whatever
		// it is later composited onto.
		auto brightest = std::max({ blackR, blackG, blackB });
		alpha = std::max(alpha, brightest);

		if (alpha <= MIN_ALPHA) {
			black[offset + 0] = 0;
			black[offset + 1] = 0;
			black[offset + 2] = 0;
			black[offset + 3] = 0;
			continue;
		}

		// Cb holds the colour already multiplied by coverage; divide it back out to get
		// straight alpha, which is what PNG consumers expect.
		black[offset + 0] = toByte(blackR / alpha);
		black[offset + 1] = toByte(blackG / alpha);
		black[offset + 2] = toByte(blackB / alpha);
		black[offset + 3] = toByte(alpha);
	}

	return Ok();
}
