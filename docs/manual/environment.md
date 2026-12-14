# Lighting and Environment

The **Environment** tab on the side panel lights the scene. In the PBR shading mode the figure is lit by an HDR panorama — the environment surrounds it, reflects in it and casts its soft light from every direction — plus one adjustable key light for the direct sun or lamp and its shadow. The simpler shading modes use just the key light and a fixed studio rig.

For lamps, spotlights and softboxes of your own, placed in the scene, see [Lights](lights.md): they add to everything on this page.

Every dial is a **scrub field**: drag left or right across it to change the value, or click it once to type a number. Hold **Shift** while you drag for fine control — a tenth of the step, at a tenth of the speed (see [Fine control](interface.md#value-fields-and-fine-control)). Each row has a small **restore** button that returns that one setting to its default, and **Restore All Defaults** at the bottom resets everything. Rest the pointer on a row for a line about what it does. A row that has nothing to act on at the moment is greyed, with its value kept: the backdrop's Blur and Brightness while the backdrop is Off, Dome radius in any mode but Dome, and the shadow's Intensity, Softness and Reach while shadows are off. The [backdrop picture](#a-picture-behind-the-figure)'s rows are shown only in the Image mode, the [backdrop color](#a-color-or-a-gradient-behind-the-figure)'s only in the Color mode, and the panorama backdrop's only outside both. Changes show immediately, and each one is an undo step (`Ctrl+Z`) like a pose edit — except choosing an HDRI, which is not undoable. (Choosing a backdrop picture is.)

## Choosing an HDRI

The **HDRI** button shows the name of the current panorama. Click it for a menu of every `.hdr` and `.exr` panorama PoseStudio knows of, each with a thumbnail. They come from two places, shown as one list:

- **The stock panoramas** that ship with PoseStudio, in the `HDRIs` folder of the *Built-In* library. They stand there in a folder named for where they come from — `HDRIs\Poly Haven`, the free panoramas of [Poly Haven](https://polyhaven.com/hdris) — and the menu says so in their headings: *Poly Haven / Studios*, *Poly Haven / Nature* and so on. They are part of the application: an update replaces them, and there is nothing to set up.
- **Your own**, in the `HDRIs` folder of *My PoseStudio Library* (`Documents\My PoseStudio Library\HDRIs`, or wherever you keep that library; in a library made by a version up to 0.4.4 the folder is named `hdri`, and PoseStudio keeps using it — and reads both, if you make an `HDRIs` folder beside it). Put a panorama there and it is in the menu. **Open HDRI Folder…** at the bottom of the menu opens this folder in Explorer.

**Subfolders are categories**: put panoramas into `Outdoor`, `Studio`, `Night` and they appear under those headings, files in the root of `HDRIs` first; a folder inside a folder reads level by level (*Outdoor / Night*). The stock panoramas keep their own headings, under *Poly Haven*, so a category of yours named like one of theirs stands beside it, not in it. A file or a folder whose name begins with a dot is [hidden](asset-manager.md#hiding-files-and-folders) and left out. The menu is rebuilt each time it opens, so files you add while PoseStudio runs appear at once.

A panorama that lies in both places — the same category, the same file name, the same size — is listed once, under its *Poly Haven* heading. (Versions up to 0.4.4 installed the stock panoramas into your own library's `hdri` folder, in `Studios`, `Nature` and the other categories. Those copies are yours and are left alone; you may delete them, since the application now brings its own.)

A thumbnail is any image with the same file name as the panorama in the same folder (`beach.hdr` + `beach.jpg`); PoseStudio prefers webp, then png, jpg, jpeg, bmp, gif and tif. The stock panoramas come with previews.

Switching panoramas recomputes the lighting in the background; the viewport keeps showing the previous environment for a moment, then the new one lands. (That is where the panorama's reflections are made: blurred once for each level of roughness, so that a glossy surface mirrors it and skin shows a soft sheen. A sun or a small bright window in the panorama is reflected as one soft glow on a rough surface, as it is in a render.) When it does, the **key light turns to face the environment's sun** — its azimuth and elevation are set to where the brightest light in the panorama comes from — so the shadow and the highlights agree with the backdrop. Overcast panoramas leave the key light where it was. You can always re-aim it by hand afterwards.

A panorama can also be chosen from a library: double-click an `.hdr` or `.exr` file in the [Asset Manager](asset-manager.md) and it becomes the environment, as if picked here.

If a panorama cannot be used — its file has gone since the menu was built, or it cannot be read — the lighting stays as it was, and the HDRI button goes back to naming the environment that is still lighting the scene. A panorama with broken pixels (values that are not numbers, or infinite or negative, as some rendered `.exr` files have) is used all the same, with those pixels read as black; the log says how many there were.

With no panoramas at all, PoseStudio lights the scene with a built-in **Procedural Studio** environment.

## Environment

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **HDRI** | | the starter studio panorama | The panorama that lights the scene (see above). |
| **Rotation (°)** | 0 – 360 | 0 | Turns the environment about the figure. In the PBR mode the key light turns with it, so the sun stays where the backdrop shows it. |

## Backdrop

What is drawn *behind* the figure. Lighting is unaffected by the backdrop mode: the panorama lights the scene whatever is drawn behind it.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Mode** | Off / Environment / Dome / Image / Color | Off | *Off* keeps the plain viewport grey. *Environment* shows the panorama all around, as an infinite sphere. *Dome* projects the panorama's ground onto the floor, so the figure stands on the environment's floor and its shadow falls on it. *Image* puts a picture behind the figure, and *Color* one color or a two-color gradient, in every shading mode and in a render — see below. Environment and Dome show in the PBR mode only. |
| **Blur** | 0 – 4 | 1 | Defocuses the backdrop, in steps; 0 is sharp. |
| **Brightness** | 0 – 2 | 1 | The backdrop's own exposure — turn the background a stop down without darkening the figure. |
| **Dome radius** | 2 – 100 | 12 | The size of the dome in metres. Smaller domes bring the floor's features closer. |

### A picture behind the figure

The **Image** mode puts a photograph — a room, a street, a studio wall — behind the figure, the way a photographer's backdrop stands behind a model. It shows in every shading mode (the Cartoon, Clay and wireframe modes too), in the [Rendered](shading.md#the-rendered-mode) mode and in a [render](rendering.md#a-picture-behind-the-figure), and it never turns or moves with the camera: it is the back of the frame, whatever the view. The figure's floor shadow falls on the picture as it would on the floor, and the grid's lines are hidden behind it. The picture does not light the figure — the HDRI does; for a figure that looks as if she stands in the room, choose a panorama whose light is like the picture's.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Picture** | | none | The picture's file name. **Browse…** chooses one (see below), and choosing one turns the Image mode on; the **×** at the row's end removes it. |
| **Fit** | Fill / Fit / Stretch | Fill | How the picture meets the frame's shape. *Fill* covers the whole frame and crops what is over; *Fit* shows the whole picture with the viewport's grey beside it; *Stretch* distorts it to the frame. |
| **Zoom (%)** | 10 – 400 | 100 | Enlarges the picture about the middle of the frame; 100 is the size the fit gives it. |
| **Offset X (%)** | −100 – 100 | 0 | Moves the picture right (positive) or left, as a share of the frame's width. |
| **Offset Y (%)** | −100 – 100 | 0 | Moves the picture up (positive) or down, as a share of the frame's height. |
| **Brightness (%)** | 0 – 200 | 100 | The picture's light: 50 is a stop darker, 200 a stop brighter. The figure is unaffected. |
| **Contrast (%)** | 0 – 200 | 100 | The picture's contrast about mid grey; 0 is flat grey. |
| **Saturation (%)** | 0 – 200 | 100 | The picture's color: 0 is black and white, 200 twice the color. |
| **Blur (%)** | 0 – 100 | 0 | Puts the picture out of focus behind the figure, as a long lens does; 0 is sharp. |

There is no rotation: a backdrop is upright, as it was photographed.

**Choosing the picture.** The Image mode starts with no picture: chosen with none, it shows the plain viewport grey until you pick one. The **Picture** row shows the chosen file's name (point at it for the whole path), or *None*. **Browse…** opens your system's file dialog: any `.jpg`, `.png`, `.webp`, `.bmp` or `.tif` on disk will do. The dialog opens on the picture already chosen; with none chosen it opens where you last chose one, or else in the stock pictures' folder. A picture can also be set from a library: in the [Asset Manager](asset-manager.md), a picture inside a `Backdrops` folder is listed as an asset of its own, and double-clicking it makes it the backdrop. A large picture is read in the background, and the viewport shows it a moment later.

**The stock pictures** ship with PoseStudio, in the `Backdrops` folder of the *Built-In* library: photographs of rooms from [Wikimedia Commons](https://commons.wikimedia.org/), in `Backdrops\Wikimedia Commons`, in six categories — *Apartments*, *Bathrooms*, *Bedrooms*, *Grunge* (run-down rooms), *Industrial* (warehouses and parking garages) and *Studios* — each in a landscape (`01`) and a portrait (`02`) crop. Their authors dedicated them to the public domain (CC0); see the folder's `license.txt` and the package's `licenses\NOTICES.txt`. *My PoseStudio Library* has a `Backdrops` folder of its own for your pictures: the Asset Manager lists them there beside the stock ones.

**Restore All Defaults** turns the Image mode off and returns its settings to the table's, but keeps the picture chosen — choose the Image mode again and it is there. The Mode's restore button does the same. The **×** at the end of the Picture row removes the picture and leaves the Image mode on, showing the plain grey; like every change here it is one undo step. (A project saved in the Image mode with no picture opens that way.)

**Saved with the project.** A [project](project-files.md) remembers the Image mode, the picture and every setting. If the picture is no longer where the project says — a project opened on another computer, or a library moved — PoseStudio looks for a picture of the same file name in the `Backdrops` folders of the *Built-In* library and of your own and uses it; found nowhere, the backdrop is turned off and the log says so. A project saved before there were picture backdrops opens with the backdrop as it was saved.

**In VR Mode** the headset shows no picture backdrop (a picture fixed to the eyes is no backdrop to a head that turns): it shows the viewport's grey behind the figure, and the desktop window does the same while VR Mode is on.

### A color or a gradient behind the figure

The **Color** mode puts one color behind the figure, or two colors blended across the frame — a studio's seamless paper, a sky, a spotlight's pool on a dark wall. It behaves as a [picture](#a-picture-behind-the-figure) does: it shows in every shading mode, in the [Rendered](shading.md#the-rendered-mode) mode and in a [render](rendering.md#a-picture-behind-the-figure), it is the back of the frame whatever the view, the figure's floor shadow falls on it, and it lights nothing. The colors come out as you choose them, whatever the exposure.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Fill** | Solid / Linear / Radial | Solid | *Solid* fills the frame with one color. *Linear* blends two colors along a line across the frame, at the **Angle**. *Radial* blends them out from the **Center** in a circle. |
| **Color** (**Color 1**) | | light grey | The backdrop's color — with a gradient, the color it starts with. Click the swatch to choose it. |
| **Color 2** | | dark grey | The color a gradient ends with. Shown with a gradient only. |
| **Gradient** | 0 – 100, 0 – 100 | 0, 100 | Where each color stands along the gradient, in percent — see below. Shown with a gradient only. |
| **Angle (°)** | 0 – 360 | 180 | The way a *Linear* gradient runs from color 1 to color 2: 0 is upward, 90 to the right, 180 downward. Shown with a linear gradient only. |
| **Center X (%)** | 0 – 100 | 50 | A linear gradient's middle, or a radial gradient's centre: across the frame from its left edge (0) to its right (100). |
| **Center Y (%)** | 0 – 100 | 50 | The same up the frame, from its bottom edge (0) to its top (100). |

**The gradient row** shows the gradient as it is drawn, with a handle for each color on it. **Drag a handle** to move where its color stands — hold **Shift** to move it by tenths — and **click a handle** to choose its color, as the swatches above do. The two numbers under the bar are the same two places, to type or scrub: before the first, the frame is color 1; beyond the second, color 2; between them the two blend. Put both on one number for a hard edge between the colors; cross them, and the blend runs the other way.

**What 0 and 100 are.** A *linear* gradient runs through its Center at the Angle, from one corner of the frame to the opposite one: with the Center in the middle, 0 falls on one corner and 100 on the other, whatever the frame's shape. A *radial* gradient is a circle about its Center — round on screen, whatever the frame's shape — with 0 at the Center and 100 at the frame's farthest corner. Pull the second handle in for a smaller pool of color 1 with color 2 all round it.

**The Angle** has a dial beside its number: press on the dial and drag round it to point the gradient, with **Shift** in steps of 15°.

The colors blend as they look on screen, as an image editor and a web page blend them. A gradient is drawn with a fine dither — a fraction of one level of brightness, pixel by pixel — so that a slow gradient across the whole frame shows no bands.

**Restore All Defaults** turns the Color mode off and returns its settings to the table's; each row has its restore button. Every change is an undo step — a color chosen in the dialog, a handle dragged, the dial turned. A [project](project-files.md) remembers the Color mode and every setting. **In VR Mode** the headset shows no color backdrop, as it shows no picture.

## Exposure and tone

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Exposure** | 0 – 3 | 0.65 | Overall brightness of the lit picture. |
| **ACES filmic tonemap** | on / off | on | The filmic curve that keeps bright highlights from clipping. Off, colors are simply clamped. |

## Image-based lighting

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Diffuse** | 0 – 3 | 0.5 | How strongly the environment lights the scene: the soft light that fills the figure, and what shiny surfaces reflect of it. |
| **Specular** | 0 – 2 | 1 | How strongly the environment reflects in the surfaces, on top of **Diffuse**: at 1 as a render reflects it. Lower it to tone down the shine in the viewport; a render does not read it. |
| **Ambient fill** | 0 – 1 | 0.15 | A flat lift of the shadows. |

## Key light

The one direct light — the sun, a window, a lamp. Its diffuse light wraps around skin the way light does, driven by the **Subsurface** dial below. It is the one light whose shadow the PBR Shaded mode draws; set its Intensity to 0 to light the scene with the environment and your own [lights](lights.md) alone.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Intensity** | 0 – 5 | 1.25 | Its brightness. |
| **Azimuth (°)** | −180 – 180 | 45 | Where it comes from around the figure: 0 is straight from the camera's home side; turn it either way to walk the light around. |
| **Elevation (°)** | 0 – 85 | 20 | Its height above the horizon. |

Both angles are re-aimed automatically when you switch HDRIs (see above); the restore buttons return them to the values in the table.

## Shadow

The key light's shadow, both on the figure and on the floor. The floor shadow is a soft area-light shadow: crisp where the figure touches the ground and widening as it trails away.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Enable shadows** | on / off | on | Off skips the shadow entirely. |
| **Intensity** | 0 – 1 | 0.75 | How dark the shadow is. |
| **Softness** | 0 – 1 | 0.25 | How quickly it blurs with distance from the contact point. |
| **Reach** | 1 – 25 | 4 | The distance in metres over which the floor shadow fades out. |

## Skin and rim

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Subsurface** | 0 – 1 | 0.5 | How far the key light wraps past the terminator on skin — the cheap translucency that makes skin read as flesh. 0 is an opaque surface. |
| **Rim light** | 0 – 1.5 | 0.25 | A photographic rim light from behind, separating the figure from the background. 0 is off. |

## Tips

- For a quick portrait: pick a studio panorama, set the backdrop to *Off* or a blurred *Environment*, and bring the key light's elevation up to 30–40°.
- For an outdoor scene: choose an outdoor panorama with a visible sun, set the backdrop to *Dome* so she stands on its ground, and let the auto-aimed key light cast the shadow.
- To put her in a photographed room: set the backdrop to *Image*, choose the picture, aim the key light from where the picture's window or lamp is, so her shadow falls the way the room's shadows do, and move the camera until her feet stand on the room's floor.
- For a studio look: set the backdrop to *Color* with a *Radial* fill, a light color 1 behind her and a darker color 2 at the edges, and pull the second stop in until the pool of light frames her; or a *Linear* fill at 180°, light above and darker toward the floor, like a lit paper sweep.
- The lighting dials are on the same undo history as poses, so `Ctrl+Z` after a lighting change undoes the lighting change, not your last pose edit.
