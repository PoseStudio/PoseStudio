# Preferences

**Edit → Preferences** opens the settings dialog. Its pages are listed down the left side: General, Interface, Selection, Assets, Input, Navigation, VR, System and Factory Reset. Every setting takes effect as soon as you change it, and **Close** is the only button. Settings are kept in PoseStudio's database in your user profile, so they survive upgrades and moving the application.

Four of the pages — **Interface**, **Input**, **Navigation** and **System** — are placeholders: they name the settings that are planned (appearance, keyboard bindings, viewport navigation, performance and storage) and hold none yet. The others are described below, in the dialog's order.

Not everything that is remembered between sessions is in this dialog. The soft-body switches and dials live on the side panel's **Soft Body Physics** tab (see [The Soft Body Physics tab](posing.md#the-soft-body-physics-tab)), and the Render window keeps its own settings.

## General

**Send an anonymous install ping** (on by default). Each time it starts, PoseStudio lets the project's server know that this installation exists. The page lists exactly what the ping carries — an install ID, the version, your operating system and CPU type, installer or portable, the Qt version and the time — and nothing else. Below the toggle the page shows your **Install ID**, or *not created yet* if no ping has been sent. Builds without a ping key say so and never send anything. See [Privacy and Updates](privacy-updates.md).

**Send error reports** (off until you say yes). When PoseStudio crashes, fails at something or stops answering, it can send a report to its developers so the fault can be found and fixed. The first time there is something to send, PoseStudio asks; this box is the same answer, and you can change it at any time. The page says what a report holds and what is taken out of it — file and folder names, your user name and your computer's — and **Show an Example Report…** shows one, whole, as your computer would send it now. **Open Log Folder** opens the folder of PoseStudio's session logs, which stay on your computer. Builds without a report key say so and never send anything. See [Error reports](privacy-updates.md#error-reports) and [The log](privacy-updates.md#the-log).

**Check for updates at startup** (on by default). A few seconds after launch PoseStudio asks GitHub for the latest release and tells you when a newer one exists. Nothing but the request is sent. **Help → Check for Updates…** does the same on demand.

**Show What's New after an update** (on by default). The first time a new version of PoseStudio starts, a window with that version's release notes opens once the splash screen is dismissed — see [Privacy and Updates](privacy-updates.md#whats-new-after-an-update). **Help → What's New…** opens the same window on demand.

**Count camera changes as unsaved** (off by default). Moving the camera — orbiting, panning, dollying, switching named views, framing the selection — does not mark a project dirty, so closing the window or starting a new scene after a camera move asks nothing. Turn this on if you want a changed framing to count as an unsaved change; the camera is always saved with the project file either way.

## Selection

How the viewport marks what is selected, and what a click would select. The **Selection** button at the right end of the viewport's strip opens this page directly. There are three marks, and each has its own switch, **Color** and **Opacity**:

- **Object Outline** — the line drawn around the selected object (a figure, a model, a Gaussian splat scene).
- **Joint Highlight** — the tint on the part of the body a selected joint moves: the thigh when you click a thigh, the whole face when you click the head.
- **Hover Highlight** — the faint veil on the part of a figure under the pointer: the part whose joint a click there would select, shown before you click.

The outline and the joint highlight start as the same blue, the outline at 100 and the highlight at 75. The hover highlight starts white, at 50.

- **Color**: click the swatch for a color picker. The color changes in the viewport as you choose, behind the dialog; **Cancel** puts it back.
- **The checkbox in front of each title** is that mark's switch. Switched off, the mark is not drawn, and its color and opacity are kept for when you switch it back on.
- **Opacity**: 0 to 100. Drag across the field or click it to type. At 0 the mark is not drawn at all.
- The small button beside each row returns that one setting to its default.

A change shows in the viewport at once, so select an object or click a joint *before* opening Preferences and watch it as you adjust.

The joint highlight is a **tint**: the part keeps its own light and shadow and takes the color's hue. A dark blue and a bright blue therefore tint alike; white brightens and greys the part a little; only a color close to black darkens it. If you want the highlight stronger or fainter, use its Opacity.

The hover highlight is deliberately quieter. White, its default, lays a pale grey veil over the part: skin loses some of its color, and a surface that is white already — in the Clay or Matcap shading modes — is dimmed a little instead, so the veil shows in every shading mode. Any other color tints the part with that color. The part that is selected never shows it (it has the Joint Highlight), and it is never part of a render. Untick **Hover Highlight** if you would rather have nothing follow the pointer.

These are settings of the application, not of a scene: they are not saved in project files, and **File → New** leaves them alone.

## Assets

The list of your **asset libraries** — the folders the [Asset Manager](asset-manager.md) browses. The *Built-In* library is always present and is not listed here.

- **Add Asset Folder…** opens a folder chooser (starting next to the folder you added last). Pick the root folder of a content library. A folder that is already registered is refused with a note saying so.
- **Remove Selected** unregisters the selected folder. Nothing is deleted from disk, and any Favorites (and its folders) that point into it keep their entries.
- **Double-click** a library to jump the Asset Manager to it; the dialog closes so you can see it.

The Asset Manager updates as soon as you add or remove a library.

**Copy texture files when saving a material** (on by default) decides where a saved material's textures live. On, saving a material copies the image files it uses into a `.textures` folder beside it — each file once — so the material keeps working when its folder is moved, shared or opened on another computer. Off, the material refers to the files where they are and stops finding them if they move — except a map that has no file of its own to refer to (one channel of a packed picture, a glossiness picture read inverted), which is written out beside the material either way. See [Where the textures go](materials.md#where-the-textures-go).

**AI models folder** is the one folder where the Render window's [AI Enhance](rendering.md#the-model) pass finds its models: it is laid out as ComfyUI's models folder is — the standard model is downloaded into its `diffusion_models`, `text_encoders` and `vae` folders, a model file of your own put in its `checkpoints` folder (or `diffusion_models`, for a diffusion model alone) is in the pass's **Model** list, and a LoRA put in its `loras` folder is in its LoRA lists (see [The model](rendering.md#the-model)). **Change Folder…** chooses another (a drive with more room, or ComfyUI's own `models` folder), **Open Folder** opens it, and **Use Default** goes back to `AppData\Local\PoseStudio\AI Models` in your user profile. Changing the folder moves nothing: the models already in the old one stay there until you move them, and the standard model is downloaded again into the new folder when AI Enhance next needs it.

## VR

**Enable VR support** (off by default). PoseStudio connects to the headset runtime (Meta Quest Link, Virtual Desktop, SteamVR — anything that speaks OpenXR) as it starts, so turning this on takes a restart; **View → VR Mode** offers the restart itself the first time you choose it. **Status** says what the startup found: the headset and runtime that are ready, or why VR Mode cannot start. **Render scale** is the resolution each eye is rendered at, as a fraction of the headset's recommended size — lower it if the headset image stutters, raise it on a strong GPU. **Reduced effects in the headset** skips the skin's subsurface blur and the bloom per eye for a lighter GPU. **Splat scale** is the most of each eye's size a Gaussian splat scene is drawn at (1.00 by default): the splats are the dearest part of a headset frame, so PoseStudio lowers their size on the fly when a frame runs late and raises it back toward this as the GPU finds room. All three apply when VR Mode next starts. See [VR Mode](vr.md).

## Factory Reset

Resets PoseStudio to its first-launch state: the list of asset folders, your favorites and their folders, and every preference are forgotten, and the application restarts as if freshly installed. **Nothing on disk is deleted** — your library folders and their files stay where they are, *My PoseStudio Library* and your HDRIs included; only what PoseStudio remembers is reset. At the restart the default library is registered again, and a new install ID is made when the next ping is sent.

The button is disabled until you type **RESET** into the box, in any case. If the scene has unsaved changes you are asked about them first — **Save**, **Discard Changes** or **Cancel** — before anything is reset, and **Cancel** leaves everything as it was. Otherwise there is no further confirmation, and there is no undo.
