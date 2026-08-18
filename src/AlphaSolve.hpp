#pragma once

#include <Geode/Geode.hpp>

using namespace geode::prelude;

/**
 * Recover straight (non-premultiplied) alpha from two renders of the same scene, one
 * composited over opaque black and one over opaque white.
 *
 * For a pixel with true colour C and coverage a:
 *
 *     over black:  Cb = C*a
 *     over white:  Cw = C*a + (1 - a)
 *     therefore:   a  = 1 - (Cw - Cb)
 *                  C  = Cb / a
 *
 * This is exact for normally blended content and sidesteps the question of whether the
 * readback was premultiplied, because both passes are rendered onto an opaque background
 * and the alpha channel that comes back is ignored entirely.
 *
 * Additive/glow content does not obey the "over" model, so it is approximated rather than
 * solved: glow saturates on the white pass, which reads back as near-opaque. That is
 * generally the desired result for a cutout.
 *
 * `overBlack` is rewritten in place with the solved RGBA. `overWhite` is left untouched.
 */
Result<> solveStraightAlpha(CCImage* overBlack, CCImage* overWhite);
