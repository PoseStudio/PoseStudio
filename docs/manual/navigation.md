# Navigating the Viewport

The viewport looks at the scene through one of its **views**: the Perspective view, six flat views (front, back, left, right, top, bottom), and every [camera](cameras.md) you have added. Each looks at a target point. The middle button pans and the wheel zooms. In the Perspective view and through a camera, the left button turns the view around that point when the press lands on empty space or on an object that is not a figure (the flat views do not turn); a left press on a figure poses her instead (see [Posing](posing.md)), and one on a light's marker moves the light (see [Lights](lights.md#lights-in-the-viewport)).

## Mouse

| Gesture | What it does |
| --- | --- |
| **Left-drag** on empty space, or on an object that is not a figure | In the Perspective view and through a camera: orbits, as if you were grabbing the scene — drag right and it turns right; drag down and it tips toward you, so you look from higher up; drag up and you look from lower down. In a flat view: nothing — the flat views do not turn (see [The flat views](#the-flat-views)). |
| **Middle-drag** | Pans: the view slides with the mouse. |
| **Mouse wheel** | Zooms in and out (dollies toward and away from the target). |
| **Left-click** (the pointer stays within a few pixels) | Selects the model under the cursor, or clears the selection on empty space. See [Selecting objects](#selecting-objects). |
| **Right-click** on a model or joint | Opens the context menu (Delete, Reset Pose on a figure, and the joint tools). |

A left-drag that starts on a **figure** does not orbit — it poses the part you pressed on. If you want to orbit around a figure, start the drag beside it; a click on the figure that never moves selects it, and the joint under the pointer.

The view starts to turn once the pointer has moved a few pixels from where you pressed, and then catches up with the whole movement. A click made with a slightly unsteady hand therefore turns nothing.

## The camera views

The views are on the View menu, on the keyboard, and in the strip's **View list** (the view picker), which always names the view you are in: *Perspective View*, the six flat views, and under them every [camera](cameras.md) in the scene. The keys follow the convention most 3D applications use on the numeric keypad, and they also work on the number row.

| View | Key | Notes |
| --- | --- | --- |
| Front View | `1` | Looks from the front — the side a freshly imported figure faces. |
| Back View | `Ctrl+1` | |
| Right View | `3` | Looks from the right as you face the figure from the front, so it shows her left side — as in every 3D application. |
| Left View | `Ctrl+3` | |
| Top View | `7` | From above, the figure's front at the bottom of the screen. |
| Bottom View | `Ctrl+7` | From below, mirrored so the front is still at the bottom. |
| Perspective View | `5` | The free view you orbit in — where you left it. |
| Flip View | `9` | The opposite side: Front becomes Back, Left becomes Right and Top becomes Bottom (looking at the same spot, as closely); the Perspective view and a camera turn half way round. |
| Reset View | `Ctrl+5` | Puts the view you are in back at its default — the same as the strip's **Home** button. |
| Frame Selected | `.` (period) | Re-aims at the selected model and zooms so it fills the view. With nothing selected, frames everything. |

The keys work whichever panel has focus, except while you are typing in a text field. With NumLock off, the keypad's `End`, `PageDown`, `Home`, `PageUp`, `Clear` and `Del` keys stand in for `1`, `3`, `7`, `9`, `5` and `.`.

**Every view remembers where you left it.** Turn, pan and zoom the Perspective view, switch to the Front view to check a pose, press `5` — and the Perspective view is exactly where it was. The same goes for each flat view: zoom the Front view in on a hand, look from the side, come back to the Front view, and it is still on the hand. Each view keeps its own place until you reset it, start a new scene or open a project (a project saves them all).

**The Home button resets the view you are in** — and only that one. In the Perspective view it is the default three-quarter look at the scene; in a flat view the whole figure, square and upright; through a camera, see [Looking through a camera](cameras.md#looking-through-a-camera). The other views keep their places.

### The flat views

The six flat views are **orthographic**: a true elevation or plan drawing with no perspective, so proportions can be compared and a side view shows the floor as a single line. They always look straight along their axis, and are only panned and zoomed:

- **Middle-drag** slides the drawing, and the **wheel** zooms it.
- **Left-drag** on empty space does nothing — a flat view does not turn. (A click still selects what it lands on, or clears the selection.)

A flat view keeps its zoom and its place until **Home** puts it back at the whole figure. To look from another angle, choose another view: **Flip View** (`9`) goes to the opposite flat view — Front and Back, Left and Right, Top and Bottom — at the same spot and zoom, and the Perspective view (`5`) turns freely.

Zooming in an axis view is a closer look, not a step into the scene: however far you zoom, the picture keeps everything within about two and a half metres in front of the point you are looking at — an arm in front of the torso in a side view stays whole, a face in a front close-up is not cut open — and a click picks what you see. Surfaces are lit and reflect as seen from the view's own direction, the same across the whole picture, and pin and light markers keep one size on screen. (A Top View zoomed in therefore still shows what is above the point you look at.)

## Selecting objects

A **click** (press and release without dragging) selects the model under the cursor and outlines it in blue; a click on empty space — or `Esc` — clears the selection. The click takes **what is under the cursor**: a figure's or a prop's surface, or a Gaussian splat scene wherever its splats cover that spot — so with two objects close together, or one in front of the other, the one you see under the cursor is the one selected. Where the cursor is on nothing at all, the nearest object whose extent it falls within is taken, so a click just beside a lone model still selects it. Once the view has begun to turn the gesture is an orbit, and an orbit never changes the selection — not even one that ends where it began.

The selection matters for:

- **Frame Selected** (`.`).
- **Delete** — `Delete` or `Backspace` while the viewport has focus, **Edit → Delete Selected Object**, or the context menu's *Delete*. Deleting a model cannot be undone; its own steps leave the undo history with it, and the rest of the history stays.
- **Posing** — clicking a joint selects that joint and makes its figure the active one; clearing the selection also drops the joint selection.

A **light** is selected by a click on its marker, and a light and a model are never selected together: `Delete` then removes the light, and `Esc` or a click on empty space deselects it. See [Lights](lights.md#lights-in-the-viewport).

An imported object arrives unselected; the selection stays as it was. To give the viewport keyboard focus (for `Delete` and `P`), click in it once.

## The floor and the grid

The floor is an infinite grid at height zero; its lines fade with distance and a soft shadow of the figure falls on it in the PBR shading mode. Figures import standing on it, and the [Ground button](posing.md#the-ground-button) puts a posed figure back on it. In the orthographic side views the floor appears as a single line.
