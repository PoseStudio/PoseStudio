# Troubleshooting

## The viewport says Vulkan is unavailable

*"3D viewport unavailable. Could not create a Vulkan instance — check that your GPU supports Vulkan and that your graphics drivers are up to date."*

PoseStudio renders with Vulkan, which needs a graphics driver that provides it. Every current driver from NVIDIA, AMD and Intel does; the usual causes are an old driver, a virtual machine or remote desktop session without GPU access, or a very old GPU. Install the latest driver from your GPU maker's site and start PoseStudio again. The rest of the application (the Asset Manager, Preferences) works meanwhile, and the viewport comes back once Vulkan does.

## The application will not start

- *Missing VCRUNTIME140.dll* or *vulkan-1.dll*: the release packages bundle both next to the executable. If you copied `PoseStudio.exe` somewhere on its own, copy the whole folder.
- A console message *"PoseStudio cannot launch without a valid database connection"* means the settings database could not be opened — usually a permissions problem with `%APPDATA%\PoseStudio`. Check that the folder is writable, or delete it to start fresh (you lose your libraries, collections and preferences; your files are untouched).

## A figure will not import

- **"Content Folder Needed" / "Locate Content Folder…"** — the preset's `data` folder was not found. Point PoseStudio at the folder that directly contains `data`; see [Importing Content](importing.md#when-the-figures-data-cannot-be-found). It is remembered for next time.
- **"This file may be a pose, material, or other preset rather than a figure."** — only character presets import. Pose and material presets in that format are not supported yet.
- **The import takes long** — a fully textured character takes some seconds while its textures decode and its correctives are prepared; the progress dialog names each stage. A debug build (the window title says so) is much slower.
- **"Could not import …"** for an `.obj`, an `.fbx`, a glTF, a USD or a Gaussian splat file — the line under it is the reason. For an `.obj`, *the file holds no faces* means it has only vertices, lines or points, which are not a model, and *the file is gzip-compressed* means it is a compressed download that was saved under an `.obj` name: unpack it with an archive tool and import the file that comes out. The other reasons are listed under [Import problems](importing.md#import-problems).
- **A file given on the command line does not appear, and nothing is said** — a file handed over at start-up may be imported before the window is ready, without dialogs. The log has the reason (see [Seeing what PoseStudio is doing](#seeing-what-posestudio-is-doing)); or import the file from **File → Import** to be told.

## The figure looks wrong

- **A character comes in with the base figure's shape, or with a plain head on her own body**: one of her morph files is not in the content folders PoseStudio knows — a character built on another needs that one's files as well. The log names each shape that was applied and warns about each that was not, with the file it looked for (see [Seeing what PoseStudio is doing](#seeing-what-posestudio-is-doing)); install the content, or locate its folder ([Importing Content](importing.md#when-the-figures-data-cannot-be-found)), and import again.
- **Her hair, eyelashes or clothes are missing**: they were saved as separate figures in the character's file, and only the character is imported from such a file so far. See [Importing Content](importing.md#a-file-that-holds-several-figures).
- **Skin looks like wet plastic** in the PBR mode: lower **Specular** under Image-Based Lighting, or try a less glossy environment. Most skin materials render as intended; the remaining cases are content whose maps were authored for another renderer.
- **The figure is dark**: raise **Exposure**, or switch the HDRI — some panoramas are much dimmer than others.
- **A black or missing texture**: the texture file the material refers to is not where the preset expects it. PoseStudio skips textures it cannot decode and uses the material's color.
- **Skin details sit slightly off** — a seam across the scalp, a patch of mismatched skin on the back, the throat's notch out of place: the figure's maps are painted on a UV layout other than the one its materials name. PoseStudio reads each zone through the layout its material names, so this only happens when the content itself names the wrong one.
- **A normal map seems to do nothing, or Normal Strength only makes the surface darker**: look at the map itself. Its flat areas should be a periwinkle blue (128, 128, 255). If they are a pale lavender, the file has been through a color curve — which is what a converter or an image editor does when it treats a normal map as a picture, an EXR map saved as a JPEG for one — and every point of it leans to one side. The same set's **roughness** map has then usually been through the same curve and reads much rougher than it was made. Use the set's own JPEG or PNG files instead of converted ones. If the map's color is right and it still only shifts the light, it is probably not a tangent-space normal map: a height map belongs in the **Bump** slot. And some normal maps are simply faint — raise **Normal Strength** above 100.
- **A normal map's relief looks inside out** — pressed in where it should stand out, lit as if from below: the map is DirectX-style. Tick **Flip Normal** in the Materials tab's Geometry section ([Normal maps: OpenGL and DirectX](materials.md#normal-maps-opengl-and-directx)).
- **A displacement map does nothing**: displacement shows in a render and in the **Rendered** viewport mode only, not in PBR Shaded. It needs a map in the Displacement slot, a **Strength** other than 0 (centimetres: 1 to 5 is typical) and the section's switch on; on a coarse object raise **Subdivision** to 3 or more, or there are no points for the map to move.
- **A displaced object is torn into shards**: the Strength is far too high — it is in centimetres, so 100 is a metre. Try 1 to 5.
- **A model looks faceted — every polygon shows** — or **too soft, its hard edges rounded off**: that is the Materials tab's **Smooth by Angle** (the Geometry section). Turn it on, or change its **Smoothing Angle**, for the zone; with *Edit matching zones together* on, the object's other zones follow. See [Smooth shading](materials.md#smooth-shading). Its outline stays polygonal either way — that is the model's own resolution.
- **The figure floats or sinks**: press the **Ground** button. Figures import on the floor; loading a pose file, turning joints with `B` / `S` / `T` or the Transform tab, or lifting her with Ctrl + drag can leave her off it.

## A render will not start, or looks wrong

- **"This copy of PoseStudio has no render engine"**: the engine is a separate part of the application, the `engines` folder beside it. See [Rendering](rendering.md#if-this-copy-has-no-render-engine).
- **The render fails to start on the graphics card**: update the card's driver — the engine's graphics-card programs need a current one — or choose the processor under **Device** in the Render window. The processor always works.
- **The first render on a graphics card takes a while to begin**: the card's programs are prepared the first time and kept; later renders start at once.
- **The picture is grainy**: turn **Denoise** on, or raise **Samples**.
- **The picture is not what the viewport shows**: the viewport must be in **PBR Shaded** to be the preview of a render, and a few of its dials have no counterpart in one — see [Where a render differs from the viewport](rendering.md#where-a-render-differs-from-the-viewport). The **Rendered** shading mode shows exactly what a render will.
- **My lights cast no shadows in the viewport**: the PBR Shaded mode draws shadows for the Environment tab's key light only. Switch the shading picker to **Rendered**, or render, to see every light's shadow — see [Lights](lights.md#what-the-viewport-shows-and-what-a-render-adds).
- **The Rendered mode keeps showing the PBR picture**: it does while you are posing, while a final render is running in the Render window, and in VR Mode; the line under the viewport's control strip says which. If it never changes, look at that line: *Rendered: starting…* on a graphics card's first use takes a few seconds.
- **The Rendered mode is slow to clear up**: it is running on the processor, or on a small graphics card. Choose a faster **Device** in the Render window, then pick Rendered again.
- **A Gaussian splat scene is missing from the render**: the status line then says it could not be drawn at that size — the graphics card had no room for it. Render at a smaller size, or close other programs that use the card. See [Gaussian splat scenes in a render](rendering.md#gaussian-splat-scenes-in-a-render).
- **My figure's shadow does not show on a capture's floor**: the capture's floor has to lie on the grid's plane, within a few centimetres. Select the capture and move it up or down with the Transform tab's **Up-Down** until its ground meets the grid; and check that **Shadows** is on in the Environment tab.
- **Hair in front of a capture looks thinner in the viewport than in a render**: the viewport keeps the solid part of each strand in front of the capture and lets its soft fringe go; a render blends every strand against the capture.

## Posing does not do what I expect

- **The joint I clicked is not the one I wanted**: a click takes the skin in front of the pointer and the joint that moves that skin, never a part hidden behind it (see [Grabbing a joint](posing.md#grabbing-a-joint)). Turn on **View → Show Skeleton** to see where the joints are, or click a little closer to the joint you mean.
- **Dragging orbits the camera instead of posing**: the press did not land on the figure — or a prop or a capture in front of her took it. Press on her skin, where nothing stands in front of it.
- **The hand stops short of the cursor**: the arm is at full reach and the body has leaned as far as its balance allows. Take the hips along, or let a foot step first (drag the hips or the chest).
- **She will not go lower / will not stand up**: a kneeling body is stopped by its thighs over the planted knees — drag the hips *back* to sit onto the heels. To get up from a kneel or a sit, drag the hips or the chest *up*.
- **A pinned joint holds a drag back**: unpin it (`P`, or *Unpin All Joints* in the context menu). Orange markers show the pins.
- **Her breasts, buttocks or thighs do not move**: check the switches in the **Soft Body Physics** tab. The buttocks and the thighs only jiggle with a quick move — a slow drag, or a pose by itself, leaves them as sculpted. The breasts' motion is sized by the bust read off her mesh at import — a flat chest gets none, and a small bust very little; raise **Softness** to see more. A model with no skeleton (a static scan) has no soft body. See [Soft breasts](posing.md#soft-breasts).
- **A calf passes through a thigh, or a forearm through an upper arm**: check **Flesh presses together where a limb folds** in the **Soft Body Physics** tab (and the tab's master switch, and that the group's **Amount** is not at 0). A heel against a buttock, a thigh against the belly or an arm against the chest still pass through each other: only the fold of one joint is worked out. See [Folded knees and elbows](posing.md#folded-knees-and-elbows).
- **A folded knee or elbow looks too squashed, or not squashed enough**: the **Knees and Elbows** group's **Amount (%)** in the **Soft Body Physics** tab sets how far the flesh presses and swells there. 100 is the amount worked out for the figure's own shape. If one part still looks as if it passes into the other rather than pressing against it, turn the Amount up — the lips beside the crease get rounder and the crease deeper; if the flesh beside the crease looks too full, turn it down.
- **Delete or P does nothing**: the viewport needs keyboard focus — click in it first.
- **Undo is empty after deleting a model**: deleting a model clears the whole undo history (deleting a light does not: it is an undo step). File → New clears it too.
- **Opening a project says a file is missing**: the project names each figure, model and capture by the path it was imported from; if the file moved, choose it again in the dialog, or skip it to open the rest. See [Project Files](project-files.md#if-a-figure-file-has-moved).

## Assets do not appear

- **A folder shows no assets**: only files with a same-named image beside them are listed (see [The Asset Manager](asset-manager.md#what-shows-up-as-an-asset)). Add a preview image with the file's name, and Refresh.
- **A library is missing from the tree**: its folder no longer exists or is not reachable (an unplugged drive). Reconnect it and Refresh, or remove it in Preferences → Assets.
- **An HDRI has no thumbnail**: put an image with the panorama's name beside it. `.webp` previews need Qt's optional image formats, which the release packages include.
- **New HDRI files do not show**: they must be `.hdr` or `.exr`, under `Documents\My PoseStudio Library\HDRIs` (or its subfolders; the folder is `hdri` in a library made by a version up to 0.4.4 — **Open HDRI Folder…** at the bottom of the menu opens the one in use); the menu rescans every time it opens.
- **The HDRI menu is empty, or the Materials Library has no *Built-In* root**: the stock content is missing from the application's folder. It lies in the `Built-In` folder next to the executable (its `HDRIs` and `Materials` folders); install PoseStudio again, or unpack the portable zip again, to put it back.
- **A stock material has no Rename, Move or Delete**: the *Built-In* library belongs to the application, and an update replaces it. Put the material on a surface and **Save** it under your own name to get a copy you can change.

## Seeing what PoseStudio is doing

PoseStudio logs what it does to its console output — imports, the ping, the update check, warnings about content it skipped. To see the log on Windows, start it from a terminal with the environment variable `QT_FORCE_STDERR_LOGGING=1` set:

```
set QT_FORCE_STDERR_LOGGING=1
PoseStudio.exe
```

For an imported character the log has a line `[figure] shape: … morphs applied (…)` naming the shapes that made her, and a warning `[figure] shape: NOT applied —` for each shape that could not be applied, with its reason: its file is not under any content folder (the path it was looked for at is given), or it was made for another figure. A warning `[figure] left out: …` names a part of her that could not be read and was left out while the rest came in — a material, or a pose corrective made for another figure or written in a way PoseStudio does not read.

## Starting over

**Edit → Preferences → Factory Reset** wipes the settings database and restarts PoseStudio as if freshly installed. Your files — content, HDRIs, poses — are not touched.

## Reporting a problem

Problems and ideas go to the project's [GitHub issues](https://github.com/PoseStudio/PoseStudio/issues). Include the version (Help → About PoseStudio, or the window title), what you did, and what happened; for a posing problem, the `.pose` file and which figure generation it was on is the most useful thing you can attach.
