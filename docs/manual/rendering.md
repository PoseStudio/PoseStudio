# Rendering

**Render → Render Image** (`F12`) makes a finished picture of the scene: the figure as you posed her, the camera where the viewport has it, the materials, the lighting and the environment — traced by **Cycles**, a path tracer, instead of drawn by the viewport. Light now really travels: a hand throws its shadow on a hip, skin lets light through an ear, an eye sits behind its clear cornea, and glass bends what is behind it.

The viewport's **PBR Shaded** mode is the quick preview of this picture: the same framing, the same colors, the same brightness. Its **[Rendered](shading.md#the-rendered-mode)** mode is the exact one — the same renderer, running in the viewport and following the camera, the lights and the scene as you work. Set the picture up there; render it here, at any size and as clean as you like.

A second engine draws the scene as a **cartoon** or a line drawing instead of a photograph, in a moment and at any size, and needs nothing installed: see [Cartoon Rendering](cartoon.md). The rest of this page is about the photoreal render.

## Making a render

1. Set up the picture in the viewport: pose, frame the camera, choose the lighting on the Environment tab and place any [lights](lights.md) of your own.
2. Choose **Render → Render Image**, press `F12`, or click the **Render** button at the left end of the viewport's control strip. The **Render window** opens and the picture appears in it as it renders, grainy at first and cleaner with every pass.
3. When it is done, **Save Image…** (`Ctrl+S`) saves it.

The render is of the scene *as it was when you pressed Render*. The window is separate from the main one: you can go on posing while a render runs, and nothing you change reaches the picture that is being made. Saving a material meanwhile is fine too — its icon is rendered alongside, and both finish.

**Render → Render Image**, `F12` in the main window and the strip's **Render** button always make a fresh **Cycles** render of the scene as it is now: the Render window comes up on its **Cycles** tab, whatever tab you left it on, so the picture in it is never one of an earlier scene. From there, its **AI Enhance** and **Cartoon** tabs make the other kinds of picture. A render that is still running is left to finish (`Esc` stops it).

**Render → Show Render Window** brings an open window to the front, as it is. A window you **closed** has forgotten its picture — closing the Render window stops a render that is running and clears what it showed — so opening it again by any of these always renders the scene as it is now: **Show Render Window** makes a Cycles render, and **Render → Cartoon Settings…** opens it on the Cartoon tab with a Cartoon render. The window never opens on a picture of an earlier scene.

## The Render window

The picture fills the left of the window. On the right, a column of tabs holds the settings, laid out as the main window's tabs are: **Cycles**, **AI Enhance**, **Cartoon**, **Post Processing** and **Performance**. The window opens on the tab you had in front last time, at the place and size you left it, with the divider between the picture and the tabs where you dragged it. Under the tabs, a footer holds the buttons that act on the picture itself, whichever tab is in front:

