# Keyboard and Mouse Reference

Every control in one place. "Viewport focus" means you have clicked in the 3D view since you last used another panel; the other shortcuts work whichever panel has focus (a text field you are typing in keeps its own keys).

## Mouse in the viewport

| Gesture | Where | What it does |
| --- | --- | --- |
| Left-drag | on a joint | Full-body IK: the point you grabbed follows the cursor, the body follows anatomically. |
| Left-drag | on a finger or a toe | That digit alone bends toward the cursor; the hand, the foot and the body stay (with or without Ctrl). |
| Left-drag | on empty space, or on an object that is not a figure | Orbit the camera. The view starts to turn once the pointer has moved a few pixels. |
| Ctrl + left-drag | on a limb, the head or the torso | Scoped IK: only the chain the joint belongs to follows — a limb up to the body, the head and neck, the torso down to the pelvis. Nothing else moves; pinned joints below the chain stay where they are pinned. |
| Ctrl + left-drag | on the hips | Moves the whole figure as she is posed: nothing is anchored to the floor, no joint turns. Pinned joints stay where they are pinned. |
| Left-click | on a model | Select it (blue outline); on empty space, deselect. |
| Left-click | on a light's marker | Select the light; the Properties tab shows it. |
| Left-click | on a camera's marker | Select the camera; the Properties tab shows it. |
| Left-drag | on a light's marker | Move the light in the plane facing you. A light aimed at the figure stays aimed at it. |
| Wheel | during a left-drag of a light | Move the light toward or away from the camera. |
| Right-click | on a light's marker | The light's menu: Aim at Subject, Switch Off / Switch On, Delete Light. |
| Left-drag | on the violet marker at an end of a joined pin ([joints pinned together](posing.md#moving-a-pin-point)) | Move that end — its pin point — to another place on the body: it lands in the middle of the part under the pointer. Nothing is posed; the violet line becomes as long as its ends are apart. |
| Wheel | during a left-drag of a joined pin's marker | How deep the pin point sits in the part under the pointer: down, to the skin on your side; up, toward the far side. |
| Right-click | on a joined pin's marker | Its menu: Move Pin Point Back to Joint, Unpin from Each Other. |
| Left-click | on a joint | Select the joint (and make its figure the active one). A click on the face selects the head; a click on the palm or the back of the hand selects the hand. |
| Shift + left-click | on a joint | Add the joint to the selection, or take a selected joint out of it again. |
| Shift + left-drag | on a selected joint | Move all the selected joints together, by the same amount; the body follows as in a plain drag. |
| Left-drag | on empty space, in a flat view | Nothing: the flat views do not turn — middle-drag pans, the wheel zooms. |
| Middle-drag | anywhere | Pan. |
| Wheel | normally | Zoom. |
| Wheel | during a left-drag of a joint | Move the grabbed point toward (scroll down) or away from (scroll up) the camera. |
| Right-click | on a model or joint | The context menu: pin / unpin, pin together, unpin all, reset joint, limb or pose, mirror limb, delete — and Remove Hair on a figure wearing fitted hair, or on the hair. |

## Camera

| Key | Action |
| --- | --- |
| `1` / `Ctrl+1` | Front / Back view |
| `3` / `Ctrl+3` | Right / Left view |
| `7` / `Ctrl+7` | Top / Bottom view |
| `9` | Flip the view: the opposite side |
| `5` | Perspective view, where you left it |
| `Ctrl+5` | Reset the view you are in to its default (the strip's Home button) |
| `.` | Frame the selected model |

The keys work on the number row and on the numeric keypad. With NumLock off, the keypad's `End` / `PageDown` / `Home` / `PageUp` / `Clear` (5) / `Del` stand in for `1` / `3` / `7` / `9` / `5` / `.`. The six flat views are orthographic and do not turn: they are panned and zoomed, and `9` takes one to its opposite view. Every view comes back where you left it; cameras are chosen in the strip's View list (see [Cameras](cameras.md)).

## Posing

| Key | Needs | Action |
| --- | --- | --- |
| `P` | viewport focus, a joint selected | Pin or unpin the selected joint |
| `Shift+P` | viewport focus, two or more joints selected (`Shift` + click) | Pin the selected joints together — to each other, not to the scene; again to release them. With one joint selected: release everything it is pinned to |
| `B` | a joint selected | Bend the joint with the mouse: move to turn it, click to keep |
| `S` | a joint selected | The same for Side-Side |
| `T` | a joint selected | The same for Twist |
| Left click or `Enter` | while `B` / `S` / `T` is on | Keep the result |
| `Esc`, right click, or the same key again | while `B` / `S` / `T` is on | Put the joint back as it was |
| `Esc` | in VR Mode (anywhere in the window) | Leave VR Mode — see [VR Mode](vr.md) |
| `Esc` | otherwise, anywhere in the window | Deselect whatever is selected — the model and its joint, or the light |
| `Delete` or `Backspace` | viewport focus, a model selected | Delete the selected model (a figure goes with the hair fitted onto her; `Ctrl+Z` brings it back) |
| `Delete` or `Backspace` | viewport focus, a fitted hair selected | Take that hair off the figure (an undo step) |
| `Delete` or `Backspace` | viewport focus, a light selected | Delete the selected light (an undo step) |
| `Ctrl+Z` | | Undo |
| `Ctrl+Y` or `Ctrl+Shift+Z` | | Redo |

`B`, `S` and `T` work whichever panel has the keyboard focus (they are the keys of **Edit → Turn Joint with Mouse**); `P` and `Delete` need the viewport to have it. Edit → Reset Selected Joint, Reset Limb, Reset Pose, Mirror Pose and Mirror Limb to Other Side have no keys; they are on the Edit menu and (the per-joint ones, and Reset Pose) on the joint's context menu.

## Application

| Key | Action |
| --- | --- |
| `F1` | Open this manual |
| `Ctrl+N` | File → New — reset the scene to a fresh launch |
| `Ctrl+O` | File → Open — load a `.pss` project |
| `Ctrl+S` | File → Save — save the scene to its `.pss` file (asks for a place first if it has none) |
| `Ctrl+Shift+S` | File → Save As… — save the scene under a new `.pss` name |
| `Ctrl+Q` | Quit |
| `F12` | Render → Render Image — a Cycles render of the scene as it is now, in the Render window on its Cycles tab; in the Render window itself, what its Render button does (nothing while the Performance tab is in front) |

## Scene panel

| Key or gesture | Action |
| --- | --- |
| Click a row | Select the figure, object, light, camera or joint it stands for |
| `Ctrl` + click a row | Add the row to the selection, or take it out |
| `Shift` + click a row | Select every row from the one clicked last to this one (`Ctrl` + `Shift`: add them) |
| `Ctrl+A` | Select every row that is showing |
| Double-click a name, or `F2` | Rename the row |
| Click the eye / the picture | Hide or show it in the viewport / leave it out of or include it in renders — on a selected row, for every selected row |
| Drag a row | Move it, and the other selected rows with it: an object onto a collection or beside another object, a collection before or after another collection |
| `Esc` while dragging | Drop the drag; nothing moves |
| `Delete` | Delete the selected rows (a collection's contents move into the first collection) |
| Right-click | The row's menu: see [The Scene Panel](scene-panel.md#the-right-click-menu) |

## Asset Manager

| Key | Action |
| --- | --- |
| `Enter` in the search field | Search |
| `F2` on a folder of the Favorites | Rename it |
| Double-click an asset | Import it (a model, a figure, a Gaussian splat scene), put it on the selected material (a saved or MaterialX material, a shader preset), put each of its surfaces on its material (a material preset), apply it to the figure (a `.pose` file), open it (a `.pss` project), make it the environment (an `.hdr` or `.exr` panorama), follow it (a script link), or open it with its application |
| Double-click a folder | Open the folder |
| Drag a thumbnail | Reorder (in Favorites and its folders), or drop onto Favorites / a folder of it in the tree |

## Value fields (every tab)

| Gesture | Action |
| --- | --- |
| Drag across a value | Scrub it, in whole steps |
| Shift + drag across a value | Fine control: a tenth of the step, at a tenth of the speed |
| Click a value | Type it; `Enter` or a click anywhere else confirms, `Esc` cancels |

## Environment tab

| Gesture | Action |
| --- | --- |
| Drag across a value | Scrub it |
| Click a value | Type it; `Enter` confirms, `Esc` cancels |
| The small button beside a row | Restore that setting's default |

## Properties tab

| Gesture | Action |
| --- | --- |
| Drag across a value | Scrub the selected thing's setting; `Shift` + drag for fine steps |
| Click a value | Type it; `Enter` confirms, `Esc` cancels. A size can be typed in any units: `180 cm`, `5' 11"`, `1.8 psu` |
| Click a group's heading | Fold or unfold the group |
| Click a Gel or color swatch | Open the color picker; `Cancel` puts the color back |
| `Esc` in a light's **Name** field | Drop what was typed and leave the field (the light stays selected) |
| The small button beside a row | Restore that setting's default |
| **Aim at Subject** | Turn the selected light or camera toward the figure from where it stands |

## Properties tab: a joint's dials

| Gesture | Action |
| --- | --- |
| Drag across a dial | Scrub the selected joint's Bend, Side-Side or Twist, in whole numbers |
| Shift + drag across a dial | The same in tenths |
| Click a dial | Type a value; `Enter` confirms, `Esc` cancels |
| The small button beside a dial | Return that dial to 0, the rest pose |
| **Figure Properties** | Select the joint's figure: her place, turn, scale and size |

## Materials tab

| Gesture | Action |
| --- | --- |
| Click a surface in the viewport | Select the object and the material under the cursor |
| Click a material in the list | Select it alone (see [The material list](materials.md#the-material-list)) |
| Ctrl + click a material in the list | Add it to the selection, or take it out |
| Shift + click a material in the list | Select every row from the one last clicked (alone or with Ctrl) to this one, both included |
| Ctrl + Shift + click a material in the list | Add that run of rows to the selection |
| Drag down the list | Select the rows the pointer passes over |
| Ctrl + A in the list | Select every material of the object |
| Click a material's eye | Hide it or show it again — every selected material, when it is one of them |
| Right-click the list | **Select All**, **Show All**, **Hide Selected**, **Show Only Selected** |
| Drag the grip under the list | Show more or fewer rows |
| Drag across a value | Scrub it (on every selected material at once) |
| Click a value | Type it; `Enter` confirms, `Esc` cancels |
| Click the Base Color swatch | Open the color picker; `Cancel` puts the color back |
| The small button beside a row | Return that value to what the file imported with |
| **+ Add Overlay** | Add an empty overlay over the material's skin, to make into a tattoo, a mark or makeup on its card (see [Overlays](materials.md#overlays-tattoos-marks-and-makeup)) |
| Click a small square on an overlay's card | Choose that row's image — the picture on Base Color, the mask on Opacity, the Metallic map, a Bump, Normal or Displacement image; right-click to remove the image or open its folder |
| Right-click an overlay's name | **Rename…** it (Enter keeps the new name, Esc drops it) |
| **Save** / **Import** (top right) | Save the material the tab shows to your library with its icon / put a saved material (`.psm`), a MaterialX material (`.mtlx`) or a shader preset (`.duf`) on the selected materials, or a material preset's surfaces on their materials |
| **Reset Material** / **Reset All Materials** | Return the selected materials — or every material of the object — each to its imported values and texture maps, as one undo step; overlays and hidden materials stay as they are |

## Materials Library tab

The [Asset Manager](#asset-manager)'s keys and gestures all work here. In addition:

| Gesture | Action |
| --- | --- |
| Double-click a material | Put it on the materials the Materials tab has selected (one undo step) |
| Right-click a material you saved | Rename…, Duplicate, Move To Folder…, Export Package…, Delete (a stock material: Export Package… only) |

## Soft Body Physics tab

| Gesture | Action |
| --- | --- |
| **Enable soft body physics** | The master switch for everything on the tab |
| A group's checkbox | Switch that part on or off: the breasts, the buttocks, the thighs, the contact at folded knees and elbows, the hair |
| Drag across a dial | Change it in steps of 5; `Shift` + drag in single steps; click to type |
| The small button beside a dial | Return it to 100, the calibrated amount |
| **Restore Defaults** | Everything on, every dial at 100 |

## Cartoon tab (Render window)

| Gesture | Action |
| --- | --- |
| The **Style** picker | Set every value of the tab at once, except the Eyes group; reads *Custom* once a value is changed |
| **Render Cartoon**, in the window's footer | Make a Cartoon render with the tab's settings (the footer's Render button, while this tab is in front) |
| Drag across a value | Scrub it; `Shift` + drag for fine steps; click to type |
| Click a color swatch | Open the color picker; `Cancel` changes nothing |
| The small button beside a row | Restore that setting's default |
| **Restore Defaults** | The whole tab back to its defaults |

## Render window

| Key or gesture | Action |
| --- | --- |
| `F12` in the main window | Open the window on its Cycles tab and make a Cycles render of the scene as it is now |
| `F12` in the Render window | What its Render button does: a render, **Render AI** while the AI Enhance tab is in front, a Cartoon render while the Cartoon tab is (nothing while the button is greyed) |
| `Esc` | Stop the render, AI Enhance while it works, or the wait for a Cartoon render's maps; with nothing running, close the window |
| `Ctrl+Enter` in the AI Enhance prompt box | **Render AI** |
| `Ctrl+S` | Save Image… |
| `Ctrl+C` | Copy Image: the picture shown, to the clipboard |
| `Ctrl+Z`, `Ctrl+Shift+Z` / `Ctrl+Y` | Undo and redo in the scene, as in the main window |
| Hold `C` | Compare, as holding the **Compare** button does |
| Mouse wheel over the picture | Zoom in and out, about the pointer |
| Drag the picture | Move it, once zoomed in |
| Double-click the picture | Between the fitted picture and actual size |
| `F` or `0` | Zoom to fit |
| `1` | Actual size |
| `+`, `-` | Zoom in and out in steps |
| Right-click the picture | Copy Image, Save Image…, Zoom to Fit, Actual Size |
| Drag across **Samples** | Change it in steps of 8; `Shift` + drag in single steps; click to type |
| Click a tab at the window's right | Show the Cycles, AI Enhance, Cartoon, Post Processing or Performance tab |

## This manual

| Key | Action |
| --- | --- |
| `Ctrl+F` | Search |
| `Enter` / `F3` | Next match; `Shift+F3` previous |
| `Alt+Left` / `Alt+Right` | Back / Forward |
| `Esc` | Close |
