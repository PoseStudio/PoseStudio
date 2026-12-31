# Project Files

A project file (`.pss`) saves the whole scene — every figure with its pose and position, every model and Gaussian splat scene with its placement, the environment, your lights and [cameras](cameras.md), the [Scene panel](scene-panel.md)'s collections with every name and visibility switch, the [Cartoon tab](cartoon.md)'s settings, the [post processing](rendering.md#the-post-processing-tab), the views and the shading mode you were looking at it in — as one small document you can reopen later or share. It is the way to keep a work in progress: close the app, come back, open the project, and the scene is exactly where you left it.

## Saving and opening

- **File → Save** (`Ctrl+S`) writes the scene to the project's file. The first save (and every save after **Save As**) asks for a place; afterwards it reuses the remembered path. If no path has been set, Save behaves as Save As.
- **File → Save As…** (`Ctrl+Shift+S`) picks a new `.pss` location and becomes the project's file from then on. The dialog opens in the folder you used last time; `.pss` is added to the name if you leave it off, and if a project of that name is already in the folder PoseStudio asks before it replaces it.
- **File → Open** (`Ctrl+O`) loads a `.pss` project. Everything currently in the scene is replaced by the project's content.
- **File → Open Recent** lists the projects you opened or saved last, the latest first — up to ten, each with its full path in its tooltip. Choosing one opens it as File → Open does, asking first about unsaved changes. A project that has been moved or deleted since is taken off the list, with a message. **Clear Recent Projects** at the bottom empties the list.
- A `.pss` file given to PoseStudio on the command line — with *Open with*, or dropped onto `PoseStudio.exe` — is opened the same way once the window is up: if it cannot be read a message says why, and files that have moved are asked for as described below. So is a `.pss` file double-clicked in the [Asset Manager](asset-manager.md), after the question about unsaved changes.

A save replaces the project's file in one step: the new file is written whole or the old one stays as it was. If a save fails, a message says which file could not be written — check that the folder is still there and that you may write to it — and the project you had on disk is untouched. Saving does not interrupt what you are doing: a pose that is still settling is landed first, and a drag or a scrub in progress carries on afterwards as one undo step.

A save is tiny — kilobytes, not megabytes: the file stores references and numbers, never geometry or textures. Opening a project re-imports the figure files it names through the normal import pipeline and restores their poses, transforms, [material edits](materials.md) (the materials whose values differ from the import, by material name — every value, and each texture slot that was replaced by a file or cleared, and each material's [overlays](materials.md#overlays-tattoos-marks-and-makeup) with their controls; a replaced map and an overlay image are referenced by their paths, like the figure file itself), the environment (HDRI and every lighting dial), your [lights](lights.md) (each with its kind, place, direction, color and settings), your [cameras](cameras.md) (each with its name, place, lens and settings) and the views on top: which view you were looking through — the Perspective view, a flat view or one of the cameras — and where each of the seven views stood.

The **shading mode** is saved too, by its name in the picker: a scene set up as a cartoon opens in Cartoon Shaded, a clay study in Clay Shaded. A project saved by an earlier version names no shading mode and opens in PBR Shaded, the default — as does a project that names a mode this version does not have — whatever mode the viewport was showing. A project saved in the **Rendered** mode opens in it where this copy has a render engine; without one it opens in PBR Shaded and a message says why. Like the camera, the mode is part of how you look at the scene: changing it alone does not mark the project as changed, so switch modes and save if you want a project to open in another one.

The skeleton overlay is not saved: a project opens with it off. A project saved by a version from before the views were remembered says only where the picture was left: it opens in the Perspective view at that place — or, if it was saved from a flat view, in that flat view — with the other views at their defaults.

## If a figure file has moved

A project names every file it was built from — each figure, model and Gaussian splat scene, and each hair fitted onto a figure — by its path. If one of those files is missing when you open the project — moved, renamed, on another machine — PoseStudio asks for each missing file:

- **Choose File…** re-points the entry at the file you pick. The file dialog opens where the last replacement was found (or where the missing file used to be), and lists files of the missing one's own kind first — `.fbx` files for a missing `.fbx` — with every figure, model and capture format PoseStudio imports as its second filter. Backing out of the file dialog brings the question back; nothing is skipped by mistake;
- **Skip** leaves that object out and opens the rest of the project (a message afterwards names what was skipped); a skipped figure's hair is not asked for, and a skipped hair leaves her without it;
- **Cancel** aborts the open entirely.

The scene you had stays untouched until every referenced file is found or explicitly skipped, so a cancelled open never costs you anything.

A file that is found but can no longer be imported — a damaged file, or one with nothing in it to show — is left out as well: the import's own message says what went wrong ([Import problems](importing.md#import-problems)), and the rest of the project opens. Saving the project afterwards writes it without that object, as after a **Skip**.

## Unsaved changes

PoseStudio tracks whether the scene has changed since the last save — posing, moving a figure, moving, turning or scaling a model or a capture on the Properties tab, setting one on the floor with the Ground button, editing a material, changing a Cartoon tab or Post Processing tab setting, importing, deleting, changing the environment, and adding or changing a light or a camera all count (moving about while you look through a camera moves that camera, and counts); turning, panning or zooming one of the viewport's own views does not (see [Preferences](preferences.md) to make it count), and neither does switching the shading mode. When there are unsaved changes, **New**, **Open** and closing the window ask first:

- **Save** writes the project and continues;
- **Discard Changes** discards the changes and continues;
- **Cancel** keeps you where you are.

## The file format

The file is versioned JSON and can be read by hand:

```json
{
  "format": "posestudio.project",
  "version": 1,
  "figures": [
    {
      "source": "C:/figures/hero.duf",
      "transform": {
        "translation": [0.0, 0.0, 0.0],
        "rotation": [0.0, 0.0, 0.0, 1.0],
        "scale": [1.0, 1.0, 1.0]
      },
      "rootBone": "hip",
      "rootTranslation": [0.0, -0.31, 0.12],
      "pose": [
        ["lShldrBend", -40.0, 0.0, 3.2],
        ["rShldrBend", -40.0, 0.0, -3.2]
      ],
      "pins": ["lHand"]
    }
  ],
  "environment": {
    "hdri": "C:/hdris/studio.hdr",
    "backdropImage": "C:/pictures/bedroom.jpg",
    "settings": { "exposure": 0.65, "keyIntensity": 1.25, "backdropMode": 3, "backdropImageZoom": 120.0 }
  },
  "lights": [
    {
      "name": "Spot Light 1",
      "kind": "spot",
      "enabled": true,
      "position": [-1.3, 1.9, 1.5],
      "turnDeg": -40.0,
      "tiltDeg": 15.0,
      "color": [1.0, 1.0, 1.0],
      "intensity": 4.0,
      "radius": 0.05,
      "coneDeg": 50.0,
      "blend": 0.2,
      "castShadow": true
    }
  ],
  "cartoon": { "cartoon": 0.85, "steps": 2.0, "lineWidth": 1.8, "lines": true },
  "view": { "shadeMode": "Cartoon Shaded" },
  "camera": {
    "target": [0.0, 1.0, 0.0],
    "yaw": 0.61,
    "pitch": 0.21,
    "distance": 4.2,
    "ortho": false
  }
}
```

What the parts hold:

- **`figures`** — one row for each figure, model and capture. Each carries its pose the same way a `.pose` file does (bone rotations, the root's `@trans:` offset, pins, and — where joints are [pinned together](posing.md#pinning-joints-together) — `joinedPins`, a list of pairs of bone names; a pair whose [pin points](posing.md#moving-a-pin-point) were moved is written as an object instead, with `joints` — the pair — and `pointA` / `pointB`, each the `bone` the point rides on and its `offset` from that bone's joint), plus its transform — translation, rotation as a quaternion `[x, y, z, w]`, scale. A shape or a null made from the [Create menu](creating.md) is a row here too: its `source` is not a file but `primitive:cube` (or `wedge`, `sphere`, `cylinder`, `cone`, `torus`, `capsule`, `plane`, `cyclorama1`, `cyclorama2`) or `null:`, and opening the project makes it again.
- **`environment`** — the panorama (`hdri`), the [picture behind the figure](environment.md#a-picture-behind-the-figure) (`backdropImage`, written only while one is chosen) and the Environment tab's settings by name: `backdropMode` 3 is the Image mode, `backdropImageFit` 0 / 1 / 2 is Fill / Fit / Stretch, and `backdropImageZoom`, `backdropImageOffsetX` / `Y`, `backdropImageBrightness`, `backdropImageContrast`, `backdropImageSaturation` and `backdropImageBlur` are in the tab's percent. `backdropMode` 4 is the [Color mode](environment.md#a-color-or-a-gradient-behind-the-figure): `backdropColorFill` 0 / 1 / 2 is Solid / Linear / Radial, `backdropColorR` / `G` / `B` and `backdropColor2R` / `G` / `B` the two colors (linear values, as every color of the file), and `backdropGradientAngle` (degrees), `backdropGradientCenterX` / `Y`, `backdropGradientStart` and `backdropGradientEnd` (percent) the gradient.
- **`lights`** — a light's `kind` is `point`, `spot`, `area` or `sun`; its `position` and sizes are in metres, its angles in degrees, its `color` in linear values; an area light also has `width` and `height`, a sun `sunAngleDeg`.
- **`collections`** (not in the example) — the [Scene panel](scene-panel.md)'s collections: each an `id` (0 is the first collection), a `name`, its `order` among the collections, and its three switches, `hiddenViewport`, `hiddenRender` and `unselectable`. (Collections stand side by side; a `parent` written by a development build is read past, and such a collection opens beside the others.) Every figure, model, fitted hairstyle, light and camera then carries a `name` and an `outline` object — the `collection` it is filed in, its `order` there, and its own `hiddenViewport`, `hiddenRender` and `unselectable` (true: no click in the viewport selects it). A project without them opens with everything in one collection, shown, in renders and selectable.
- **`cartoon`** — the [Cartoon tab](cartoon.md)'s settings by name; the example shows four of them.
- **`postProcessing`** (not in the example) — the [Post Processing tab](rendering.md#the-post-processing-tab)'s settings by name, with 1 for the tab's 100. The color adjustments: `exposure` (stops), `brightness`, `contrast`, `highlights`, `shadows`, `whites`, `blacks` (−1 to 1), `saturation` (0 to 2), `vibrance` and `hue` (degrees). The grading: `lut` (the `.cube` file's path; left out when there is none), `lutStrength`, and `shadowTint`, `midtoneTint`, `highlightTint` (each a linear color, three numbers from 0 to 1). The lens effects: `distortion` (−1 to 1), `chromaticAberration`, `vignetteStrength`, `vignetteRadius`, `vignetteSoftness`, `lensSoftness`, `lensFlare`. Bloom and glare: `bloomStrength`, `bloomRadius`, `bloomThreshold`, `bloomSoftness`, `bloomTint`, `halationStrength`, `halationRadius`, `halationTint`. The enhancement: `sharpness`, `sharpenRadius` (pixels), `clarity`, `texture`, `dehaze`. The grain: `filmGrain`, `grainSize` (pixels), `grainRoughness` and `coloredGrain` (true or false). A setting a project does not name has its default, so a project saved before a setting existed opens as it looked; lens effects an older project stored inside a camera are read past.
- **`view`** — the shading mode, by the name the picker shows it under (capitals do not matter); a name this version does not have, and a file with no `view`, open in PBR Shaded.
- **`camera`** — its `yaw` and `pitch` are in radians.

**Paths are absolute.** A project opened on another computer, or after the files were moved, asks where each figure, model or capture file is (above). A panorama that is not where the project says is looked for by its file name among the panoramas PoseStudio knows of — the stock ones and your library's — and only if none has that name is the default environment left in its place. A backdrop picture is looked for the same way, in the `Backdrops` folders of the *Built-In* library and of your own; if none has its name the backdrop is turned off, and the log says so. The Post Processing tab's color LUT likewise, in the `LUTs` folders: if none has its name the picture is left without a LUT.

**What is absent keeps its default.** Every part but the `format` marker and the `version` may be left out, and so may any value inside one: a project with no `lights` has none, one with no `cartoon` or `view` — every project saved before those existed — opens with the Cartoon tab's defaults in PBR Shaded. Unknown fields are ignored, so a file written by a newer version opens in an older one; a file from a newer major version is rejected with an explanation rather than guessed at.

**A damaged file is rejected whole**, and the current scene is never half-replaced: text that is not JSON, a missing or wrong `format` marker or `version`, a part that is not the kind of thing it should be, a value that is not a number where one belongs, a number too large to be one. The message names what was wrong and where — which figure or light entry, which value. A material or overlay value that a hand edit has put outside the range its setting can take — an index of refraction below 1, say — is held to that range rather than refused.

A scene that cannot be stored — one holding a value that is not a finite number, which should not happen and has happened after damaged input — is not written at all: the message names the value, and the file that was there is left as it was.
