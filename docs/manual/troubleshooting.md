# Troubleshooting

## The viewport says Vulkan is unavailable

*"3D viewport unavailable. Could not create a Vulkan instance — check that your GPU supports Vulkan and that your graphics drivers are up to date."*

PoseStudio renders with Vulkan, which needs a graphics driver that provides it. Every current driver from NVIDIA, AMD and Intel does; the usual causes are an old driver, a virtual machine or remote desktop session without GPU access, or a very old GPU. Install the latest driver from your GPU maker's site and start PoseStudio again. The rest of the application (the Asset Manager, Preferences) works meanwhile, and the viewport comes back once Vulkan does.

## The application will not start

- *Missing VCRUNTIME140.dll* or *vulkan-1.dll*: the release packages bundle both next to the executable. If you copied `PoseStudio.exe` somewhere on its own, copy the whole folder.
- A message *"PoseStudio cannot start: its settings database could not be opened"* names the database file and the reason. It is usually a permissions problem with `%APPDATA%\PoseStudio`, a full drive, or another program holding the file. Check that the folder is writable, or delete it to start fresh (you lose your libraries, collections and preferences; your files are untouched).

## A figure will not import

- **"Content Folder Needed" / "Locate Content Folder…"** — the preset's `data` folder was not found. Point PoseStudio at the folder that directly contains `data`; see [Importing Content](importing.md#when-the-figures-data-cannot-be-found). A folder that makes the import work is remembered for next time.
- **"This file may be a pose, material, or other preset rather than a figure."** — only character presets import from File → Import. A **shader preset** (one surface) goes on an object through the Materials tab's **Import** button instead ([Shader presets](importing.md#shader-presets-duf)), and a **material preset** (an object's named surfaces) is put on the objects already in the scene ([Material presets](importing.md#material-presets-duf)); pose presets in that format are not read yet.
- **The import takes long** — a fully textured character takes some seconds while its textures decode and its correctives are prepared; the progress dialog names each stage. A debug build (the window title says so) is much slower.
- **"Could not import …"** for an `.obj`, an `.fbx`, a glTF, a USD or a Gaussian splat file — the line under it is the reason. For an `.obj`, *the file holds no faces* means it has only vertices, lines or points, which are not a model, and *the file is gzip-compressed* means it is a compressed download that was saved under an `.obj` name: unpack it with an archive tool and import the file that comes out. The other reasons are listed under [Import problems](importing.md#import-problems).
- **A file given on the command line does not appear, and nothing is said** — a file handed over at start-up may be imported before the window is ready, without dialogs. The log has the reason (see [Seeing what PoseStudio is doing](#seeing-what-posestudio-is-doing)); or import the file from **File → Import** to be told.

## The figure looks wrong

- **A character comes in with the base figure's shape, or with a plain head on her own body**: one of her morph files is not in the content folders PoseStudio knows — a character built on another needs that one's files as well. The log names each shape that was applied and warns about each that was not, with the file it looked for (see [Seeing what PoseStudio is doing](#seeing-what-posestudio-is-doing)); install the content, or locate its folder ([Importing Content](importing.md#when-the-figures-data-cannot-be-found)), and import again.
- **Her hair, eyelashes or clothes are missing**: they were saved as separate figures in the character's file, and only the character is imported from such a file so far. See [Importing Content](importing.md#a-file-that-holds-several-figures). A hair that comes as a preset of its own is fitted onto her by importing it: see [Fitting hair onto a figure](importing.md#fitting-hair-onto-a-figure).
- **A hair preset is not fitted**: the message says why. Strand-based hair (whose strands its own application generates when it renders) and clothing are not supported yet, and a hair preset fits only a figure imported from a `.duf` — import that figure first, and select it if there are several.
- **Hair looks thin or see-through in the viewport**: it should not in any lit mode but Cartoon Shaded, which cuts hair solid on purpose; see [Hair and other textured cards](shading.md#hair-and-other-textured-cards). A hair's own material can make it so: check its **Opacity** on the Materials tab, with the hair selected.
- **A click on her head selects her hair, not her**: a hair fitted onto her is an object of its own, so that its materials can be changed; a click on it selects it. A drag that starts on the hair still poses her, a Shift- or Ctrl-click on it takes her joint under it, and a click on her where no hair covers her selects her.
- **Skin looks glossier than you expect**: first check that the picture is not an **AI Enhance** result — at a high **Strength** that pass adds gloss, freckles and blemishes of its own; hold **Compare** in the Render window to see the render itself. The pass can also add small spots and marks to a face: type *blemishes, spots, wrinkles* in its **Negative prompt** box (the pass then takes nearly twice as long), or lower the Strength. Then: to tone skin down in the viewport, lower **Specular** under Image-Based Lighting (a render does not read it); to change the skin itself, raise its **Roughness** on the Materials tab. (Up to version 0.5.1 skin could look wet for three reasons that are fixed: characters made with the newer skin shader had their glossy layer read four times too strong, in the viewport and in a render alike; in the PBR mode a sunlit panorama covered skin in small sharp highlights; and the PBR mode reflected the environment twice as brightly as a render.)
- **The figure is dark**: raise **Exposure**, or switch the HDRI — some panoramas are much dimmer than others.
- **A black or missing texture**: the texture file the material refers to is not where the preset expects it. PoseStudio skips textures it cannot decode and uses the material's color.
- **Skin details sit slightly off** — a seam across the scalp, a patch of mismatched skin on the back, the throat's notch out of place: the figure's maps are painted on a UV layout other than the one its materials name. PoseStudio reads each material through the layout it names, so this only happens when the content itself names the wrong one.
- **A normal map seems to do nothing, or Normal Strength only makes the surface darker**: look at the map itself. Its flat areas should be a periwinkle blue (128, 128, 255). If they are a pale lavender, the file has been through a color curve — which is what a converter or an image editor does when it treats a normal map as a picture, an EXR map saved as a JPEG for one — and every point of it leans to one side. The same set's **roughness** map has then usually been through the same curve and reads much rougher than it was made. Use the set's own JPEG or PNG files instead of converted ones. If the map's color is right and it still only shifts the light, it is probably not a tangent-space normal map: a height map belongs in the **Bump** slot. And some normal maps are simply faint — raise **Normal Strength** above 100.
- **A normal map's relief looks inside out** — pressed in where it should stand out, lit as if from below: the map is DirectX-style. Tick **Flip Normal** in the Materials tab's Geometry section ([Normal maps: OpenGL and DirectX](materials.md#normal-maps-opengl-and-directx)).
- **A displacement map does nothing**: displacement shows in a render and in the **Rendered** viewport mode only, not in PBR Shaded. It needs a map in the Displacement slot, a **Strength** other than 0 (centimetres: 1 to 5 is typical) and the section's switch on; on a coarse object raise **Subdivision** to 3 or more, or there are no points for the map to move.
- **A displaced object is torn into shards**: the Strength is far too high — it is in centimetres, so 100 is a metre. Try 1 to 5.
- **A model looks faceted — every polygon shows** — or **too soft, its hard edges rounded off**: that is the Materials tab's **Smooth by Angle** (the Geometry section). Turn it on, or change its **Smoothing Angle**, for the materials selected in the list (**Ctrl + A** in the list selects all of the object's, to smooth them alike). See [Smooth shading](materials.md#smooth-shading). Its outline stays polygonal either way — that is the model's own resolution.
- **The figure floats or sinks**: press the **Ground** button. Figures import on the floor; loading a pose file, turning joints with `B` / `S` / `T` or the Transform tab, or lifting her with Ctrl + drag can leave her off it.

## A render will not start, or looks wrong

- **"This copy of PoseStudio has no Cycles render engine"** (when you choose the **Rendered** shading mode: *"…so the Rendered mode is not available"*): the Cycles engine is a separate part of the application, the `engines` folder beside it. The cartoon renderer is part of PoseStudio itself and still renders: bring the Render window's **Cartoon** tab to the front and click **Render Cartoon**. See [Rendering](rendering.md#if-this-copy-has-no-render-engine).
- **"The Cycles render engine could not be loaded: …"** (the Render window's status line), or **"…is installed but could not be used"**: the `engines` folder is there but its library will not load — a file is missing beside it, or it was built for another version of PoseStudio. The text after the colon is the loader's own reason. Install PoseStudio again, or rebuild the engine together with the application.
- **The render fails to start on the graphics card**: update the card's driver — the engine's graphics-card programs need a current one — or choose the processor under **Device** in the Render window. The processor always works.
- **The first render on a graphics card takes a while to begin**: the card's programs are prepared the first time and kept; later renders start at once.
- **The picture is grainy**: turn **Denoise** on, or raise **Samples**.
- **The picture is not what the viewport shows**: the viewport must be in **PBR Shaded** to be the preview of a render, and a few of its dials have no counterpart in one — see [Where a render differs from the viewport](rendering.md#where-a-render-differs-from-the-viewport). The **Rendered** shading mode shows exactly what a render will.
- **My lights cast no shadows in the viewport**: the PBR Shaded mode draws shadows for the Environment tab's key light only. Switch the shading picker to **Rendered**, or render, to see every light's shadow — see [Lights](lights.md#what-the-viewport-shows-and-what-a-render-adds).
- **The Rendered mode keeps showing the PBR picture**: it does while you are posing, while a final render is running in the Render window, and in VR Mode; the line under the viewport's control strip says which. If it never changes, look at that line: *Rendered: starting…* on a graphics card's first use takes a few seconds.
- **The Rendered mode is slow to clear up**: it is running on the processor, or on a small graphics card. Choose a faster **Device** in the Render window, then pick Rendered again.
- **In the Cartoon Shaded mode the textures look soft for a moment**, and a line under the control strip reads *Cartoon maps: preview* or *Cartoon maps: 3 of 12*: the textures are being redrawn as a cartoon's — a quick preview of each first, then the finished ones once the setting you are dragging has stood still. See [How textures are cartooned](cartoon.md#how-textures-are-cartooned).
- **The first Cartoon render takes several seconds**: started from another shading mode, it redraws the textures before it draws the picture. Later ones are quick.
- **A Gaussian splat scene is missing from the render**: the status line then says it could not be drawn at that size — the graphics card had no room for it. Render at a smaller size, or close other programs that use the card. See [Gaussian splat scenes in a render](rendering.md#gaussian-splat-scenes-in-a-render).
- **My figure's shadow does not show on a capture's floor**: the capture's floor has to lie on the grid's plane, within a few centimetres. Select the capture and move it up or down with the Transform tab's **Up-Down** until its ground meets the grid; and check that **Shadows** is on in the Environment tab.
- **Hair in front of a capture looks thinner in the viewport than in a render**: the viewport keeps the solid part of each strand in front of the capture and lets its soft fringe go; a render blends every strand against the capture.

## AI Enhance

- **A model or a LoRA I put in the AI models folder is not in the list**: it is in the wrong folder. The AI models folder is laid out as ComfyUI's — a model of your own goes in its `checkpoints` folder (or `diffusion_models`, for a diffusion model alone), a LoRA in its `loras` folder; see [The model](rendering.md#the-model). A model file left at the top of the folder is counted on the **Model** list's greyed line *… in no model folder*, and pointing at that line names each file and where it goes. A file just put in a folder is read in the background (*Reading 1 new file…*) before it is listed.
- **A file is counted as *no model it can run* or *no LoRA***: point at the greyed line for the reason — a text encoder or a VAE on its own, a video model, a LoRA put among the models, or a model put in the `loras` folder.
- **A LoRA is greyed, *(for another model)***: it was made for another AI model than the one chosen in the **Model** list, and does nothing useful with it. Choose the model it was made for, or another LoRA.
- **A LoRA seems to do nothing**: many LoRAs act only when the prompt holds their trigger words — point at the LoRA in its list to see them, and type them into the prompt box — and the standard model, asked to keep the render as it is, shows a style faintly at the default Strength: raise the Strength, or ask for the style in the prompt.
- **A render or AI Enhance is far slower than it should be**: open the Render window's **Performance** tab while it runs. If **Shared Memory** shows gigabytes for PoseStudio or the AI helper, the work no longer fits on the graphics card and is running out of the computer's memory, many times slower (the **Messages** area at the bottom of the tab says so in words). Close other programs that use the card, render smaller, or untick **Full resolution** on the AI Enhance tab. If **Load** is near zero on the card you expected, the work is on another device: check the **Device** list of the Cycles or the AI Enhance tab. See [The Performance tab](rendering.md#the-performance-tab).
- **AI Enhance says there is not enough memory on the graphics card**, or the **Device** list says *(low memory)*: other programs are using the card's memory (a game, a browser with many tabs, another AI tool), or the card is small. Close them and try again, or choose **Processor (very slow)** in the **Device** list, which works on any computer. See [The graphics card](rendering.md#the-graphics-card).
- **The first Render AI after a Cycles render loads the model again**: on a card with less than about 16 GB the model is let go so the render has the whole card; with **Keep the model loaded** unticked it always is. See [The graphics card](rendering.md#the-graphics-card).
- **The standard model is offered for download again after moving the AI models folder**: the models stay where they were (changing the folder moves nothing). Move its `diffusion_models`, `text_encoders` and `vae` folders into the new folder, or choose the old folder again under **Edit → Preferences → Assets**.

## Posing does not do what I expect

- **The joint I clicked is not the one I wanted**: a click takes the skin in front of the pointer and the joint that moves that skin, never a part hidden behind it (see [Grabbing a joint](posing.md#grabbing-a-joint)). Turn on **View → Show Skeleton** to see where the joints are, or click a little closer to the joint you mean.
- **Dragging orbits the camera instead of posing**: the press did not land on the figure — or a prop or a capture in front of her took it. Press on her skin, where nothing stands in front of it.
- **The hand stops short of the cursor**: the arm is at full reach and the body has leaned as far as its balance allows. Take the hips along, or let a foot step first (drag the hips or the chest).
- **She will not go lower / will not stand up**: a kneeling body is stopped by its thighs over the planted knees — drag the hips *back* to sit onto the heels. To get up from a kneel or a sit, drag the hips or the chest *up*.
- **Two joints will not come apart, or one arm drags the other along**: they are pinned together — a violet line links them. Select both (`Shift` + click) and press `Shift+P` to release them, or use *Unpin All Joints* in the context menu. See [Pinning joints together](posing.md#pinning-joints-together).
- **I meant to drag a joined hand and the violet line stretched instead**: the press landed on the line's marker, which picks up that end of the joined pin — its [pin point](posing.md#moving-a-pin-point) — rather than the joint. `Ctrl+Z` puts it back (or right-click the marker → *Move Pin Point Back to Joint*). Press on the hand away from the marker; the marker lights up under the pointer when a press would take it.
- **A pinned joint holds a drag back**: unpin it (`P`, or *Unpin All Joints* in the context menu). Orange markers show the pins. A pin holds under every drag of another joint — the chest cannot go further than a pinned hand's arm reaches, a foot turns about its pinned toe — and she does not lift off the floor against one.
- **Her breasts, buttocks or thighs do not move**: check the switches in the **Soft Body Physics** tab. The buttocks and the thighs only jiggle with a quick move — a slow drag, or a pose by itself, leaves them as sculpted. The breasts' motion is sized by the bust read off her mesh at import — a flat chest gets none, and a small bust very little; raise **Softness** to see more. A model with no skeleton (a static scan) has no soft body. See [Soft breasts](posing.md#soft-breasts).
- **A hand hovers just off the chest instead of lying on it**: with the elbow low, the forearm reaches the chest (or a breast) before the palm does. Drag the elbow forward or outward. On the back, the belly and the hips a hand lies on the skin itself.
- **The elbow lifts when I press a hand onto a breast or into the body**: the hand cannot go through, and pressed further the arm goes over instead. Bring the pointer back out a little.
- **A forearm still cuts into a breast**: the soft body is off, or the breasts' Softness is at 0 (the **Soft Body Physics** tab) — or the breast has given as far as it can and is held between two limbs, or the arm is against the breast's base by the chest wall, which is firm.
- **A breast squashes too much, or too little, under an arm**: the **Squish** dial of the Soft Body Physics tab — 100 is the calibrated amount for the breast's size, 0 moves it as one piece.
- **Standing, the breasts sit a little lower than the figure was sculpted**: that is their weight — the **Weight** dial of the Soft Body Physics tab, 0 for the sculpted shape.
- **On a very full figure a hand stops short of the belly and the body bows toward it**: the arm has run out of the turn it needs to wrap round the body. Drag the elbow outward and forward first, then the hand.
- **A hand, an elbow or a foot will not go where I drag it, or a crouch stops short**: another part of her body is in the way. A hand stops on a thigh, a foot against the other foot, a knee against the other knee, an elbow against a knee drawn up beside it, a hand joined high on a thigh against a full belly, and the hips stop going down where the thighs meet forearms held in front of them — parts stop at each other's skin and slide along it, they do not pass through. Lead it round, or move the part that is in the way first. See [Body against body](posing.md#body-against-body).
- **Two body parts pass through each other**: a drag keeps hands, arms, feet and shins out of the rest of the body, and limbs pinned to each other out of each other. What it does not hold: an arm that hangs idle while the body crouches or sits into it (take hold of the hand and place it), fingers by a little (pose the fingers), and an overlap that was already in the pose when the drag began (it is only kept from getting deeper). See [Body against body](posing.md#body-against-body).
- **A hand ends on one side of the body, not where I pointed**: a part that meets the body rests on the side it arrived at. With the pointer deep inside the body, or on its far side, the part waits where it met the surface. It slides along the surface while the pointer moves across it, and it goes to the nearest place on the surface when the pointer is only a little way under it. Point at the place on the body where the hand should lie, or lead it round. See [Body against body](posing.md#body-against-body).
- **The figure keeps moving for a moment after the pointer stops**: she is finishing what the drag began — a step lands, a hanging arm swings down, a hand turns onto what it rests on, the soft body settles. Within a second or so she is still, and stays so for as long as the pointer does.
- **The figure trails the pointer when wrists and ankles are pinned together and pressed against the body**: keeping skin out of skin is worked out at every step of a drag, and where a lot of it is in contact at once — joined wrists pulled hard into the lap with the ankles joined too — a step costs more than it does in open space. On an ordinary computer the figure keeps up; in the deepest part of such a drag a single step can take a little longer than a frame, and on a slow computer she can lag briefly. She catches up when the pointer stops. See [Body against body](posing.md#body-against-body).
- **A calf passes through a thigh, or a forearm through an upper arm**: check **Flesh presses together where a limb folds** in the **Soft Body Physics** tab (and the tab's master switch, and that the group's **Amount** is not at 0). That squash is worked out for the fold of one joint only: a heel against a buttock or a thigh against the belly are not pressed against each other. See [Folded knees and elbows](posing.md#folded-knees-and-elbows).
- **A folded knee or elbow looks too squashed, or not squashed enough**: the **Knees and Elbows** group's **Amount (%)** in the **Soft Body Physics** tab sets how far the flesh presses and swells there. 100 is the amount worked out for the figure's own shape. If one part still looks as if it passes into the other rather than pressing against it, turn the Amount up — the lips beside the crease get rounder and the crease deeper; if the flesh beside the crease looks too full, turn it down.
- **Her hair does not move, or a long lock passes through her shoulder**: check **Hair hangs and swings** in the **Soft Body Physics** tab, and the tab's master switch. The hair that moves is a part of the character named as hair and made of cards (on a VRM avatar, hair hung from the file's own spring bones); a hairdo modelled as one solid shape rides the head as its file has it; and a figure from a preset (`.duf`) wears the hair fitted onto her from a hair preset ([Fitting hair onto a figure](importing.md#fitting-hair-onto-a-figure)). See [Hair](posing.md#hair).
- **A fitted hairstyle stands out around her head like a fan**: it is a hairstyle made to be draped by a simulation in its own application, modelled spread out for it. Turn its **Style Hold (%)** down in the Soft Body Physics tab and it falls.
- **Her hair hangs too limp**: raise the **Style Hold (%)** dial of the Soft Body Physics tab — higher keeps more of the shape it was styled in.
- **Her hair stands out in the air when her head is bent back or she bows**: the tab's **Weight (%)** is below 100. At 100 and above, hair past the skull always falls until it hangs or lies on her body, whatever the Style Hold; lighter, it keeps more of the head's tilt, and at 0 all of it.
- **Two locks of hair pass through each other**: the hair is kept out of the body and the floor, not out of itself.
- **Delete or P does nothing**: the viewport needs keyboard focus — click in it first.
- **Undo does not bring back a deleted model**: deleting a model cannot be undone, and the steps that were that model's — its poses, its material edits — leave the undo history with it. Every other step is still there. (Deleting a light is an undo step.) File → New and File → Open clear the whole history.

## Saving and opening a project

- **"Could not write the project file"** (or the pose file): the message names the file. The folder has gone, is read-only, or the drive is full or was removed. The file that was there before is unchanged — a save replaces it in one step or not at all — so save again somewhere else.
- **"The project was not saved … The scene holds something a project file cannot store"**: a value in the scene is not a number any more (the message says which one), and a file with it could never be opened again. The project on disk is unchanged. Undo the last edits, or reset the pose or the material the message names, and save again.
- **"Could not read the project file"**: the file is damaged, or not a project. The message says what was wrong and where — which figure or light entry, which value — so a file edited by hand can be put right. The scene you had is untouched.
- **Opening a project says a file is missing**: the project names each figure, model and capture by the path it was imported from; if the file moved, choose it again in the dialog, or skip it to open the rest. See [Project Files](project-files.md#if-a-figure-file-has-moved).
- **A project opens in PBR Shaded, not in the mode I saved it in**: a project saved by a version up to 0.4.4 names no shading mode and opens in PBR Shaded, the default, whatever mode the viewport was showing; so does one that names a mode this version does not have (a project from a newer version), and one saved in the **Rendered** mode needs the render engine. Switch to the mode you want and save again. Changing the mode alone does not count as an unsaved change, so nothing asks you to.

## Assets do not appear

- **A folder shows no assets**: only files with a same-named image beside them are listed (see [The Asset Manager](asset-manager.md#what-shows-up-as-an-asset)). Add a preview image with the file's name, and Refresh.
- **A library is missing from the tree**: its folder no longer exists or is not reachable (an unplugged drive). Reconnect it and Refresh, or remove it in Preferences → Assets.
- **An HDRI has no thumbnail**: put an image with the panorama's name beside it. `.webp` previews need Qt's optional image formats, which the release packages include.
- **New HDRI files do not show**: they must be `.hdr` or `.exr`, under `Documents\My PoseStudio Library\HDRIs` (or its subfolders; the folder is `hdri` in a library made by a version up to 0.4.4 — **Open HDRI Folder…** at the bottom of the menu opens the one in use); the menu rescans every time it opens.
- **The HDRI menu is empty, the Asset Manager has no *Built-In* backdrop pictures, or the Materials Library has no *Built-In* root**: the stock content is missing from the application's folder. It lies in the `Built-In` folder next to the executable (its `HDRIs`, `Backdrops` and `Materials` folders); install PoseStudio again, or unpack the portable zip again, to put it back.
- **A stock material has no Rename, Move or Delete**: the *Built-In* library belongs to the application, and an update replaces it. Put the material on a surface and **Save** it under your own name to get a copy you can change.

## Seeing what PoseStudio is doing

PoseStudio logs what it does — imports, the ping, the update check, warnings about content it skipped — as text. Started the usual way, from the Start Menu, a shortcut or Explorer, it is a window and nothing else: no console window opens beside it, and the log is not shown. There are three ways to see it on Windows.

**Start it from a terminal.** In a Command Prompt or PowerShell window, go to PoseStudio's folder and type its name. The prompt comes back at once — PoseStudio is a windowed program, and the terminal does not wait for it — and the log is printed in that terminal, below the prompt, for as long as PoseStudio runs:

```
PoseStudio.exe
```

**Keep it in a file.** In a Command Prompt:

```
PoseStudio.exe > log.txt 2>&1
```

In PowerShell a plain `>` leaves an empty file for a windowed program; pipe the output instead:

```
PoseStudio.exe 2>&1 | Out-File log.txt
```

**Give a double-clicked copy a log window.** Set the environment variable `POSESTUDIO_CONSOLE=1` (in Windows' *Edit environment variables for your account*, or for one shortcut) and PoseStudio opens a console window of its own for the log. Closing that window ends PoseStudio at once, without the unsaved-changes question — take the variable away again when you are done.

If the lines of the framework PoseStudio is built on are missing from what you see, set `QT_FORCE_STDERR_LOGGING=1` as well before starting it.

What the log tells you, by the tag each line begins with:

| Line | Meaning |
| --- | --- |
| `[figure] shape: … morphs applied (…)` | The shapes that made an imported character. |
| `[figure] shape: NOT applied — …` | A shape that could not be applied, with its reason: its file is not under any content folder (the path it was looked for at is given), or it was made for another figure. |
| `[figure] left out: …` | A part of her that could not be read and was left out while the rest came in — a material, or a pose corrective made for another figure or written in a way PoseStudio does not read. |
| `[gltf]`, `[fbx]`, `[usd]`, `[splat]`, `[viewport]` lines | What an import read and converted — its bones and meshes, how many textures it found and how many it did not, the notes of its reader — and, for an import that failed, why. |
| `[viewport] Environment panorama not found` / `Environment bake failed` / `Failed to decode environment panorama` | The panorama you chose could not be used; the lighting stays as it was, and the HDRI button names what still lights the scene. |
| `[environment] N texels of the panorama held no light …` | The panorama has broken pixels (not numbers, infinite or negative — some rendered `.exr` files do). They were read as black, and the panorama is used. |
| `[update]`, `[ping]`, `[whats-new]` | The update check, the install ping and the What's New window: what was asked, and the outcome. |

## Starting over

**Edit → Preferences → Factory Reset** wipes the settings database and restarts PoseStudio as if freshly installed. Your files — content, HDRIs, poses — are not touched.

## Reporting a problem

Problems and ideas go to the project's [GitHub issues](https://github.com/PoseStudio/PoseStudio/issues). Include the version (Help → About PoseStudio, or the window title), what you did, and what happened; for a posing problem, the `.pose` file and which figure generation it was on is the most useful thing you can attach.
