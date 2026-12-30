# Getting Started

This page takes you from a fresh install to your first posed figure.

## System requirements

- **Windows 10 or 11** (64-bit). Builds for macOS and Linux are planned; the code is cross-platform, but only the Windows build is currently tested and shipped.
- A graphics card and driver with **Vulkan** support. Any GPU from the last several years qualifies — if PoseStudio cannot create a Vulkan instance, the application still starts but the 3D viewport is replaced by a message asking you to update your graphics driver (see [Troubleshooting](troubleshooting.md#the-viewport-says-vulkan-is-unavailable)).
- For photoreal renders on the graphics card (optional): an NVIDIA GeForce GTX 16 or RTX 20 series card or newer. Every computer can render on its processor; see [Rendering](rendering.md#the-device).
- Enough memory for your content: a fully textured character figure can use several hundred megabytes of graphics memory, as its textures are decoded at up to 4096 × 4096 pixels.

## Installing

Releases come in two forms, both from the project's [GitHub releases page](https://github.com/PoseStudio/PoseStudio/releases):

- **The installer** — a per-user install that needs no administrator rights. It installs the application with its stock content (the *Built-In* library: the base figures, materials, lighting environments and backdrop pictures), adds Start Menu entries and an uninstaller, and lets a later version upgrade in place. Nothing is written into your Documents folder.
- **The portable zip** — unzip anywhere and run `PoseStudio.exe`. Nothing is written outside your user profile.

Both bundle everything the application needs, including the Visual C++ runtime, the Vulkan loader and the Cycles render engine. The installer is not code-signed yet, so Windows SmartScreen may warn on first launch; choose *More info → Run anyway* if you downloaded it from the releases page.

## First launch

On its first start PoseStudio:

- Creates its settings database in your user profile (`AppData\Roaming\PoseStudio` on Windows). Your asset folders, favorites and preferences live there — not next to the executable.
- Creates **My PoseStudio Library** in your Documents folder and registers it as an asset library. This is the home for your own content: HDR environments you add go into its `HDRIs` subfolder, pictures for the backdrop into its `Backdrops` subfolder, color LUTs into its `LUTs` subfolder, materials you save into its `Materials` subfolder. It starts empty. The content PoseStudio ships with — the stock lighting environments and materials — is not copied there: it stays in the application's own library, *Built-In*, and is listed together with yours (see [Where things live](#where-things-live)).
- Shows the splash screen. Click anywhere to dismiss it — the same screen is **Help → About PoseStudio**.

A few seconds after every launch the application sends an anonymous "this install exists" ping and checks GitHub for a newer release. Both can be turned off in **Edit → Preferences → General**; see [Privacy and Updates](privacy-updates.md) for exactly what is sent.

## The window at a glance

- The **menu bar** — File, Edit, View, Render and Help.
- The **3D viewport** fills most of the window. In its top-right corner floats a strip of controls, from left to right: the Render button, the shading picker, the camera-view picker, and the VR, Home, Ground, Skeleton and Selection buttons.
- The **Scene panel** at the top right lists everything in the scene as a tree: click a row to select it, hide it with the eye at its right, and open a figure's row to reach its bones. See [The Scene Panel](scene-panel.md).
- The **side panel** under it has eight tabs on its left edge: **Asset Manager** (your content), **Transform** (the figure's place and the selected joint's rotation), **Materials** (the selected object's surfaces), **Materials Library** (the stock materials and your own, on disk), **Soft Body Physics** (how the breasts, the buttocks, the thighs and the hair move, and how flesh presses together at folded knees and elbows), **Environment** (the scene's lighting), **Lights** (lamps and spotlights of your own) and **Camera** (cameras of your own, each with a real camera's lens and settings). The render settings — Cycles, AI Enhance, the cartoon renderer's style and the picture's post processing, beside a Performance tab that watches the computer — are tabs of the **Render window** (**Render → Show Render Window**). Drag the divider between the viewport and the panel to resize them.

[The Interface](interface.md) describes each part in detail.

## Your first figure

PoseStudio does not come with a figure you can pose yet: the two *Reflex* entries of the Built-In library are placeholders for its own base figures, and double-clicking one imports nothing. You bring a rigged character of your own — in the native figure format, or as an FBX, glTF, VRM or USD file.

1. **Import a figure.** Use **File → Import → .DUF (DUF File)** and pick a character preset — or the entry for an `.fbx`, glTF, VRM or USD character — or add the folder that holds your figures as an asset library (**Edit → Preferences → Assets → Add Asset Folder…**, or right-click the Asset Manager's tree → **Manage Asset Folders**) and double-click one in the Asset Manager. A progress dialog shows the stages (reading, decoding textures, baking ambient occlusion, uploading); a fully textured figure takes some seconds. The figure lands standing on the floor, facing you; the camera does not move, and the default view fits a standing figure. If PoseStudio asks you to locate a content folder, see [Importing Content](importing.md#when-the-figures-data-cannot-be-found).
2. **Look around.** Drag on empty space to orbit, drag with the middle button to pan, roll the wheel to zoom. Press `1`, `3` or `7` for the front, right and top views, `5` to come back to the Perspective view where you left it (`Ctrl+5` or the strip's **Home** button puts the view you are in back at its default).
3. **Pose.** Drag any part of the body. Grab a hand and pull it up — the arm raises and the body leans; pull further and she rises on her toes. Grab the hips and pull them down — she crouches. Take the hips back and she steps. Release, and the pose is kept; `Ctrl+Z` undoes it. [Posing](posing.md) explains everything the body does, and [Poses Step by Step](poses.md) shows how to make a kneel, a sit, a lie-down, all fours and more.
4. **Light it.** Open the **Environment** tab, pick an HDRI from the list, and adjust exposure and the key light. The picture updates live.
5. **Save your work.** **File → Save** (`Ctrl+S`) writes the whole scene — the figure, its pose, the lighting and the camera — to a `.pss` project file you can open again with **File → Open**; see [Project Files](project-files.md). **File → Save Pose…** writes just the figure's pose to a `.pose` file you can load onto any figure later; see [Pose Files](pose-files.md).

## Where things live

| What | Where |
| --- | --- |
| Your settings, asset libraries, favorites | `%APPDATA%\PoseStudio\posestudio.db` |
| Your content library (what you add and save) | `Documents\My PoseStudio Library` |
| Your HDR environments | `Documents\My PoseStudio Library\HDRIs` (subfolders become categories; `hdri` in a library made by a version up to 0.4.4) |
| Your saved materials | `Documents\My PoseStudio Library\Materials` (subfolders become categories) |
| Your backdrop pictures | `Documents\My PoseStudio Library\Backdrops` (subfolders become categories) |
| Your color LUTs (`.cube`) | `Documents\My PoseStudio Library\LUTs` — where the Post Processing tab's **Import LUT…** puts them |
| The *Built-In* library — the stock content | The `Built-In` folder, next to the executable |
| The base figures (*Reflex*), the stock materials, the stock HDR environments, the stock backdrop pictures and the stock color LUTs | Its `Reflex`, `Materials`, `HDRIs`, `Backdrops` and `LUTs` folders (the panoramas in `HDRIs\Poly Haven` and the pictures in `Backdrops\Wikimedia Commons`, named for where they come from; the LUTs in `LUTs\PoseStudio` are PoseStudio's own) |
| AI Enhance's models and your LoRAs | `%LOCALAPPDATA%\PoseStudio\AI Models`, or the folder chosen under **Edit → Preferences → Assets** — laid out as ComfyUI's models folder: `checkpoints`, `diffusion_models`, `loras`, `text_encoders`, `vae` (see [The model](rendering.md#the-model)) |
| Poses and projects you save | Wherever you choose; the last folder of each is remembered |

**Two libraries, by who owns them.** The *Built-In* library is PoseStudio's: it has a folder for each kind of content — `Reflex` for the base figures (Reflex is PoseStudio's base character), `Materials`, `HDRIs`, `Backdrops`, `LUTs` — and it is installed with the application, replaced when you update, and removed when you uninstall, and PoseStudio does not let you rename, move or delete what is in it. *My PoseStudio Library* is yours: no installer writes into it and no update touches it. The Environment tab's HDRI menu, the Asset Manager and the Materials Library tab show both together, the stock content first. To change a stock material, put it on a surface, adjust it, and **Save** it under a name of your own — it goes into your library. Do not put your own files into the application's `Built-In` folder: an update may replace them.

Nothing you import is copied or modified: PoseStudio reads your files where they are.
