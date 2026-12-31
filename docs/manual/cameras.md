# Cameras

The viewport's own views — Perspective and the six flat views — are for working: you turn, pan and zoom them every few seconds. A **camera** is for the picture: it stands somewhere in the scene, has a lens and settings like a real one, keeps its place while you work in the other views, and is there again tomorrow. Add one for each picture you want of a scene — a full-length shot, a portrait, a view from above — and switch between them in the View list.

Cameras are part of the scene like the pose and the lights are: every change is an undo step (`Ctrl+Z`), and a [project file](project-files.md) saves them all, together with which one you were looking through.

## Adding a camera

Choose **Create → Camera**. The new camera is called *Camera 1* (then *Camera 2*, *Camera 3*, … — the first number that is free), stands **where you are looking from** and frames what you see: it is a 50 mm lens, so from a wider view it steps back just far enough to show the same picture. The viewport looks through it at once, and it is selected: the [Properties](properties.md) tab shows its settings.

Added while you are already looking through a camera, the new one is a copy of that camera — a quick way to keep a framing you like and try another from it.

## Looking through a camera

Every camera is an entry of the viewport's **View list** (the view picker on the strip), under the fixed views. Choose one and the viewport looks through it; choose *Perspective View* or a flat view to leave it. In the [Scene panel](scene-panel.md), right-click a camera's row and choose **Look Through**.

While you look through a camera, **navigating moves the camera**: orbit, pan and zoom as in the Perspective view, and the camera goes where the view goes. It turns about the point it is focused on — its Focus Distance — so orbiting goes round what is sharp, and zooming toward it keeps it in focus. A stretch of navigating is one undo step: `Ctrl+Z` puts the camera back where it stood before you began.

The strip's **Home** button, in a camera view, puts the camera back at the default three-quarter look at the scene, level, keeping its lens and every other setting (an undo step). `9` (Flip View) carries it half way round the point it looks at.

