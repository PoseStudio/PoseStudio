# Cartoon Rendering

PoseStudio can draw any character or scene as a **cartoon** — flat colors, light cut into hard tones, ink lines — or as a **line drawing** with no color at all. It is one renderer with two faces:

- the viewport's **Cartoon Shaded** mode, which is live: pose, light and frame the picture while you look at it;
- a **Cartoon render**, which draws the same picture at any size, in a moment, as a finished image.

Nothing has to be prepared. The renderer works on what is in the scene — figures, FBX, glTF and USD characters, props — and reads each surface's own color, textures and glossiness.

## Seeing it in the viewport

Choose **Cartoon Shaded** in the shading picker of the viewport's control strip. The settings are on the **Cartoon** tab of the [Render window](rendering.md#the-render-window) (**Render → Cartoon Settings…** opens the window on it), and the viewport shows every change as you make it. Everything works as in any other mode: posing, the camera, selection, undo. A [project](project-files.md) saved in this mode opens in it.

The light is the scene's own. The **key light** of the [Environment tab](environment.md) decides where the shadows fall — turn its Azimuth and Elevation to move them — and any [lights](lights.md) you added shine as stepped lights of their own color.

## Making a Cartoon render

With the Render window's **Cartoon** tab in front, the **Render** button at the bottom of the window reads **Render Cartoon**: click it and the picture is there in a moment. **Save Image…** (`Ctrl+S`) saves it.

Where the scene's cartoon maps are not made yet — the viewport is in another shading mode, or you have just changed a setting that redraws them — the render makes them first, in the background, and the status line counts them (*Making the cartoon maps: 3 of 12*). The window stays usable meanwhile, and `Esc` stops the wait. The status line then says how long the whole render took, the maps included.

`F12` in the Render window does the same while the Cartoon tab is in front. **Render → Render Image**, `F12` in the main window and the strip's Render button always start with a Cycles render, whatever the viewport shows; bring the Cartoon tab to the front then for a Cartoon render. See [The Render window](rendering.md#the-render-window). The picture's size and transparency are the Cycles tab's **Size** and **Transparent background**. Once a Cartoon render is shown, **Render Cartoon** is greyed until you change the scene or a setting.

A Cartoon render