| Button | What it does |
| --- | --- |
| **Render** | What it does follows the tab in front (`F12` in this window does the same): on the **Cycles** tab it makes a Cycles render of the scene as the viewport shows it now, with that tab's settings; on the **AI Enhance** tab it reads **Render AI** and runs [AI Enhance](#ai-enhance); on the **Cartoon** tab it reads **Render Cartoon** and makes a Cartoon render; on the **Post Processing** tab it makes again the kind of picture the window shows — a Cartoon render over a Cartoon picture, a Cycles render otherwise. It is greyed while anything renders — and once the picture it would make is the one shown: after a render has finished it stays greyed until you change the scene (a pose, a material, the lighting, the camera, the size of the viewport), change one of the tab's settings, or bring another tab to the front. Pointing at it says so. |
| **Compare** | Hold to see what the picture is compared with: after AI Enhance, the render as it was before it; over a [Cartoon render](cartoon.md#making-a-cartoon-render), the same view as the viewport's PBR Shaded mode draws it; with the **Post Processing** tab in front, the render without its [post processing](#the-post-processing-tab). Holding the `C` key does the same. Greyed when there is nothing to compare with. |
| **Save Image…** | Saves the picture (`Ctrl+S`). |

The footer belongs to the four tabs that make or change a picture. With the **Performance** tab in front it is hidden — that tab only watches — and comes back with any other tab.

`Esc` stops a render that is running and keeps the picture so far. While AI Enhance is working, `Esc` stops it, and the window shows what it showed before. With nothing running, `Esc` closes the window — and closing the window, by `Esc` or its close button, ends whatever it is rendering and lets its picture go: save a picture you want before you close it. (Its settings, the tab in front, its place and size are kept.)

`Ctrl+Z` and `Ctrl+Shift+Z` (or `Ctrl+Y`) in this window undo and redo in the scene, as they do in the main window: a change made on the Cartoon or the Post Processing tab is taken back without leaving the window. A text box that has the keyboard keeps its own undo.

### Looking at the picture

The picture is shown **fitted** into the window. To look closer:

| Gesture | What it does |
| --- | --- |
| Mouse wheel over the picture | Zoom in and out, about the pointer |
| Drag the picture | Move it, once it is zoomed in |
| Double-click the picture | Go between the fitted picture and **actual size** — one pixel of the picture on one pixel of the screen, where grain and fine detail are judged |
| `F` or `0` | Zoom to fit |
| `1` | Actual size |
| `+` and `-` | Zoom in and out in steps |
| Right-click the picture | A menu: **Copy Image**, **Save Image…**, **Zoom to Fit**, **Actual Size** |

The zoom is kept while the picture is replaced by another of the same size — a render getting cleaner, **Compare** held, AI Enhance's picture arriving — so you look at the same place of each. Zoomed far in, the picture's pixels are shown as squares. The status line names the zoom at its right, beside the engine.

**Copy Image** (`Ctrl+C`) puts the picture shown on the clipboard, to paste into another program.

### The Cycles tab

| Group | Setting | What it does |
| --- | --- | --- |
| **Options** | **Samples** | How many light paths are traced for each pixel. More is cleaner and takes longer. Drag to change it, `Shift` + drag for single steps, or click and type; the arrow beside it brings back 256. |
| | **Device** | What does the work: a graphics card, or the processor. |
| | **Denoise** | Cleans the finished picture of the grain that is left at this number of samples. |
| **Image** | **Size** | The picture's size in pixels. **Viewport Size** renders exactly what the viewport frames; the other entries are common sizes — HD to 4K, square, and portrait; **Custom…** shows a **Width** and a **Height** row to set any size (from 16 to 16,384 pixels a side; an odd number is rendered one pixel smaller, and a very large picture is scaled down to about 67 million pixels). A Cartoon render is made at this size too. |
| | **Transparent background** | Leaves the background out: the picture is transparent wherever the scene is not. For a Cartoon render too. |

A Cartoon render is made on the Cartoon tab, below.

### The AI Enhance tab

| Group | Setting | What it does |
| --- | --- | --- |
| **Model** | **Model** | Which AI model AI Enhance runs: every model in the AI models folder. See [The model](#the-model). |
| | **Device** | Where AI Enhance runs: **Automatic** (the graphics card), a graphics card by name, or the processor. See [The graphics card](#the-graphics-card). |
| | **Open Models Folder** | Opens the AI models folder, where the **Model** list's models are. |
| | **Find Models on Civitai** | Opens Civitai's list of models AI Enhance can run, in your web browser. See [More models](#more-models). |
| | **Download Model…** | Shown when AI Enhance needs a model that is not on this computer yet. |
| **LoRAs** | **LoRA 1**, **LoRA 2** | Up to two LoRAs the pass runs with, each with its **Weight (%)**. See [LoRAs](#loras). |
| | **Open LoRAs Folder** | Opens the AI models folder's `loras` folder, where the LoRA lists' LoRAs are. |
| | **Find LoRAs on Civitai** | Opens Civitai's LoRAs for the model chosen in the **Model** list, in your web browser. See [LoRAs](#loras). |
| **Options** | **Strength** | How far AI Enhance may change the picture; the arrow beside it brings back 50. See [AI Enhance](#ai-enhance). |
| | **Seed** | The number the AI model's noise is made from: another seed gives another take on the picture. **Random** picks a new one; the arrow brings back 42. See [AI Enhance](#ai-enhance). |
| | **Variations: Make 4** | AI Enhance at four seeds in a row — the **Seed** box's and three picked at random — to choose from. See [Results and variations](#results-and-variations). |
| | **Enhance backdrop** | Over a backdrop picture: ticked, AI Enhance may change the picture too; unticked (the default), the picture stays as rendered. See [A picture behind the figure](#a-picture-behind-the-figure). |
| | **Close-ups of hands and feet** | A pass of its own for each hand and foot in view. See [AI Enhance](#ai-enhance). |
| | **Close-up of the face** | A pass of its own for each face in view (on by default). See [AI Enhance](#ai-enhance). |
| | **Full resolution** | A large render enhanced at its own size, piece by piece. See [AI Enhance](#ai-enhance). |
| | **Keep the model loaded** | The AI model stays in the graphics card's memory between renders when it takes little of it, so the next Render AI starts at once. See [The graphics card](#the-graphics-card). |
| **Prompt** | **Saved**, the boxes, **Reset** | What the AI model is asked to do, and what the picture should not have, which you can change and save. See [The prompt](#the-prompt). |

Nothing on this tab runs anything: **Render AI**, the footer's Render button while this tab is in front, runs AI Enhance with what the tab holds. Where Render AI cannot run — a copy without AI Enhance or without the Cycles engine — pointing at it says why.

### The Cartoon tab

The [cartoon renderer](cartoon.md)'s settings: its style, shading, lines, eyes and paper. **Render → Cartoon Settings…** opens the Render window on this tab (a window that was closed opens with a Cartoon render of the scene). The viewport's **Cartoon Shaded** mode shows the settings live while you change them. With this tab in front, the footer's **Render** button reads **Render Cartoon** and makes a Cartoon render, at the Cycles tab's **Size**; its light is the Environment tab's key light and the scene's [lights](lights.md).

A Cartoon render needs the scene's textures redrawn as cartoon maps. Where the viewport has not made them yet — the scene was never shown in the Cartoon Shaded mode, or a setting that redraws them has changed — the render makes them first, in the background: the status line counts them (*Making the cartoon maps: 3 of 12*), the window stays usable, and `Esc` stops the wait. Then the picture is drawn, in well under a second.

### The Post Processing tab

What is done to the finished picture, as a darkroom, a lens and a film would: **color adjustments**, **color grading**, **lens effects**, **bloom and glare**, **image enhancement** and **film grain**. The settings are the scene's — one set, whichever view or [camera](cameras.md) the picture is taken through — and they belong to the **rendered picture**: a Cycles render and a Cartoon render carry them, while the viewport shows the scene without them, in every shading mode, the Rendered mode included. To see a setting, render — a Cycles render in the window follows the tab at once (below). They are saved in a [project](project-files.md), every change is an undo step, and **File → New** puts them back.

The tab is six groups, each of which **folds**: click a group's title to close or open it. Color Adjustments and Lens Effects start open; the tab remembers what you leave open. The small button at the top right of the tab has **Expand All**, **Collapse All** and **Restore Defaults**. The button beside a row returns that setting to its default; **Restore Defaults** at the bottom returns them all, as one undo step. A row that has nothing to act on is greyed — a vignette's shape while there is no vignette, a LUT's strength while no LUT is chosen.

Everything at its default leaves the picture as it was drawn, except the bloom (below).

**Compare.** With this tab in front, hold the footer's **Compare** button (or the `C` key) to see the render without its post processing — every setting of this tab off — and let go to see it with them again. The camera's white balance and a fisheye's bend stay, since they are the camera's (see [Cameras](cameras.md#white-balance--color)), and an AI Enhance picture is not what is compared: Compare shows the render itself. Nothing renders: a Cycles render's picture without post processing is made from the picture the window keeps, and a Cartoon render's is drawn beside it when it is made. The status line says *Compare: without post processing* while it is held.

#### Color Adjustments

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Exposure** | −5 – 5 EV | 0 | The picture's exposure in stops, as a camera's: +1 is twice the light, −1 half. It works on the picture's light before the tone curve, so highlights roll off as they do when the scene itself is brighter. |
| **Brightness** | −100 – 100 | 0 | How bright the picture looks: the middle tones lifted or lowered, with black and white staying where they are. |
| **Contrast** | −100 – 100 | 0 | The difference between dark and light, about middle grey. |
| **Highlights** | −100 – 100 | 0 | The bright regions alone, darker or brighter. Negative brings detail back into bright skin and walls. |
| **Shadows** | −100 – 100 | 0 | The dark regions alone. Positive opens them up. |
| **Whites** | −100 – 100 | 0 | The very brightest tones: where white is. Positive pushes bright tones to white. |
| **Blacks** | −100 – 100 | 0 | The very darkest tones: where black is. Negative deepens them to black. |
| **Saturation** | 0 – 200 | 100 | How strong every color is. 0 is a black-and-white picture. |
| **Vibrance** | −100 – 100 | 0 | Saturation for the colors that have little of it: muted colors grow stronger while colors that are already strong are held back. |
| **Hue** | −180° – 180° | 0° | Every color turned round the color wheel by that angle. |

Highlights and Shadows reshape their part of the range without clipping; Whites and Blacks move the ends, and can clip.

#### Color Grading

| Setting | Default | What it does |
| --- | --- | --- |
| **Color LUT** | None | A color lookup table: a ready-made look, applied to the whole picture. The list holds PoseStudio's own stock looks — *Warm Film*, *Cool Film*, *Teal and Orange*, *Golden Hour*, *Vivid*, *Faded*, *Vintage*, *Cross Process*, *Bleach Bypass*, *Moonlight*, *Sepia*, *Black and White* and *Black and White Contrast* — and every `.cube` file in your library's `LUTs` folder. |
| **LUT Strength** | 100 | How much of the LUT's look the picture takes: 0 is none, 100 all of it. |
| **Shadow Tint** | white | A color added to the picture's shadows. |
| **Midtone Tint** | white | A color added to its middle tones. |
| **Highlight Tint** | white | A color added to its highlights. |

Click a tint's swatch to choose its color. White — or any grey — adds none; the more saturated the color, the stronger the tint. A blue Shadow Tint with an orange Highlight Tint is the classic film look.

**Your own LUTs.** The list ends with **Import LUT…** and **Open LUTs Folder**. Import LUT… takes a `.cube` file — the format most editing and grading programs export — copies it into `My PoseStudio Library/LUTs` and chooses it; a file you put into that folder yourself is in the list the next time it opens (sub-folders are fine). A LUT is expected to work on an ordinary display picture (sRGB in, sRGB out), which is what "look" LUTs are; a LUT made for a camera's log footage will look wrong. A project remembers its LUT by the file's place; if the file has moved, a table of the same name in the LUTs folders is used, and a LUT that cannot be found is listed as *(not found)* and does nothing.

#### Lens Effects

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Lens Distortion** | −100 – 100 | 0 | The lens bending straight lines. Positive is barrel distortion — the middle swells, as through a wide lens; negative is pincushion — the corners are drawn out, as through a long one. The picture always fills the frame. |
| **Chromatic Aberration** | 0 – 100 | 0 | The lens splitting colors: red and blue fringes along edges, growing toward the picture's corners. |
| **Vignette Strength** | 0 – 100 | 0 | How dark the picture's corners go. |
| **Vignette Radius** | 10 – 150 | 75 | How far from the middle the darkening sets in, as a share of the way to the corners. |
| **Vignette Softness** | 1 – 100 | 50 | How gradually it darkens: low is a hard edge, high a falloff that begins near the middle. |
| **Lens Softness** | 0 – 100 | 0 | A soft-focus lens: a glow laid over the sharp picture, as through a diffusion filter. A little goes a long way — try 15 to 30. |
| **Lens Flare** | 0 – 100 | 0 | Ghosts and a halo from the brightest lights in the picture, mirrored through its middle. |

**Lens Flare** shows only where something in the picture is clearly brighter than lit skin — a lamp or the sun in an environment backdrop, a glowing material, a strong highlight. A scene with nothing that bright in the frame has no flare, whatever the setting. The ghosts are simple ones: mirrored copies of the picture's bright lights, not a simulation of a particular lens.

#### Bloom & Glare

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Bloom Strength** | 0 – 200 | 35 | How strongly the brightest parts of the picture glow into what is round them. 0 is no bloom. |
| **Bloom Radius** | 25 – 800 | 100 | How far the glow reaches, in percent of its usual width. |
| **Bloom Threshold** | 0 – 400 | 100 | How bright something has to be before it glows: 100 is white. Lower, and lit skin and pale walls begin to glow; higher, only lamps and strong highlights do. |
| **Bloom Softness** | 0 – 100 | 50 | How gradually the glow sets in round the threshold. 0 is a hard threshold — what is over it glows, what is under it does not; higher lets things a little under it glow a little. |
| **Bloom Tint** | — | white | The glow's color. White leaves it the color of the light it comes from. |
| **Halation Strength** | 0 – 200 | 0 | Halation: the red-orange halo film shows round bright lights, where light has scattered back through the film. A second glow, from the same bright parts as the bloom. |
| **Halation Radius** | 25 – 800 | 100 | How far the halo reaches. |
| **Halation Tint** | — | orange-red | The halo's color. |

**Bloom** at its defaults is the soft glow the PBR Shaded mode has always had; a Cycles render has the same one. The viewport's PBR Shaded and Rendered modes always show this default glow, whatever the settings here — the tab's bloom is the render's. It belongs to the photoreal pictures: the other shading modes draw none, and the [cartoon renderer](cartoon.md) has its own **Glow** instead — Bloom Tint and Halation are the photoreal pictures' too. Halation follows the bloom's Threshold and Softness, and works with the Bloom Strength at 0.

#### Image Enhancement

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Sharpness** | 0 – 100 | 0 | Sharpens the picture: edges and fine detail drawn more crisply. |
| **Sharpening Radius** | 0.5 – 3 | 1 | How wide an edge the sharpening works on, in pixels of a picture 1080 pixels high. Small for fine detail, larger for a bolder effect. |
| **Clarity** | −100 – 100 | 0 | Contrast between each place and what is round it, in the middle tones: positive gives form and depth more punch, negative a soft, glowing look. |
| **Texture** | −100 – 100 | 0 | Fine detail — skin texture, hair, fabric — brought out, or smoothed away below 0, without touching the picture's larger shapes. |
| **Dehaze** | −100 – 100 | 0 | Takes an even veil of haze off the picture — darker, with deeper colors — or, below 0, lays one on. |

Sharpness, Texture and Clarity leave a strong outline alone — the figure against a dark backdrop gets no dark or bright line round it — and work on the detail inside it. 20 to 50 is usually plenty.

#### Film Grain

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Film Grain** | 0 – 100 | 0 | The grain of film: a fine, even noise over the picture, stronger in its bright parts and absent from black. 10 to 25 is a film look; more is a rough one. |
| **Grain Size** | 1 – 4 | 1 | How coarse the grain is, in pixels of a picture 1080 pixels high. |
| **Grain Roughness** | 0 – 100 | 50 | The grain's character: low is fine and even, with few strong grains; high is harsh and uneven. |
| **Colored Grain** | off | off | Each color has a grain of its own, as color film has: the grain speckles in color where it is otherwise only lighter and darker. |

Bloom, the enhancement's reach, the grain's size and the lens effects are measured against the picture's height, so a small preview and a large render of one scene look alike.

**The order things are done in**: the lens bends the picture; sharpness, texture and clarity work on its detail and dehaze on its veil; flare, bloom and halation are added; then the grain, the vignette and the exposure; and last, on the picture as the screen shows it, the color adjustments, the tints and the LUT.

**A finished Cycles render follows the tab.** With a Cycles render in the window, changing a setting here changes the picture shown at once, without rendering again — try a look, a grade, a grain on the render you have. The Render button stays greyed, since the render underneath is still the render it would make, and **Save Image…** saves the picture as you see it. Two cases wait for a button instead:

- A **Cartoon** render has its post processing drawn in as it is made. Change a setting and the button comes alive: **Render Cartoon** makes the picture again, in well under a second.
- While **AI Enhance** pictures of the render are kept, a change here leaves the picture shown alone and makes **Render** and **Render AI** live. AI Enhance works on the render *with* its post processing, so its pictures belong to the settings they were made at; pressing either button puts the new settings on the render (nothing is path traced again) and lets the old AI pictures go, and Render AI then runs AI Enhance on it.

In a **transparent** render post processing changes the picture's colors and never its outline. A picture saved as OpenEXR holds the graded picture too. In a Cartoon render the image enhancement does not reach a [Gaussian splat scene](importing.md) (a Cycles render's does). Under Lens Distortion, AI Enhance leaves out its close-ups of the hands, the feet and the face.

### The Performance tab

What the computer is doing while it renders, as graphs that run from right (*now*) to left. It is where to look when a render or AI Enhance is slower than it should be, or fails: nearly always the computer has run out of something, and this tab says of what.

The graphics card's graphs come first, in the **Graphics Card** group, since the card is what renders; the **Computer** group below them holds the processor, the memory and the disks.

| Graph | What it shows |
| --- | --- |
| **Load** | How busy the graphics card chosen in the list at the top of the **Graphics Card** group is. |
| **Video Memory** | How much of the card's own memory is in use, of how much it has. |
| **Shared Memory** | How much of the *computer's* memory the card is borrowing. A little is normal. A lot of it, with the card's own memory full, means the work no longer fits on the card. |
| **GPU Temperature** | The temperature of the card's graphics processor, where the card says (NVIDIA cards). |
| **GPU Power** | The power the card draws, in watts, where the card says (NVIDIA cards). |
| **Processor** | How busy the processor is, all its cores together. |
| **CPU Power** | The power the processor draws, in watts, on computers that keep a meter of it (most with an Intel processor). A processor held well under its usual power while it renders is being slowed down: by heat, a power plan, or a laptop on battery. |
| **Memory** | How much of the computer's memory is in use, of how much there is. |
| **Disk** | How busy the busiest disk is — the share of the time it is at work — with what all the disks read and write under it. A model being loaded reads a great deal for a few seconds. A disk that stays busy while a render crawls and the memory is full means the computer has run out of memory and is using the disk in its place. |

Each graph draws up to three lines: the whole computer or card in blue, **PoseStudio**'s own share in amber, and the **AI helper**'s — the separate program AI Enhance runs in — in green. The figure at a graph's top right is the whole; the figures under it are the two shares. The power, disk and temperature graphs have one line: the computer's or the card's. A number the computer does not give is left out, never guessed: there is no graph of the *processor's* temperature because Windows gives programs none (the monitoring tools that show one install a driver to read it); on some cards Windows cannot say whose work the load is (a Cycles render on an NVIDIA card is one such case), and the Load graph then shows the card's line alone.

A dashed line marks the moment a Cycles render or an AI Enhance pass began or ended.

**How much time the graphs show** is chosen for you: from a few seconds before the last render or AI Enhance pass began until now, so the whole of it is in view whether it took twenty seconds or twenty minutes (Render AI's Cycles render and the pass that follows it count as one). Before anything has rendered the graphs show the last minute. The word at the left of each graph says how long that is; readings are kept for half an hour.

The **Messages** area at the bottom of the tab holds whatever the tab has to say in words. It stays in view while the graphs scroll, and a longer message makes it taller from its top edge up, so a warning that appears or goes moves no graph. With nothing to report it says so, and how long the last reading took.

The list at the top of the **Graphics Card** group chooses the card, on a computer with more than one (a laptop with a built-in chip and a separate card lists both; the one with the most memory of its own comes first).

**When the card's memory is full.** A graphics card that runs out of its own memory does not stop: Windows lets it go on in the computer's memory, at a fraction of the speed. When the tab sees that — a gigabyte or more of PoseStudio's or the AI helper's work in shared memory, on a card with memory of its own that is at least half in use — it says so in words in the **Messages** area at the bottom of the tab. (The card need not look full: a program that is refused the card's own memory takes shared memory instead.) That is the usual reason an AI Enhance pass takes minutes for each piece instead of seconds. Close other programs that use the card, render at a smaller size, or untick **Full resolution** on the AI Enhance tab.

The readings are taken once a second in the background from the moment the Render window opens, whichever tab is in front, so the graphs have no gap when you come to look. They go on while a render runs with the window closed, and stop when the window is closed and nothing renders. Taking them costs next to nothing (a few thousandths of a second each; the Messages area says how long the last one took), and a render takes the same time with them as without. A laptop's separate graphics card is left asleep while nothing uses it: its temperature and power are read only while it is at work.

This tab has no render of its own: `F12` and `Ctrl+Enter` do nothing while it is in front, and `Esc` still stops whatever is running. The main window's **Render → Render Image** renders as always and brings the Cycles tab forward.

### The status line

The line under the picture says what the render is doing — *Capturing the scene…* while the scene is read out of the viewport (a moment for a prop, some seconds for a heavy scene), then the render's own progress with an estimate of the time left, *Stopping…* while a stopped render winds down — then how long it took, at what size and with how many samples. A message longer than the line shows its first line there and the rest when you point at it. At its right end the line names the zoom and the engine that made the picture you are looking at.

While a render runs the window's title shows how far it is (*Render — 42 %*), so a minimized window still says. When a render or AI Enhance finishes while you are working in another window, PoseStudio's taskbar button asks for attention.

The settings are remembered for the next time.

### Size and framing

The viewport and a render share the camera's **height**: what is at the top and the bottom of the viewport is at the top and the bottom of the picture. A size of another shape shows more to the sides, or less — a portrait size crops the sides of a wide viewport, a wider one adds to them. Frame for a portrait picture by keeping the figure in the middle of the viewport.

Looking through one of your own [cameras](cameras.md), the picture is the camera's: its lens belongs to the picture's **longer side**, as on a real camera, so a portrait-shaped render shows top to bottom what a wide viewport showed side to side. See [Cameras and rendering](cameras.md#cameras-and-rendering).

### Samples and denoising

With **Denoise** on, 64 to 256 samples are usually enough for a clean picture, and a close-up of skin or eyes is worth the higher end. Without it, grain shows until several hundred. Denoising runs once, at the end: the picture clears up in its last moment. A large picture (above about four million pixels, the 4K sizes) is rendered in tiles and then denoised as a whole, which takes a few seconds more; the status line says *Denoising* meanwhile.

### The device

A graphics card renders many times faster than the processor. The list shows what the engine found:

- An **NVIDIA** card appears twice. **(OptiX)** uses the card's ray-tracing hardware (RTX cards) and is the fastest; **(CUDA)** works on every NVIDIA card from the GeForce GTX 16 and RTX 20 series on. Both need a current NVIDIA driver. An older NVIDIA card, or a card of another make, is not listed: render on the processor.
- The **processor** entry always works, on any computer.

PoseStudio starts on the fastest device it finds. If a render on the graphics card fails to start, update the card's driver, or pick the processor. A render that fails on a graphics card says what the engine reported, and adds what usually helps when the card ran out of memory: a smaller **Size**, or the processor.

## What a render takes from the scene

- **The camera**: the view the viewport is looking through — the Perspective view, one of the flat (orthographic) views as you turned it, or one of your [cameras](cameras.md), with its lens and projection, its shift, its **depth of field**, its exposure and its white balance.
- **Every figure and model, as posed**, with the shapes the pose brings — the corrective shapes at bent joints, the Soft Body Physics tab's soft tissue, the flesh pressed together at a folded knee or elbow, the hair where it hangs and lies.
- **The materials** as the [Materials](materials.md) tab shows them, with their texture maps and their [overlays](materials.md#overlays-tattoos-marks-and-makeup) — color, roughness, metal, the specular reflection, a top coat, sheen, thin film, glass and its tint, emission, cutouts, normal and bump maps, the texture tiling.
- **Skin** scatters light under its surface, by the material's Translucency Weight and the Environment tab's **Subsurface** dial.
- **The lighting**: the environment's panorama at its rotation and strength, the ambient fill, and the key light with its direction and intensity. **Exposure** and the **Tonemap** switch apply to the picture as they do to the viewport.
- **Your lights**: every [light](lights.md) that is switched on — point, spot, area and sun — at its place, color and intensity, each casting shadows unless its **Casts shadows in a render** switch is off. The size of a source (a point or spot light's Radius, an area light's Width and Height, a sun's Size) is what makes its shadows soft.
- **The backdrop**: the viewport's grey when the backdrop is off, the panorama when it is on, at the backdrop's brightness — or, in the **Image** mode, the picture, as the viewport frames it: see [A picture behind the figure](#a-picture-behind-the-figure) below.
- **The post processing**: everything on the Render window's [Post Processing tab](#the-post-processing-tab) — the color adjustments and grading, the lens effects, the bloom and glare, the enhancement and the film grain. The viewport shows none of it.
- **The floor**: with **Shadows** on, the floor shows the shadows that fall on it and nothing else, as in the viewport. The **Softness** dial is the key light's size: crisp shadows at 0, soft ones at 1.

## Where a render differs from the viewport

A path tracer has no shortcuts to turn up or down, so a few of the viewport's dials have nothing to act on:

- The **shade mode** does not matter: a render is always the photoreal picture.
- **Post processing** is the render's alone: the viewport shows the scene without the [Post Processing tab](#the-post-processing-tab)'s settings, with only the PBR Shaded mode's default glow.
- **Shadows** are the real ones. The key light's shadow is as dark as the rest of the lighting leaves it, and as long as the light is low; the environment's own lights throw shadows too, and so does every light you placed — the PBR Shaded mode draws none for those. The shadow **Intensity** and **Reach** dials do not apply.
- The **Specular** dial does not apply: reflections of the environment are as strong as its light.
- The **Rim** light is not rendered.
- The backdrop is drawn sharp — the **Blur** dial does not apply — and **Dome** mode renders as **Environment**.
- **Glass** refracts and reflects for real, where the viewport only tints what is behind it. The **eyes' clear surfaces** are thin films: a render shows the eye through them, unbent, with their reflections on top.
- **Displacement** is rendered: a material with a displacement map is subdivided and really moved by it ([the Displacement section](materials.md#displacement) says how far and how finely). The viewport's other modes do not displace, so a displaced surface's outline differs between PBR Shaded and a render; the Rendered mode shows it.
- The **Detail** layer of a material is not rendered yet.
- **Gaussian splat scenes** are not path traced — a capture is a recorded picture, not surfaces a ray can be traced against — but they are *in* the render: see [Gaussian splat scenes in a render](#gaussian-splat-scenes-in-a-render) below.
- The selection outline, the joint highlight, pins, the skeleton, the light markers and the grid are the viewport's own and never appear in a render.

## Gaussian splat scenes in a render

A Gaussian splat scene is a photograph you can walk around: it has colors, but no surfaces for light to bounce off. So a render does with it what film does to put a computer-made character into a filmed place. The capture is drawn as the viewport draws it — at the render's own size, with its colors exactly as they were photographed — and the path-traced scene is laid *into* it:

- **The capture is the picture's plate.** Wherever nothing of your scene is in front of it, it comes out of the render as it looks in the viewport.
- **Your figure stands in it.** What of the capture is behind her is behind her, with her edges, her hair and her lashes blended against the capture itself; what of the capture stands in front of her — a chair, a doorway, a branch — is in front of her.
- **Her shadow falls on the capture's floor.** With **Shadows** on, the shadows she casts on the floor darken the capture there, as light does. For this the capture's floor has to lie on the grid's plane: whatever of the capture lies within about four centimetres of it is treated as the floor. If the shadow is hidden under the capture's ground, or floats above it, move the capture up or down with the Properties tab's **Up-Down (Y)** until its floor meets the grid.

A scene of splats alone renders too: the capture, at any size, as a picture.

What a capture does *not* do in a render, because it is not made of surfaces:

- It **casts no shadow** on your figure or on the floor, and it does not light her: she is lit by the environment and your lights, so choose a panorama and lights that agree with the place.
- It is **not reflected** in her eyes, in glass or in metal, and it does not show through glass: a pane of glass in front of a capture shows the environment behind it instead.
- The **exposure**, the tonemap and the lights leave it alone, as in the viewport.

**Transparent** keeps the capture in the picture with its own coverage. An **OpenEXR** file holds the capture's colors taken back to linear values, so that the file looks the same once the tonemap is applied.

Drawing a capture at a render's size needs room on the graphics card for a moment — about a gigabyte at 4K. If there is not enough, the render goes on without the capture and the status line says so; choose a smaller size, or close other programs that use the card.

The **Rendered** shading mode shows a capture too, laid over the traced picture as the PBR Shaded mode lays it over its own — in front of the figure and behind her. The shadow on the capture's floor, and the soft fringe of hair against the capture, are the render's.

## A picture behind the figure

With the Environment tab's backdrop in the [Image mode](environment.md#a-picture-behind-the-figure), a render puts the picture behind the figure as the viewport does — placed, zoomed, blurred and adjusted the same — and lays the path-traced scene into it as film lays a character into a photographed place. The [Color mode](environment.md#a-color-or-a-gradient-behind-the-figure)'s color or gradient is laid under a render the same way, at the render's size:

- **The scene is rendered over nothing**, and laid over the picture: her edges, her hair and her lashes are blended against the picture itself, with no line of grey around them.
- **Her shadow falls on the picture.** With **Shadows** on, the shadow she casts on the floor darkens the picture where it falls, as light does — on whatever the picture shows there.
- **The picture lights nothing and is in no reflection**: she is lit by the environment and your lights, as in the viewport. Choose a panorama and lights that agree with the room.

A **Cartoon** render puts the picture where the paper would be. A **Transparent** render — Cycles or Cartoon — leaves the picture out: the figure and her shadow on nothing, ready to be laid over the picture in another program.

The **Rendered** shading mode shows the picture too: the traced picture laid over it, with her shadow on it.

**With AI Enhance**, the pass sees the render with the picture in it. The **Enhance backdrop** checkbox on the Render window's AI Enhance tab says what becomes of the picture:

- **Unticked** (the default): the backdrop is kept. The enhanced figure is laid back over the picture as the render had it, by the render's own outline, softened over a few pixels. The picture comes out of the pass unchanged.
- **Ticked**: the pass's whole picture, the backdrop included. The AI model then redraws the picture as well: fine detail of the room changes, and writing, signs and faces in it may be redrawn into something else.

Ticking or unticking it changes what is shown at once, without running the pass again. It is greyed in a copy of PoseStudio without AI Enhance; a render with no picture backdrop is enhanced whole either way.

## Saving

**Save Image…** offers three kinds of file:

| File | What is saved |
| --- | --- |
| **PNG** | The picture as shown. Keeps the transparency of a **Transparent** render. |
| **JPEG** | The picture as shown, smaller, without transparency. |
| **OpenEXR** | The renderer's own values: linear, 32-bit, with the exposure applied and *before* the tonemap — the file to take into a compositing or grading program. Keeps transparency. |

The file's kind goes by its extension. A name typed without one gets the extension of the kind chosen in the dialog; a name whose extension is no kind of image PoseStudio can write is refused, with a message saying which extensions to use.

The dialog opens in the folder you saved to last, offers the kind of file you saved last, and suggests a name that is not taken yet — *render*, then *render 2*, *render 3* — so saving a second picture does not begin with a question about replacing the first.

## AI Enhance

**AI Enhance** makes a photorealistic version of a Cycles render: the same scene and the same character, with true-to-life skin, eyes, hair and light. It is meant to add nothing — no objects, clothing, hair or features — and to keep the framing, the pose and the light where the render has them. Bring the Render window's **AI Enhance** tab to the front: the **Render** button at the bottom of the window reads **Render AI**. Click it (or press `F12`, or `Ctrl+Enter` in the prompt box):

- With a finished **Cycles** render of the scene as it is in the window — nothing changed since it was made, and the Cycles tab's settings the same — AI Enhance works on that render, without rendering again.
- With anything else in the window — nothing yet, a Cartoon render, a render you stopped, a render of the scene before you changed it — a Cycles render is made first, with the Cycles tab's settings, and AI Enhance works on it when it has finished.

The picture AI Enhance makes takes the render's place in the window. The status line says what it is doing — *loading the model…* the first time, then its steps — and how long it took. `Esc` stops it; the window then shows what it showed before.

AI Enhance runs only when you click **Render AI**. Changing the tab's settings, rendering from the Cycles tab, or choosing another prompt runs nothing; click **Render AI** again to see a change. With nothing changed since its last picture, **Render AI** is greyed. Every picture it makes of the render shown is kept, and going back to settings it has made a picture at shows that picture again at once: see [Results and variations](#results-and-variations).

- **Strength** sets how far the picture may change: lower keeps closer to the render, higher makes more of it photographic (50 is the default). It is a dial, not a few settings: every step up changes the picture a little more, from 0, the gentlest pass, to 100, where skin gets its strongest detail and shine.
- **Seed** is the number the AI model's noise is made from. The same render at the same settings and seed gives the same picture again; another seed gives another take on it: the same character and pose, with different skin detail, such as how glossy the skin reads and where small marks and freckles fall. Type a whole number from 0 to 4,294,967,295, click **Random** for a new one, or click the arrow beside it to go back to 42, the seed AI Enhance always used before it had this setting (so a picture made then can be made again). When a seed gives a picture you like, the status line says which seed it was. Changing the seed runs nothing; click **Render AI**.
- **Close-ups of hands and feet** (on by default): after the whole picture, each hand and foot in view is enlarged and given a pass of its own, which adds knuckles, skin creases and nails that the whole picture is too small for, and is then laid back in over that hand's or foot's own skin — nothing around it changes. It costs about a second a hand or foot, and the status line counts them (*close-up 2 of 4*). A hand or foot that already fills much of the picture gets none, and nor does one hidden behind something. Untick it for the whole-picture pass alone.
- **Close-up of the face** (on by default): the same for each face in view — enlarged from the render, given a gentler pass of its own and laid back in over the face's own skin. A face that is small in the picture, as in a whole figure or two people, is where the whole-picture pass changes a character most: on its own it may give her other eyes, another skin tone, another age. The close-up draws the same face sharply from the render and keeps the character's own, which is why it is on. Hair that falls across the face, a fringe or loose strands, carries on across it. It costs about a second a face, and is counted with the hands and feet in the status line. A face that already fills much of the picture gets none: the whole-picture pass already sees it at its own size. Untick it to see the whole-picture pass's own face, and compare any face with the render by holding **Compare**.
- **Full resolution** (on by default): an AI model works on pictures of about a megapixel — 1024 × 1024, or a little over 1280 × 720. A render larger than one and a half times that (1920 × 1080 and up) is enhanced **at its own size**, in overlapping pieces of the model's size, each laid back in with soft edges, so a 4K render keeps its own fine detail: single hairs, pores, the edges of the eyes. Each piece takes about as long as a whole-picture pass, so the pass takes longer the larger the render — a 1920 × 1080 render is enhanced in 3 pieces, a 2560 × 1440 one in 6 and a 4K one in 14 (about a minute on a fast card) — and the status line counts them (*tile 3 of 14*). The close-ups of hands and feet still run after the pieces where a hand or foot is small in the picture. Unticked, a large render is enhanced as one picture of about a megapixel and enlarged to its size: much quicker, and as soft as an enlarged picture is. Making one large picture in one go instead does not work: at four megapixels the model paints wet streaks on skin, and at eight it loses the picture.
- **Compare**, in the footer under the tabs, shows the render as it was for as long as you hold the button.
- **Save Image…** saves the picture you are looking at: once AI Enhance has run, the enhanced one. An OpenEXR file then holds the enhanced picture's values taken back through the display transform, since the AI model works on the displayed picture, not on the renderer's linear values.
- Over a [picture backdrop](#a-picture-behind-the-figure), the tab's **Enhance backdrop** checkbox keeps the picture as it is (unticked, the default) or enhances it too (ticked). Changing it shows the difference at once, with no new run.

The pass keeps the render's own **tone**: the AI model's picture is given the render's brightness and color back, region by region, so the exposure and the white balance you set in the viewport hold. What the model adds is the detail. A render with a **transparent background** is enhanced as it is and keeps its transparency, outline included.

**It runs on this computer.** Nothing of your scene or your pictures is sent anywhere. It runs on the graphics card, separately from the rest of PoseStudio, and takes several seconds a picture on a fast card (more the first time, while the model loads). A Cycles render needs the card too: starting a render ends an AI Enhance pass that is still running. A pass ended that way says so in the status line (*AI Enhance was interrupted*): nothing went wrong, and **Render AI** runs it again. The **Rendered** shading mode pauses while a pass runs.

### Results and variations

AI Enhance keeps every picture it makes of the render shown — up to eight; past that the oldest goes. Once there are two, they are shown in a row of small pictures under the render:

- **Click one** to show it. The **Strength** and **Seed** it was made at are put in the AI Enhance tab, so **Render AI** stays greyed: that picture is what the tab would make. If it was made with another model or prompt than the tab holds now, **Render AI** is live — clicking it makes the picture for the tab as it is (or shows it at once, if it was made before).
- **Make 4**, in the tab's **Variations** row, runs AI Enhance four times in a row: at the seed in the **Seed** box and at three seeds picked at random. The first is shown as soon as it is made; the others are added to the row as they come, without changing the picture you are looking at. The status line says which is running (*variation 2 of 4*), and `Esc` stops them: what was made is kept. It takes four passes' time.
- Going back to settings a kept picture was made at — the seed of one you liked, the Strength you had before — and clicking **Render AI** shows that picture at once, without running again.
- The status line says which picture of the row is shown (*result 2 of 4*), and **Save Image…** saves the one shown.

A new render lets the row go: it belongs to the render it was made of.

### The graphics card

The standard model needs about 7 GB of the graphics card's memory while it works, and holds about 5 GB between pictures. Three settings decide how it shares the card:

- **Device** chooses where AI Enhance runs. **Automatic** is the graphics card (the list names it); a computer with several cards lists each one. **Processor (very slow)** runs AI Enhance without a graphics card, on any computer: the same picture, about thirty times slower — several minutes for a small render, far longer for a large one. Pointing at the list says how much memory the chosen model needs and how much the device has free.
- **When the card has less free memory than the model asks for**, AI Enhance fits the model to it by itself: it keeps less of the model on the card at a time, and is a little slower (about a tenth slower with 3 GB less to spare). The picture is the same. A card with too little memory even for that is marked *(low memory)* in the list, and **Render AI** asks first: use the processor, or try the card anyway. Closing other programs that use the card frees memory.
- **Keep the model loaded** (on by default): a Cycles render needs the card's memory too, so starting one used to let the AI model go, and the next **Render AI** loaded it again (a few seconds). Now the model stays loaded through the render when it takes little of the card — no more than about a third of it (a card of 16 GB or more, for the standard model) — and the next Render AI starts at once. On a smaller card, or with this unticked, a render lets the model go as before. A model on the processor is never let go for a render: it uses the computer's memory, not the card's. A model kept loaded is let go when AI Enhance has not been used for five minutes.

If AI Enhance runs out of memory anyway, the status line says so: choose another device in the **Device** list (the processor works, but slowly), or close other programs that use the card.

### The model

Every AI Enhance model is in one folder, the **AI models folder**: PoseStudio's standard model is downloaded into it, and model files of your own go into it too. **Open Models Folder**, under the **Model** list, opens it. It is `AppData\Local\PoseStudio\AI Models` in your user profile unless you choose another under **Edit → Preferences → Assets → AI models folder** — on a drive with more room, for example. It is not in your library in Documents on purpose: models are gigabytes, and a Documents folder is often one a cloud service copies.

**It is laid out as ComfyUI's models folder is**, so you can choose ComfyUI's own `models` folder in Preferences and share its models with PoseStudio:

| Folder | What goes in it |
| --- | --- |
| `checkpoints` | A model of your own that is a whole checkpoint (its text encoder and VAE inside it). |
| `diffusion_models` | A model of your own that is a diffusion model alone, and the standard model's diffusion model. |
| `loras` | Your LoRAs. See [LoRAs](#loras). |
| `text_encoders` | The standard model's text encoder. |
| `vae` | The standard model's VAE. |

PoseStudio makes these folders the first time AI Enhance is used. It also reads `unet` and `clip`, ComfyUI's older names for `diffusion_models` and `text_encoders`. Folders of your own inside `checkpoints`, `diffusion_models` and `loras` are fine, and so is a file that is a symbolic link to a model kept elsewhere (a linked *folder* is not followed). A model file left at the top of the AI models folder is in no folder PoseStudio looks in: the **Model** list says so on a greyed line, and pointing at it names the files and where they go. A standard model downloaded by an earlier PoseStudio lies at the top; PoseStudio moves it into its folders by itself the first time it reads the folder.

The first time you click **Render AI** AI Enhance needs its model: about 5 GB, downloaded once. A window says what the files are, how big, under which licenses and from where, and downloads them when you click **Download**; once they are here, Render AI goes on. **Download Model…**, under the models folder's link, is there while the chosen model is not downloaded. A download that is stopped — **Cancel**, or a dropped connection — keeps what has arrived, and the next one goes on from there. A file that is already in the folder, whole, is not fetched again. Every file is checked when it has arrived.

**The Model list** has every model in the folder. It is looked through again each time you open the list, so a file you have just put in the folder is there. PoseStudio reads what a new file is in the background, and for a moment the list says *Reading 1 new file…*; then the file is in the list if it is a model the pass can run. A model that cannot run yet says why when you point at it (*not downloaded*, or a part it needs that is missing). A file that is no model the pass can run — a text encoder or a VAE on its own, a video model, a LoRA put among the models — is counted on a greyed line at the end, and pointing at that line lists each one with the reason.

**A model of your own**: put the model file (`.gguf` or `.safetensors`) in the AI models folder's `checkpoints` folder, or in its `diffusion_models` folder if it holds only the diffusion part. Such a model borrows the standard model's other parts for its family; a settings file beside it, `<model file name>.json`, can give it a name, its own parts and its own prompt, and set how it runs. Keep the standard model's own files in their folders under the names they were downloaded with: that is how PoseStudio knows them.

The settings file is a small JSON file. Every key in it is optional:

```
{
  "name": "My model",
  "textEncoder": "parts/clip.safetensors",
  "vae": "parts/vae.safetensors",
  "prompt": "A photograph of a real person …",
  "negative": "3d render, cgi, plastic skin",
  "steps": 30,
  "cfg": 4.0,
  "sampler": "euler",
  "denoise": [0.1, 0.3],
  "strength": 50,
  "closeups": { "hand": "A photograph of a real hand …", "foot": "A photograph of a real foot …",
                "face": "A photograph of the same face …",
                "denoise": [0.1, 0.25], "faceDenoise": [0.1, 0.2], "size": 512 }
}
```

`textEncoder` and `vae` are paths relative to the model file. `cfg` is the guidance: 1 runs without it (a negative prompt then has no effect), more steers between the prompt and the negative prompt; `negativeCfg` is the guidance to use only when a negative prompt is given to a model whose `cfg` is 1. `denoise` is how much of the picture may change at Strength 0 and at 100: the share of the model's steps that are run, from 0 to 1. A model of the FLUX.2 family runs exactly that share; any other model runs the next whole step up, so with few steps several Strength values make the same picture. `closeups` gives the model the hand and foot close-ups, with their own prompts, `denoise` and enlarged `size` (a multiple of 16, from 256 to 1536); without it a model of your own makes none. Its `face` prompt gives it the face's close-up too (the **Close-up of the face** box is greyed for a model without one), at `faceDenoise`, or at the hands' `denoise` where the file gives none: keep it gentle — a face changed more than a little is another person. A key the file does not name keeps the value PoseStudio uses for that model's family, and with a mistake in the file the model is listed but cannot run: pointing at it in the Model list names the mistake.

A model of your own is usually an **image model** rather than an editing model like the standard one: it makes its picture by redrawing the render. A whole checkpoint, with its text encoder and VAE inside it, works as it is. Such a model keeps the pose, the framing and the light, but draws a face and a body of its own kind. At a high Strength it adds what is not in the render, such as hair on a bald figure. Keep its Strength low (the default, 50, is a light pass), and use the standard model when the character must stay exactly as it is.

### More models

**Find Models on Civitai**, across from Open Models Folder, opens [Civitai](https://civitai.com)'s list of models in your web browser, filtered to the ones AI Enhance can run, the most downloaded first:

- **SDXL checkpoints**, and **Pony** and **Illustrious** checkpoints, which are built on SDXL — whole checkpoints, each carrying its own text encoders and VAE. Put one in the AI models folder's `checkpoints` folder. Pony and Illustrious models are mostly made for anime and illustration; for a photographic result, look for the ones whose pages say *realistic* or *photo*.
- **SD 1.5 checkpoints** — whole checkpoints of the older family, into the `checkpoints` folder too. AI Enhance runs them at a smaller size and enlarges the result, and they change a face a little more than SDXL does.
- **FLUX.2 klein 4B fine-tunes** — versions of the standard model trained further, usually the diffusion model alone. Put one in the `diffusion_models` folder: it borrows the standard model's text encoder and VAE, so the standard model must be downloaded too.

Only `.safetensors` and `.gguf` files are listed, the two kinds PoseStudio reads. Some kinds of model on Civitai are left out of the list:

- **FLUX.1** (dev, schnell, Krea): a whole FLUX.1 checkpoint does run, but most on Civitai are the diffusion model alone, which AI Enhance cannot run.
- **FLUX.2 klein 9B** and **klein 4B base**.
- **The fast, distilled versions** (Lightning, Hyper, Turbo, LCM), which want other settings than AI Enhance gives their family.
- **NoobAI**, which is made for anime.
- **Video models**.

You can change the filters on the page to look further, but a model outside them may not run: the **Model** list counts a file it cannot read as a model on its greyed line, and a model it reads but cannot run says so when you render with it.

Civitai is another company's website, and PoseStudio only opens the page: what you download from it is between you and the site. **Every model there has a license of its own** — some forbid commercial use, some ask for credit — so read it before you use the model, as with LoRAs.

### LoRAs

A **LoRA** is a small file — tens to a few hundred megabytes — that teaches an AI model one thing more: a style, a look, a kind of skin or light. The **LoRAs** group of the AI Enhance tab has two slots, **LoRA 1** and **LoRA 2**; each is *None* or a LoRA, and every LoRA chosen is applied to the whole pass and to the close-ups alike.

- **Where they go**: put the LoRA file (`.safetensors` or `.gguf`) in the AI models folder's `loras` folder, or in a folder of your own inside it. **Open LoRAs Folder**, under the two slots, opens it; **Find LoRAs on Civitai**, across from it, opens [Civitai](https://civitai.com)'s LoRAs for the model chosen in the **Model** list in your web browser, the most downloaded first (its tooltip names the base models it shows, and it is greyed for a kind of model Civitai has no LoRAs of). For an SDXL checkpoint whose file name says *Pony* or *Illustrious* it shows those LoRAs, else SDXL's own; for the standard model, FLUX.2 klein 4B's, those trained on klein 4B's base model included. The LoRA lists are looked through again each time you open one, so a file you have just put there is listed once PoseStudio has read it (*Reading 1 new file…* meanwhile). A file in the `loras` folder that is no LoRA — a model put there by mistake — is counted on a greyed line at the end of the lists; a LoRA put among the models is counted on the **Model** list's.
- **Only a LoRA made for the chosen model can be chosen.** A LoRA is made for one model and does nothing useful with another, so PoseStudio reads from the file which model it fits, by the sizes of the layers it changes. A LoRA made for another model is listed greyed, with *(for another model)* after its name, and pointing at it says why. Choose another model in the **Model** list and the lists say which LoRAs fit that one: a LoRA already chosen that does not fit stays in its slot, greyed, and is left out of the pass; pointing at the slot's name says why. A LoRA whose file does not say which model it is for can be chosen; if it was made for another model, it changes nothing much.
- **Weight (%)**: how strongly the LoRA acts. 100 is as it was trained; a LoRA's author who suggests a weight of 0.8 means 80 here. Lower it when the LoRA changes the picture too much; up to 150. At 0 the LoRA is left out of the pass altogether. The arrow beside it brings back the LoRA's own weight.
- **Trigger words**: many LoRAs act only when the prompt holds a word or two they were trained with. Point at a LoRA in a slot's list to see its trigger words (when its settings file gives them, below), and type them into the prompt box.
- **A LoRA's own settings**: a small JSON file beside the LoRA, `<LoRA file name>.json`, can give it a name for the lists, its trigger words and the weight it is chosen at. Every key is optional:

```
{
  "name": "Film grain",
  "triggerWords": "film grain photo",
  "weight": 80
}
```

A file with a mistake in it is passed over: the LoRA is listed under its file's name, at 100, and pointing at it names the mistake.

Choosing a LoRA, or changing its weight, is a change like any other on the tab: it runs nothing until you click **Render AI**. The status line says *with a LoRA* or *with 2 LoRAs* for a picture made with them, and names any LoRA that was left out. A **saved prompt** remembers the LoRAs and their weights that were chosen when it was saved, and choosing it chooses them again.

PoseStudio comes with no LoRA. Mind each LoRA's license: many are free for any use, some are for personal use only, and a LoRA trained on a person's likeness or on someone's art carries their rights too.

### The prompt

The **Prompt** group of the AI Enhance tab shows what the AI model is asked to do. To begin with it is the chosen model's own prompt, which is written to keep the scene and the character as they are and make them photographic.

**Each model has its own prompt**, which is why the box changes when you choose another model while it holds the model's own. The two kinds of model are asked in different ways: the standard model is an *editing* model and is given an instruction (*Make this 3D render look like a real photograph of the same person…*), while an ordinary image model of your own is given a description of the picture it should make (*A photograph of a real person…*) and a negative prompt. One model's prompt makes a poor picture with the other kind. A prompt of your own is never replaced.

- **Change it, or add instructions** of your own, in the box, then click **Render AI** (or press `Ctrl+Enter`): AI Enhance runs with what the box holds. While the new picture is made, the last one stays on screen. Typing in the box runs nothing.
- **Reset** brings back the chosen model's own prompt and negative prompt.
- **Saved prompts**: the **Saved** list above the box has **Model's Own** — the chosen model's prompts — and the prompts you have saved. **Save Prompt As…** at the end of the list keeps the prompt and the negative prompt in the boxes under a name; choosing a saved prompt puts them back; **Delete Saved Prompt…** forgets the saved prompt that is in the box. The list's caption says what is in the boxes: *Model's Own*, a saved prompt's name, or *Edited*.
- A prompt of your own stays when you choose another model. When the box holds the model's own prompt, it follows the model: another model's own prompt takes its place.
- **What is remembered**: the boxes are kept for the next time PoseStudio starts. An edited prompt you have not saved stays until you choose **Model's Own** or click **Reset**, which forget it for good.
- **Negative prompt**: the second box says what the picture should *not* have — for example *3D render, CGI, plastic skin, blemishes, spots, moles, freckles, wrinkles, veins, oily shiny skin*, which takes the last small marks off the skin for a smooth, retouched look. The standard model's own negative prompt is empty: its prompt already asks for a clear complexion, and a negative prompt makes the pass take nearly twice as long, since the model then makes its picture twice over, once with each prompt, and steers between them. With a model that cannot be steered that way the box is greyed and its tooltip says so. It is kept, saved and reset with the prompt, and it follows the model the same way.

The pass's line in the status bar says *with your prompt* when the picture was made with a prompt that is not the model's own. A prompt is no guarantee: the model takes it as a request, and wording that asks for something the render does not have — a change of pose, of body or of clothing — is followed loosely or not at all.

## If this copy has no render engine

The Cycles render engine is a separate part of PoseStudio: a plugin in the `engines` folder beside the application, loaded the first time you make a Cycles render or choose the **Rendered** shading mode — a Cartoon render never loads it. The installer and the portable zip include it; a copy built from the source code has it only if it was built with the engine turned on (the repository's README says how).

Without it everything else works as usual. The Render window opens all the same, on its **Cartoon** tab: the cartoon renderer is part of the application itself and renders in every copy. On the **Cycles** tab the Render button is greyed, and the status line says the engine is not installed; `F12` and **Render → Render Image** make a Cartoon render instead. Choosing the Rendered shading mode brings a message that it is not available, and the viewport stays in PBR Shaded.

A copy built from the source code has AI Enhance only if it was built with it turned on (the README says how); without it the **AI Enhance** tab is greyed, and so is **Render AI**, which says why when you point at it. AI Enhance also needs the Cycles engine, since it works on a Cycles render.

An engine that is installed but will not load — a file missing beside it, an engine built for another version of PoseStudio — says so too, with the reason: in the Render window's status line (*The Cycles render engine could not be loaded: …*) and when a Cycles render is asked for.
