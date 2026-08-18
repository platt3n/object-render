# Object Render

A [Geode](https://geode-sdk.org) mod for Geometry Dash. Select objects in the editor,
render them to a PNG with a transparent background, cropped to the selection.

![logo](logo.png)

## Features

- Renders only the selected objects — everything else, plus the grid and the selection
  outline, is excluded
- Transparent, chroma green, or black background
- Live preview with per-object highlight and include/exclude toggles
- Scale and independent X/Y padding
- Configurable output folder and file name, with automatic numbering so renders never
  overwrite each other
- **F2** in the editor, or **Render PNG** in the pause menu

## Building

Requires the [Geode SDK](https://docs.geode-sdk.org/getting-started/) and CMake.

```sh
geode build -- -T ClangCL
```

**Build with clang-cl.** MSVC 14.44 crashes outright — `CL.exe exited with code
-1073741819`, an access violation with no diagnostic — while compiling Geode's async
templates. Changing toolset needs a clean `build/` directory.

## How it works

Editor objects live inside `CCSpriteBatchNode`s, so an individual object cannot be drawn on
its own. Instead the whole object layer is rendered with everything unselected hidden, then
cropped to the selection's bounds.

Transparency uses a two-pass solve: the scene is rendered over opaque black and over opaque
white, and the true alpha recovered from the difference —

```
over black:  Cb = C*a
over white:  Cw = C*a + (1 - a)
therefore:   a  = 1 - (Cw - Cb),  C = Cb / a
```

with alpha raised to the brightest channel of `Cb` afterwards, so additively-blended glow
does not clip and lose the shape of its core.

## Installing

Grab `platt3n.object-render.geode` from the
[latest release](https://github.com/platt3n/object-render/releases/latest) and drop it into
your `Geometry Dash/geode/mods/` folder, then restart the game.

## Licence

[MIT](LICENSE) — do whatever you like with it.