- frames what the viewport frames, at the **Size** you choose there (the picture keeps the viewport's height: a wider size shows more to the sides);
- is drawn at twice its size and averaged down, so lines and edges are smooth (a very large picture, where the graphics card cannot hold twice its size, at its own size);
- leaves out what is only there to work with: the floor grid, the selection outline, the joint highlight, light markers, the skeleton and the pins. The shadow on the floor stays;
- with **Transparent** on, has no background: the picture is transparent wherever the scene is not, and the floor's shadow is kept as a soft dark veil. PNG and OpenEXR keep the transparency. A **Glow** that spills past the scene's edge, over nothing, is kept: there the picture is as opaque as the glow is bright, so over a dark page it is the glow exactly and over a light one a veil of its color. (An OpenEXR file holds the glow as light, with the scene's own coverage.)

The lines are as wide in a render as in the viewport, in proportion: their width is measured on a picture 1080 pixels high and scales with the size.

A Cartoon render needs no render engine installed. It is made by the viewport's own renderer, on the graphics card.

**Compare**, in the footer, shows the scene before it was cartooned: hold it, and the window shows the same view, at the same size, as the viewport's **PBR Shaded** mode draws it; let go, and the cartoon is back. The photoreal picture is made with the Cartoon render, so it is of the same moment and framing, and a transparent render's is transparent too. It is only for looking: **Save Image…** saves the cartoon.

## The Cartoon tab

The Cartoon tab is a tab of the **Render window** (in earlier versions it was a tab of the main window's side panel): open it with **Render → Cartoon Settings…** (opening a closed window, that makes a Cartoon render of the scene at once), or from the tab column at the Render window's right. The window can stay open beside the main one while you work: the viewport's Cartoon Shaded mode shows every change as you make it.

The tab's settings are what both the viewport mode and a render draw. They belong to the scene: they are saved in a [project](project-files.md), return to their defaults with **File → New**, and every change can be undone. Each row has a small button that puts it back to its default; **Restore Defaults** does so for the whole tab.

### Style

A **style** sets every value of the tab at once — a starting point. Change anything afterwards and the picker reads *Custom*. The **Eyes** group alone is left as it is: the color of a character's eyes is the character's, not a style's.

| Style | What it is |
| --- | --- |
| **Anime** | The default: flat color in two tones, a tinted shadow, a fine colored line. |
| **Classic Cel** | The hand-painted cel: hard tones under a bold black line. |
| **Soft Toon** | Three tones with soft borders, lines in the surface's own color, a little glow. |
| **Flat Color** | No shading at all — the colors and the line. |
| **Comic Book** | Printed: halftone dots in the shadows, strong color, a heavy black line. |
| **Ink Drawing** | Lines alone on white paper. |
| **Manga** | Ink lines with screentone shadows. |
| **Pencil Sketch** | Graphite on warm paper, the shadows hatched. |
| **Noir** | Black ink: lines and solid black shadows. |
| **Blueprint** | White lines on blue. |
| **Pencil Drawing** | The whole picture drawn in pencil: greyscale, fine angled strokes, the lit side left as paper and the shadows and half tones drawn darker. |

### Shading

| Setting | What it does |
| --- | --- |
| **Cartoon Level** | How far the picture goes from the realistic one. At 0 the surfaces keep their painted detail and the light falls off smoothly. Rising, the textures are redrawn as a cartoonist would draw them — see [How textures are cartooned](#how-textures-are-cartooned) — the fine relief fades, hair painted strand by strand gathers into locks, and the light hardens into its tones. From 80 the textures are wholly the cartoon ones. |
| **Color Merge** | How different two colors of a texture must be to stay apart. Colors closer than that melt into one flat area; the border between colors further apart is drawn sharp. Low values keep fainter features — a blush, a freckle, the detail inside a lip — as areas of their own; high values keep only the strong ones: brows, lips, a tattoo's ink. |
| **Saturation** | How vivid the colors are. 100 is as painted and higher is more vivid. Below 100 the whole picture loses color — the surfaces, the lines' ink and the paper alike — down to a **greyscale** picture at 0. |
| **Bold Features** | How strongly the dark features painted in a texture are drawn in: eyebrows above all, and a tattoo's ink, a beard, dark makeup. At 0 they keep the tone the texture has; higher values darken them toward a drawn, solid shape. Soft shading and small marks — the tone round an eye, a mole — are left as they are. |
| **Tones** | How many tones the light is cut into. 1 is flat color with no shading; 2 is light and shadow; more adds steps on the lit side. |
| **Shadow Size** | How much of a form is in shadow. At 50 the border lies where the surface turns away from the light. |
| **Edge Softness** | How wide the border between two tones is. 0 is the hard edge of a painted cel. |
| **Shadow Strength** | How far the shadow goes toward the Shadow Color. 0 is no shadow. |
| **Shadow Color** | What a surface's own color is multiplied by in shadow. A cool violet keeps skin alive where a grey would dull it. |
| **Cast Shadows** | The shadows one part throws on another — a chin on the neck, an arm on the body. |
| **Highlights** | The hard-edged highlight on glossy surfaces: eyes, lips, lacquer, metal. Matte surfaces — skin, cloth — have none, whatever the value. |
| **Rim Light** | A light edge along the contour on the lit side. |
| **Shadow Pattern** | How the shadow is drawn: **Solid**, as **Halftone Dots**, or as **Hatching** — pen strokes, crossed where the shadow is deepest. **Pencil** is different in kind: it draws the *whole picture* in pencil strokes, not the shadow alone — see [A pencil drawing](#a-pencil-drawing). |
| **Pattern Size** | The size of the dots or strokes. |
| **Pattern Angle** | The direction of the dots' rows or of the strokes, in degrees. 45 is the usual hand: strokes rising to the right. |

### Lines

| Setting | What it does |
| --- | --- |
| **Draw lines** | Ink lines over the picture. |
| **Width** | The lines' width, in pixels of a picture 1080 pixels high. |
| **Color** | The ink. |
| **Surface Tint** | How far a line takes the color of the surface it outlines, darkened: at 0 every line is the ink color; at 100 skin gets a brown line and a red dress a dark red one. |
| **Outlines** | Lines where one surface stands in front of another, or of the background. Higher values find finer steps; 0 draws none. |
| **Creases** | Lines where a surface folds. Higher values find gentler folds; 0 draws none. |
| **Texture Lines** | Lines where a surface's painted color changes: brows, lips, the border of a tattoo, a garment's print. Higher values find fainter changes; 0 draws none. |
| **Feature Lines** | The lines a pen adds *inside* a figure's contour: the openings of the eyes, the outline of the lips, the folds of an ear and beside the nose, the line under a breast, a nipple's outline, the navel. Higher values find fainter features; 0 draws none. See [Faces and features](#faces-and-features). |
| **Feature Width** | The width of the feature lines, in pixels of a picture 1080 pixels high — set apart from **Width**, so the features can be drawn finer, or heavier, than the contour. |

Weaker edges are drawn thinner than strong ones, as a pen does it. The lines are smoothed in the viewport as well as in a render: an outline follows the edge of the surface it outlines, without stair-steps.

### Eyes

| Setting | What it does |
| --- | --- |
| **Custom iris color** | Off, each character's irises are drawn in the color of their own texture. On, the irises are drawn in **Iris Color** instead. |
| **Iris Color** | The color of the irises while **Custom iris color** is on. The rim of the iris is a darker shade of it; the pupil, the catchlight and the white of the eye stay as they are. |

Choosing another style does not change these two. The setting is the scene's: with several characters in it, all of them take the color. See [Faces and features](#faces-and-features) for how the eyes are drawn.

### Paper and Glow

| Setting | What it does |
| --- | --- |
| **Color Fill** | How much of the colors is kept. At 0 the surfaces are the paper's color and the picture is a **line drawing**; its shadows, if any, are drawn in the lines' ink. |
| **Paper Color** | The paper a drawing is made on. |
| **Paper background** | Makes the background the paper too. Off, it is the viewport's own background. |
| **Glow** | A soft bloom around the brightest areas. (A cartoon picture's own: the [Post Processing tab](rendering.md#the-post-processing-tab)'s bloom is the photoreal pictures'. Its lens effects, color adjustments and film grain do show on a Cartoon render.) |

## Faces and features

A drawn face is not a photographed one with lines round it. From a Cartoon Level of about 30 upward the cartoon renderer draws a figure's features as a drawing has them. Nothing has to be set up: the eyes, lips, lashes and brows are found by the figure's rig and by the names of its materials, and the rest in the shape of the surface itself.

- **Eyes.** The white of the eye is white, right up to the lids — no shadow under the upper lid, no veins. The iris is **one flat color** with a darker rim, the pupil is black and round, and there is one white **catchlight** beside the pupil (it follows **Highlights**: at 0 there is none). The eye's opening is outlined with a feature line. The iris takes the color of its own texture — a dark brown eye stays dark brown — or the one you set under **Eyes** on the Cartoon tab.
- **Lashes.** Lashes made of textured cards are not drawn hair by hair: the upper lid's become **one stroke** in the line color, thick where the lashes are dense, and the sparse lashes under the eye are left out — a drawn lower lid is a line.
- **Brows.** Brows painted in the skin's texture are drawn in by **Bold Features**. Brows that are a mesh of their own are gathered into one shape of a darker shade.
- **Lips and nipples** are outlined where the figure has materials for them (most figures do for the lips); otherwise **Texture Lines** and **Feature Lines** find their painted border, if it is clear enough.
- **Folds.** Where the surface folds inward sharply a line follows the fold's floor: beside the wing of the nose, in an ear, under the lower lip, under a breast, at the navel, between fingers. Even hollows and convex forms — the bridge of a nose, a knuckle — get none: those are the shading's to show.

**Feature Lines** says how faint a feature may be and still be drawn; **Feature Width** how wide its line is. Both follow **Draw lines**.

## A pencil drawing

The **Pencil Drawing** style, and the **Pencil** shadow pattern it is built on, draw the whole picture in graphite. What is light and lit is left as paper; what is in shadow, turned from the light, lying in a hollow or dark by nature — hair, a dark garment — is drawn in strokes, denser the darker it is, all at the **Pattern Angle**.

- **Shadow Strength** and **Shadow Size** say how much graphite the shadows get, and **Tones** and **Edge Softness** how the half tones step toward them. Aim the key light from the side on the Environment tab for more modelling.
- **Pattern Size** is the strokes' size and **Pattern Angle** their direction.
- The style is greyscale. Raise **Saturation** for colored pencils: each surface is then drawn in a pencil of its own hue.
- The lines stay: a pencil drawing has its outlines and feature lines, in the line color.

## How textures are cartooned

A photographed skin under flat cartoon light is still a photograph: pores, veins, blotches, features with soft edges. Blurring it takes the detail away and the edges with it. So the cartoon renderer does not blur a texture — it **redraws** it:

- where colors differ only a little — the grain of skin, a vein, a faint blotch — they become **one flat color**;
- where they differ clearly — an areola, lips, brows, a tattoo, a garment's print — the feature becomes **one solid shape with a sharp border**, even if it faded softly into its surroundings in the photograph. What was inside it is gone with the rest;
- a tone that changes slowly across a large area — skin from chest to belly — stays a gentle gradient, so no false edges appear.

**Color Merge** is the line between "a little" and "clearly". The **Cartoon Level** then says how much of the redrawn texture shows.

The redrawn textures are made in the background, when the Cartoon Shaded mode is first chosen and again whenever a setting they are made with changes — **Color Merge**, **Bold Features**, the **Eyes** group — or a texture does. They come in two passes, and a line under the viewport's control strip says which is running:

- **A preview of every texture first** — *Cartoon maps: preview*. A preview is the same redrawing made small (512 pixels a side), so it is quick and a little soft. While you drag a dial the previews follow it, texture after texture, and the whole figure shows the setting you are at.
- **The finished textures** once the setting has stood still for a moment — *Cartoon maps: 3 of 12*, the largest texture first, a fraction of a second each. Each takes its preview's place as it lands, and the line goes away when the last one has.

A Cartoon render never shows a preview: it makes the finished textures first, also when it is started from another shading mode, and takes that much longer the first time.

## Getting a look

- **A line drawing.** Choose **Ink Drawing**. For more inner lines raise **Creases**, **Texture Lines** and **Feature Lines**; for a heavier hand raise **Width**. Add shading with **Shadow Strength** and a **Shadow Pattern** — that is what the Manga and Pencil Sketch styles are.
- **A pencil drawing.** Choose **Pencil Drawing** — see [A pencil drawing](#a-pencil-drawing).
- **Stronger features.** Raise **Feature Lines** to find more of them and **Feature Width** to draw them heavier; raise **Bold Features** for darker, more drawn-in brows.
- **A cleaner face.** Lower **Feature Lines** and **Creases** until only the eyes, the mouth and the nose are left.
- **Another eye color.** Turn on **Custom iris color** in the **Eyes** group and pick an **Iris Color**. It is also the way to give color to eyes whose own iris is nearly black, or comes out pale.
- **More shadow.** Raise **Shadow Size**, or aim the key light from the side or from above on the Environment tab.
- **A softer, painted picture.** Lower the **Cartoon Level** and raise **Edge Softness**.
- **A flatter, more graphic one.** Raise the **Cartoon Level** to 100 and set **Edge Softness** to 0.
- **Greyscale, or only a little color.** Lower **Saturation**: 0 is a greyscale picture, 20 to 40 a muted one. It works with every style.
- **Cleaner skin.** Raise **Color Merge** until the marks you do not want melt into the skin. If a feature you want — pale lips, a blush — goes with them, lower it again.

## What to know

- **Hair, lashes and brows made of textured cards** are drawn solid, cut along their texture, even where the material makes them half transparent for a photoreal render — a drawing's hair is solid, and it takes lines.
- **Glass** stays clear, and keeps its highlight. So do the clear shells of an eye, but an eye's highlight is the painted catchlight: the one the light would give falls under the upper lid from most sides.
- A photoreal eye often wears more see-through shells — the shadow the lids cast on the eyeball, a wet line along the lower lid, and on older figures a painted window reflection or a cornea card laid over the iris. A drawn eye has none of them, and they are left out of a cartoon. They are known by the words in their material's name (occlusion, tear, tearline, reflection), and only on a model that has an eye, on its head: a prop's see-through material named for a window's reflection, or a garment's tear, stays in the picture.
- **Where the iris is.** On a model with a material for its iris, the iris is exactly what that material draws, the white what the sclera's material draws and the pupil what the pupil's draws — whatever the texture looks like there. On a model whose eyeball is one material, the iris is found in the texture, as the round colored patch in the white; an unusual eye texture may be read wrongly there.
- **Custom iris color** colors every iris in the scene alike. Two characters with different eye colors of your choosing need two renders.
- The eyes, lips, lashes and brows are recognised by the rig's eye bones and by the usual words in a material's name (eye, sclera, iris, pupil, cornea; lips; eyelash; eyebrow). An avatar's "eye white" is read as the white of the eye. A material that only has the word beside something else — an eyelid, an eye socket, eye shadow, glasses, an eye mask, a hook and eye — is not an eye. A model that names its materials otherwise is drawn without these touches — its eyes as any other surface.
- The catchlight sits on the same side of both pupils where the eyes share one texture layout; a model whose two eyes are mirrored in their texture has them mirrored.
- The lines are found in the picture — where depth, direction or painted color changes from one pixel to the next — not built into the models. They need no preparation and work on any model; very fine geometry far from the camera gives fewer lines than it would close up.
- **Gaussian splat scenes** are photographs and are shown as they are — also at a low Saturation.
- A Cartoon render is not made while **VR Mode** is on: the Render window says to leave VR Mode first.
- **Hair and other masked cards** keep their own texture, read a little coarser; only solid surfaces are redrawn.
- A texture is redrawn at up to 2048 pixels a side. Very close to a surface its redrawn borders are a little softer than the texture's own detail would be.
