# The Properties Tab

The **Properties** tab is the first tab of the side panel. It shows the settings of **whatever is selected** — click a figure, an object, a light's marker or a camera's marker in the viewport, or a row of the [Scene panel](scene-panel.md), and the tab changes to that thing:

| Selected | What the tab shows |
| --- | --- |
| Nothing | A short note. |
| A **figure** | Her **Transform**, with her **Scale**, and her **Dimensions**, below. |
| One of her **joints** | The joint's rotation dials — see [The joint's page](#the-joints-page). |
| An **object** — a primitive, an imported model, a [Gaussian splat scene](importing.md#gaussian-splat-scenes-ply-splat-spz) | Its **Transform**, with its **Scale**, and its **Dimensions**, which you can set. |
| A **null** | Its **Transform**. A null has no size, so no Dimensions. |
| A **hair** fitted onto a figure | A note: the hair follows its figure. Its materials are on the Materials tab; how it moves is on the Soft Body Physics tab. |
| A **light** | Its settings — see [Lights](lights.md#the-lights-settings). |
| A **camera** | Its settings — see [Cameras](cameras.md#the-cameras-settings). |

At the top of the tab the selected thing's name and kind stand under the same icon the Scene panel shows for it.

The groups can be folded: click a group's heading to close or open it. The tab remembers which groups you left closed.

## Transform

Where the figure or the object stands and which way it faces. The letter after each name is the axis it moves along or turns about — **X** runs left and right, **Y** up and down, **Z** back and forward:

| Row | What it does |
| --- | --- |
| **Left-Right (X)** | Moves it to the left (positive — a figure's own left, as she was imported) or right, in centimetres. |
| **Up-Down (Y)** | Moves it up or down. The [Ground button](posing.md#the-ground-button) puts it back on the floor. |
| **Back-Forward (Z)** | Moves it forward (positive — the way a figure faces as imported) or back. |
| **Turn (Y)** | Turns it about the vertical, in degrees: 0 faces the way it was imported, positive turns it toward her left. |
| **Tilt (X)** | Tilts it forward (positive, face down) or back, about its own left-right axis. |
| **Roll (Z)** | Rolls it toward her left (positive) or right, about its own front-back axis. |
| **Scale (X)**, **Scale (Y)**, **Scale (Z)** | An object's size along each of its own axes, in percent of the size it was imported at. |
| **Scale** | A figure's size, in percent of the size she was imported at — one value for all three axes, so she keeps her proportions. |
| **Keep Proportions** | An object's: when ticked, a Scale or a size set on one axis scales the object alike on all three, so it keeps its shape. |

The three rotations compose in that order — turn, then tilt, then roll — each about its own axis as it then stands; a figure turns about her hip joint, so a turn alone keeps her feet at their heights. The rows are scrub fields: drag across one, hold `Shift` for fine steps, or click and type (see [Fine control](interface.md#value-fields-and-fine-control)). The small button beside a row puts it back as imported. A drag across a position row covers ten metres; a longer move is typed.

**For a figure** the place and the rotation are part of the pose: each scrub or typed value is one undo step, a pose file and a project carry them, and **Reset Pose** puts her back where she was imported, upright and facing the way she came. A `Ctrl` drag on her hips moves her the same way with the mouse.

**A figure's Scale** makes her larger or smaller as she stands: she grows or shrinks from where her soles are, so her feet stay on the floor and her place — Left-Right and Back-Forward — does not change. Her pose stays as it is, and the hair fitted onto her scales with her. Each change is one undo step; a project carries it, while a pose file does not (a pose loads onto her at whatever size she is), and **Reset Pose** keeps it. Her Dimensions and her Standing Height follow it: at 150 % the base female figure stands 268.7 cm tall. Scale runs from 1 % to 10,000 %.

**For an object** the rows read and set its placement directly, which is not a pose: those edits are not undo steps, a pose file does not carry them, and Reset Pose leaves the object where it is. A project carries them, so moving, turning or scaling an object counts as an unsaved change.

## Dimensions

How big the figure or the object is:

| Row | What it shows |
| --- | --- |
| **Units** | How the sizes are shown: **Metric**, **Imperial** or **PoseStudio Units (PSU)** — below. |
| **Standing Height** | A figure's, right under Units: how tall she stands, soles to crown, whatever her pose — her height as a tape measure reads it. |
| **Height (Y)** | How tall it is, along Y (up). A figure's follows her pose: crouching, she is less tall. |
| **Width (X)** | How wide it is, along X. A figure's is measured across her own left and right, as she is turned. |
| **Length (Z)** | How long it is, along Z. A figure's is measured along the way she faces. |

**An object's sizes can be set**: drag across one or type a new size, and the object is scaled along that axis (or on all three, with Keep Proportions ticked) — its Scale rows show the result. The small button beside a size puts that axis back as imported.

**A figure's sizes are measured**, not set: they are read off her body as she is posed — skin, not bones, so a raised hand counts — and change as she moves. To make her larger or smaller, use her **Scale** in Transform. **Standing Height** stays the same whatever she does: bent double or sitting on the floor, it says how tall she is.

### Units

| Units | Shown as | Notes |
| --- | --- | --- |
| **Metric** | 179.1 cm | Centimetres, to a millimetre; from 10 metres up, metres. |
| **Imperial** | 5' 10.5" | Feet and inches, to a tenth of an inch; under a foot, inches alone. |
| **PoseStudio Units (PSU)** | 1.791 PSU | One PoseStudio unit is one metre (100 centimetres), as in Blender. |

The choice is remembered between sessions, and it changes only how sizes are **shown**: a size can be typed in any of the three, whichever is chosen — `180 cm`, `1.8 m`, `5' 11"`, `5 ft 11 in`, `6 ft`, `71 in`, `1.8 psu` — and a bare number is read in the units shown (after a number of feet, a bare number is inches: `5' 10`). A comma reads as a decimal point. The Transform rows stay in centimetres and degrees.

### How a figure's height is measured

**Standing Height** is the distance from the soles of her feet to the top of her head, with the figure standing as she was imported — her body, measured at her skin. PoseStudio puts every figure on the floor when she is imported, so this is also the top of her head over the floor. For the base female figure it reads **179.1 cm** (5' 10.5"), for the base male figure **180.7 cm**.

A figure's own files sometimes give her as standing a few millimetres taller: a file can author its figure with a small gap between the soles and the floor, which counts toward the height it quotes. PoseStudio measures the body itself.

## The joint's page

Click a joint on a figure — or a bone's row in the [Scene panel](scene-panel.md#a-figures-bones) — and the tab shows **that joint** in place of the figure's own settings. The heading names the joint and the figure it belongs to; with several joints selected (Shift + click) it names the last one clicked and how many more are selected.

- The **Rotation** group holds the joint's three dials, **Bend**, **Side-Side** and **Twist**, on one scale whatever the joint: 0 the rest pose, 100 its limit. See [The joint dials](posing.md#the-joint-dials) for what each does and how several joints turn together.
- **Reset All** returns the three dials to 0 — the joint's rest pose (every selected joint's, with several selected).
- **Figure Properties** selects the figure herself and brings back her own page: her place, her turn, her scale and her size. A click on her row in the Scene panel does the same.
