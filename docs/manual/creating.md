# Creating Objects

The **Create** menu makes things from nothing: simple shapes to build a set with, a studio backdrop, an empty marker, a camera, a light. Nothing is imported and no file is needed.

| Entry | What it makes |
| --- | --- |
| **Null** | An empty object: a place in the scene with nothing to draw. See [The null](#the-null). |
| **Primitive** → | One of ten shapes — see [Primitives](#primitives). |
| **Camera** | A camera where the viewport is looking from — see [Cameras](cameras.md). |
| **Light** → Point Light / Spot Light / Area Light / Sun | A light two metres from the figure, aimed at it — see [Lights](lights.md). |

## Primitives

**Create → Primitive** makes one of these:

| Shape | What you get |
| --- | --- |
| **Cube** | A cube one metre on each side. |
| **Wedge** | A ramp: one metre wide, one deep, rising to one metre at the back. |
| **Sphere (UV)** | A ball one metre across, built from rings and segments like a globe. |
| **Cylinder** | One metre across and one metre high. |
| **Cone** | One metre across at its base and one metre high. |
| **Torus** | A ring one metre across, lying flat. |
| **Capsule** | A cylinder with rounded ends, half a metre across and one metre high. |
| **Plane** | A flat square two metres on each side, lying on the floor. |
| **Cyclorama (1 Wall)** | A studio backdrop: a floor that curves up into a wall behind the scene. |
| **Cyclorama (2 Walls)** | The same with a second wall at the side, for pictures taken at an angle. |

A new primitive is made **at the middle of the scene, standing on the floor**, and is selected — so it is in view and outlined the moment you make it. If a figure stands there, the shape is made around its feet: move it aside with the Properties tab's Transform rows, and size it with its Dimensions.

A primitive is an object like any model you import:

- The Properties tab's **Transform** rows move it, turn it and scale it — along each of its axes, or on all three together with Keep Proportions — and its **Dimensions** set its size in centimetres, inches or PoseStudio units (see [The Properties Tab](properties.md)).
- The **Materials** tab gives it a color, a finish and textures. A primitive starts in a plain mid grey; a cyclorama in a studio's white.
- The [Scene panel](scene-panel.md) lists it under its shape's name — *Cube*, then *Cube 2* — where you can rename it, hide it or leave it out of renders.
- It casts and catches shadows, and is in every render.
- `Delete` removes it.

Making an object is not an undo step: delete it to take it back. The second cube you make is a new cube, not a copy of the first — it starts at the default size and color.

### The cyclorama

A cyclorama is the seamless backdrop of a photo studio: the floor runs back and sweeps up into the wall in one smooth curve, so a picture shows no line where the two meet. Make one and the figure stands **in** it — it is eighteen metres wide, the wall stands three metres behind the middle of the scene and is six metres high.

- Seen from the front, the one-wall cyclorama fills the picture. Seen from well to one side, its end comes into view: turn the cyclorama to face the camera (**Turn** on the Properties tab), scale it up, or use **Cyclorama (2 Walls)**, whose side wall stands four metres to the left as you look from the front and closes that corner.
- Its floor lies a hair above the scene's floor, so the figure's shadow falls on the cyclorama. The **Ground** button sets it back there if you have moved it.
- It does not count when the viewport frames the scene: with nothing selected, **Frame Selected** still frames the figure and the objects around it, not eighteen metres of wall.
- Give it a color on the Materials tab for a colored studio, and light it with the [Lights](lights.md) tab. In the **PBR Shaded** mode only the key light casts shadows on it; the **Rendered** mode and a render show every light's.

A **Plane** is the simplest floor: two metres square, a hair above the scene's floor like the cyclorama's. Scale it up for a larger one.

## The null

A **null** is an object with nothing in it: a named place in the scene. It is drawn as a small violet cross in the viewport — orange while it is selected — and is never in a render.

Click its cross, or its row in the Scene panel, to select it; the Properties tab then moves and turns it like any object. Use one to mark a spot — where a prop will go, where a character should stand — or to keep a place for later.

A null is made at the middle of the scene, on the floor. It has no material, so the Materials tab is empty for it.

## In a project

A [project file](project-files.md) saves every primitive and null — which shape it is, where it stands, its name and its material — and makes them again when the project is opened. Nothing has to be on disk for them.