A camera you are *not* looking through is drawn in the viewport as a small wire camera with its field of view, in every shading mode and never in a render; **click it to select that camera** — its settings appear on the Properties tab — and the selected one is drawn brighter, with its line of sight out to the point it is focused on. A camera whose [headlamp](#headlamp) is on wears a **light bulb** over it: yellow, with rays, while the headlamp would light the scene through that camera; grey while it would not (Automatic, with the scene lit by its own lights). The selected camera, with **Depth of field** on, draws its depth of field: its field of view out to the far limit of what is sharp, the near and far limits as frames, and the focus distance as a frame crossed in thirds (see [Focus & Depth of Field](#focus--depth-of-field)). A click on a marker selects and moves nothing — to move a camera, look through it, or use its Transform rows.

## The camera's settings

A camera's settings are on the side panel's [Properties](properties.md) tab, which shows them **while that camera is selected**: click its marker in the viewport or its row in the [Scene panel](scene-panel.md), or add one. Delete the selected camera with `Delete`, or from its row's menu in the Scene panel (looking through it, the viewport returns to the Perspective view). The heading at the top of the tab names it, and says *looked through* while the viewport looks through it.

Every value is a scrub field: drag across it, hold **Shift** for fine steps, or click and type (see [Fine control](interface.md#value-fields-and-fine-control)). The small button beside a row returns that setting to its default, and **Reset All**, at the bottom of the tab, returns every setting of the camera to the default in one undo step — its lens, focus and depth of field, exposure, white balance and headlamp. Where it stands and where it looks, its name and Keep Aimed stay. Rename a camera in the Scene panel (double-click its row, or `F2`).

The groups run in the order you set a camera up: where it stands, its body and lens, focus, exposure and color.

### Transform

| Setting | What it does |
| --- | --- |
| **Left-Right (X)**, **Up-Down (Y)**, **Back-Forward (Z)** | Where the camera stands, in centimetres: to the figure's left (positive) or right, how high over the floor, and in front of the figure (positive — the way an unturned figure faces) or behind. |
| **Turn (Y)** | Where it looks, about the vertical, in degrees: 0 looks toward the back of the scene — at a figure from her front — and positive turns it counter-clockwise seen from above. |
| **Tilt (X)** | Where it looks, below the horizon: 0 is level, positive looks down. |
| **Roll (Z)** | The camera turned about its own line of sight: a tilted horizon. |
| **Aim at Subject** | Turns the camera to look at the subject from where it stands, and focuses on it. |
| **Keep Aimed** | On, the camera keeps looking at what Aim at Subject aimed it at, and keeps it in focus — while you move the camera, by its Transform rows or by navigating through it, and while the figure or the joint moves. Turned on, it aims at once. Turn, Tilt and Focus Distance are the aim's while it is on, and are greyed. |

The *subject* is the **joint selected** on the figure you are posing — the head for a portrait, a hand for a close-up — or with no joint selected that figure itself; with several figures, the one whose joint you clicked last; in a scene without a figure, everything in the scene. Keep Aimed follows that joint or figure, wherever the pose takes it; aim again to change what it follows. To place a camera by eye, look through it and navigate.

### Camera Body & Lens

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Sensor Format** | | Full Frame (36 mm) | The camera's sensor, by name: Full Frame, Medium Format, Super 35, APS-C, Micro Four Thirds, 1-inch, Phone. A smaller sensor behind the same lens sees less — the crop of a smaller camera. Reads *Custom* for any other width. |
| **Sensor Width (mm)** | 2 – 120 | 36 | The sensor's longer side, for a sensor the list does not have. |
| **Projection Type** | | Perspective | How the lens draws: **Perspective**, **Orthographic** or **Fisheye** (below). |
| **Focal Length (mm)** | 4 – 1200 | 50 | The lens. A short lens (24, 35) sees wide and stretches depth — big hands, a small background; a long one (85, 135) sees narrow and flattens it — the portrait look. |
| **Field of View (°)** | | 39.6 | How wide the camera sees across the picture's longer side. It is the focal length said the other way: change either and the other follows. |
| **Lens Shift X (%)**, **Lens Shift Y (%)** | −100 – 100 | 0 | A shift lens: the picture moved sideways or up by that share of its width or height, with its perspective unchanged. Lens Shift Y is the architect's rise — it takes in a tall subject, or a standing figure from a low camera, without tilting the camera and letting the verticals lean. Not for a fisheye. |
| **Clip Start (m)**, **Clip End (m)** | | 0.05, 1000 | Nothing nearer to the camera than the start, or further than the end, is drawn. Raise the start to look through a wall the camera stands behind. |

The field of view is the picture's **longer side's**, as on a camera turned on its side: the same lens frames the same subject in a landscape and in a portrait picture.

The three projection types:

- **Perspective** is an ordinary lens: what is further away is smaller, and straight lines stay straight.
- **Orthographic** has no perspective at all: things keep their size whatever their distance, as in a technical drawing. How much the picture takes in is set by the lens *and the focus distance* — it is as wide as the perspective lens would see at that distance — so zooming through such a camera, which changes its focus distance, changes the picture's scale. Depth of field and lens shift work as on the perspective lens.
- **Fisheye** is a very wide lens that bends straight lines. Give it a short focal length: on a full-frame sensor 16 mm reaches the picture's sides, and 8 mm draws the scene as a circle in the middle of a black frame. The fisheye is drawn by bending a wide picture of the scene, the same way in the viewport and in a render: it shows at most about 140 degrees of the scene, so a shorter lens than about 12 mm makes the circle smaller rather than the view wider.

### Focus & Depth of Field

With **Depth of field** on, only what stands at the focus distance is sharp, and the rest blurs the further it is from there — the look of a real lens. It is drawn by the render engine: in a Cycles [render](rendering.md) and in the viewport's [Rendered](shading.md#the-rendered-mode) mode. The other shading modes and a Cartoon render stay sharp throughout, so you can keep posing.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Aperture (F-Stop)** | 0.5 – 64 | 2.8 | The aperture. 1.4 and 2 are wide open: a thin slice in focus, a soft background. 8 and 11 keep most of a figure sharp. A longer lens blurs more at the same f-stop, and so does a nearer subject. It also sets the exposure in the Manual mode (below). |
| **Focus Distance (m)** | 0.05 – 1000 | | How far from the camera the sharp plane lies. It is also the point the camera turns about when you orbit through it. |
| **Focus on Subject** | | | Sets the focus distance to the subject's distance from the camera (the joint selected, as for Aim at Subject). |
| **Aperture Blades** | 0, 3 – 16 | 0 | The aperture's blades, which shape the blurred highlights: 0 is a round opening, 5 to 9 the polygons of a real lens. |
| **Aperture Rotation (°)** | −180 – 180 | 0 | Turns that polygon. |
| **Aperture Curvature** | 0 – 100 | 0 | How curved the blades' edges are: 0 is a polygon with straight sides, 100 a round opening. A render draws the highlights as the polygon up to 50 and as round from there. |
| **Bokeh Ratio** | 1 – 2 | 1 | The blur's shape — the anamorphic ratio: 1 is round, 2 the upright ovals of an anamorphic cinema lens. |

To set up a portrait: a lens of 85 mm, select the head and **Aim at Subject**, depth of field on, an aperture of 2 to 2.8 — then switch the viewport to **Rendered** to see it.

**What is in focus, drawn in the viewport.** With Depth of field on, the selected camera draws what its settings keep sharp, so you can set it up without rendering: the focus distance as a frame crossed in thirds, the **near and far limits** of what is sharp as frames in front of and behind it, and the edges of its field of view between them. The limits are those of a real lens of that focal length, aperture and sensor (a circle of confusion of 0.03 mm on a full-frame sensor, in proportion on others): open the aperture and the frames close in on the focus; focus far enough away and the far limit reaches infinity, where the edges run on dotted. Look at the camera from another view — the Perspective view, a flat view from the side — to see them.

### Exposure

The scene's brightness is the [Environment tab](environment.md)'s **Exposure**, and it is the same for every view. A camera adds its own on top, for as long as the viewport — and so a render — looks through it.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Exposure Mode** | | Automatic | Who sets how bright the picture is: **Manual**, **Automatic** or **Aperture Priority** (below). |
| **Shutter Speed (1/s)** | 0.1 – 16000 | 125 | The shutter speed, as one over this many seconds: 125 is 1/125 s. Yours to set in the Manual mode, where a faster shutter lets in less light; in the other modes the row shows the speed the camera takes. |
| **ISO** | 25 – 409600 | 100 | The sensor's sensitivity. In the Manual mode twice the ISO is twice as bright; in Aperture Priority it shortens the shutter time instead. |
| **Exposure Compensation** | −10 – 10 | 0 | Brighter or darker than the mode gives, in stops: +1 is twice as bright, −1 half. It applies in every mode. |

- **Automatic**: the camera exposes for the scene whatever its settings — the picture is as bright as the Environment tab makes it, and the aperture only shapes the depth of field.
- **Manual**: the **Aperture**, the **Shutter Speed** and the **ISO** set the brightness, as on a camera in manual mode: a stop less light, half the brightness. It is measured from f/2.8 at 1/125 s and ISO 100 — at those settings the picture is exactly as bright as the Environment tab makes it, so switching to Manual changes nothing until you move one of the three.
- **Aperture Priority**: you choose the aperture and the ISO, and the camera picks the shutter speed that keeps the picture as bright; the Shutter Speed row shows it.

The line under the rows says where the camera stands — *1.00 stops darker than the Environment tab's Exposure*, for instance. The shutter speed sets brightness only: PoseStudio's pictures are stills, and nothing in them blurs with motion.

### White Balance & Color

The white balance is the light the camera takes for white. The scene's light is neutral at **5500 K**, daylight: a camera set there changes no color.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **White Balance Preset** | | Daylight (Default) | Candlelight (1900 K), Tungsten (3200 K), Fluorescent (4000 K), Daylight (5500 K), Flash (6000 K), Cloudy (6500 K), Shade (7500 K). Choosing one sets the Temperature and puts the Tint back at 0. Reads *Custom* for any other temperature. |
| **Temperature (K)** | 1700 – 15000 | 5500 | The color temperature of the light the camera takes for white. Lower turns the picture blue, higher warm. |
| **Tint** | −100 – 100 | 0 | Between green (negative) and magenta (positive). |

A preset for warmer light than the scene's — Tungsten, Candlelight — turns the picture cooler, and one for cooler light — Cloudy, Shade — warmer, exactly as a camera set for the wrong light does. That is also how to use it: a cool, blue night look is a low temperature; a warm evening a high one. The picture keeps its brightness.

### Headlamp

A camera can carry its own light, a **headlamp**: a light that shines from the camera along its line of sight, so whatever the camera sees is lit from the front. It is a distant light, like the sun, so it lights the scene evenly from front to back. It lights the scene only while the viewport looks through that camera, and in renders made through it. The viewport's own views (Perspective and the six flat views) have no headlamp.

| Setting | Range | Default | What it does |
| --- | --- | --- | --- |
| **Mode** | Automatic, On, Off | Off | **Off** never lights the scene — a new camera's headlamp is off. **On** always lights it. **Automatic** lights the scene only when it has no light of its own: the Environment tab's key light at 0 and no [light object](lights.md) switched on. A scene with its own lighting is left as it is. |
| **Temperature (K)** | 1700 – 15000 | 5500 | The color of its light in kelvin, as for a [light](lights.md): 5500 is white, lower warmer, higher cooler. |
| **Gel** | | White | A colored filter over it, as over a light. The arrow puts it back to white. |
| **Intensity** | 0 – 20 | 1.00 | How strongly it lights, in the key light's units (the key light's default is 1.25). At 0 it is off. |
| **Specular Contribution** | 0.00 – 1.00 | 1.00 | How much of the headlamp shows as highlights. At 0 it lights the surfaces and leaves no highlight, so glossy and wet surfaces do not flare toward the camera. |
| **Cast Shadows (%)** | 0 – 100 | 100 | How dark its shadows are in a render: 100 % casts full shadows, 0 % none. The viewport draws no shadows from the headlamp. |
| **NPR / Cel-Shade Mode** | on or off | off | In **Cartoon Shaded** and a Cartoon render, the cartoon's tones are cut by the headlamp's direction instead of the key light's: the side the camera sees is lit, the tones fall off toward the outline, and the key light's cast shadows are left out. It changes nothing in the other shading modes. |

With the Mode at Off the rows are greyed. The line under the rows says whether the headlamp lights the scene now and why not when it does not.

Because the headlamp lights from where you look, a turntable or a camera move keeps its subject lit, and with the Mode at **Automatic** a scene with no light of its own is never black through the camera. For a frontal fill under the scene's own light, set the Mode to **On** and lower the Intensity. The camera's marker wears a light bulb while its headlamp is on. In NPR / Cel-Shade Mode the cartoon's tones take their direction from the headlamp, not its color or its Intensity: they are cut from the surface's own colors, as the key light's tones are.

### Lens effects, bloom and film grain

Lens distortion, chromatic aberration, the vignette, lens softness and lens flare are not a camera's own settings. Together with bloom and film grain they are the picture's **post processing**: one set for the scene, on the Render window's [Post Processing tab](rendering.md#the-post-processing-tab), part of every render through every camera and every view — and not shown in the viewport.

A camera's white balance is part of its picture **everywhere**: in every shading mode of the viewport, in a Cycles render, in a Cartoon render, and in the Rendered mode. Under a fisheye, clicks and drags in the viewport still land on what you see under the pointer.

## Cameras and rendering

A render is always **the viewport's view** (see [Rendering](rendering.md#size-and-framing)): look through a camera, press `F12`, and the picture is that camera's — its framing, its projection and lens, its depth of field, its exposure, its white balance and its headlamp, with the scene's [post processing](rendering.md#the-post-processing-tab) over it. A Cartoon render takes all of it except the depth of field, which is the Cycles renderer's.

Because a camera's field of view belongs to the picture's longer side, a render at another shape than the viewport's keeps the lens: a portrait-shaped render through a camera set up in a wide viewport shows the same reach top to bottom that the viewport showed side to side. For an exact preview of a render's framing, render at **Viewport Size**, or shape the window like the picture.

In a **transparent** render the white balance and the vignette change the figure's colors and never her outline, and the surround of a fisheye's circle is empty rather than black.

With [AI Enhance](rendering.md#ai-enhance), the pass works on the picture as the camera made it, post processing included. Under a lens that bends the picture (Lens Distortion or a fisheye) the close-ups of the hands, the feet and the face are left out.

## What a camera does not do yet

- Motion blur is not simulated: the shutter speed sets brightness alone.
- Depth of field is not drawn in the rasterized shading modes (PBR Shaded and the others) or in a Cartoon render — only in Rendered and in a Cycles render.
- A fisheye shows at most about 140 degrees of the scene.
- Aperture Curvature is all or nothing in a render: a polygon below 50, round from there.
- A camera's white balance and fisheye are not shown in VR Mode, and a headlamp does not light the scene there.
- A headlamp casts no shadow in the viewport (it does in a render and in the Rendered mode).
- A camera's marker cannot be clicked or dragged in the viewport.
