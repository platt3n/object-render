# Object Render

Select objects in the editor and export them as a PNG, cropped to what you selected, with
a transparent background.

## Using it

Select some objects, then either press **F2** or open the pause menu and hit **Render PNG**.
The popup gives you:

- A **live preview** on a checkerboard, so transparency reads as transparency
- An **object strip**: click a cell to highlight that object in the preview, or use the
  checkbox to leave it out of the render without changing your editor selection
- **Scale** and separate **Pad X / Pad Y** sliders
- **Background**: transparent, chroma green, or black
- An **output folder** and **file name**

Renders never overwrite each other. Saving `spike.png` twice gives you `spike.png` and
`spike_2.png`.

## Two things worth knowing

**Scale above 1x does not add detail.** GD objects are raster sprites. At 1x the render is
already 1:1 with the game's highest-resolution textures, so anything above that is
enlargement, not extra detail, the same thing your image editor would do. It is still
useful for supersampling edges (render high, downscale to your target) or for hitting an
exact output size. If your renders look soft, the thing to raise is GD's *texture quality*
setting, not this slider.

**Glow is exact against black, approximate elsewhere.** Transparency is recovered by
rendering the scene twice, over black and over white, and solving for the true alpha. That
is exact for normal objects. Glow blends additively, which does not fit that model, so it
comes out slightly more opaque than it strictly is, which is usually what you want for a
cutout, but worth knowing if you are compositing onto a light background.

## Requirements

Windows, GD 2.2081. Uses [Node IDs](https://github.com/geode-sdk/NodeIDs).
