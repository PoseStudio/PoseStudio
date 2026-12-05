# Pose Files

A pose is saved as a small plain-text `.pose` file that you can load back onto a figure, keep in your library, or hand to someone else.

## Saving and loading

- **File → Save Pose…** writes the active figure's current pose. The dialog opens in the folder you used last time; `.pose` is added to the name if you leave it off, and if a pose of that name is already in the folder PoseStudio asks before it replaces it. A pose still settling after a drag is landed first, so the file holds the pose you see. The file is replaced in one step: a save that fails — a message names the file — leaves the pose that was there as it was.
- **File → Load Pose…** applies a `.pose` file to the active figure — every joint's rotation, the figure's position, and its pins — as one undoable step: `Ctrl+Z` brings the previous pose back.
- **Double-clicking a `.pose` file in the [Asset Manager](asset-manager.md)** loads it the same way. A pose kept in a library folder is listed there like every asset, if a picture of the same name lies beside it.
- All three need a figure in the scene; with none, PoseStudio says so and does nothing.
- A `.pose` file given on the command line, or dropped onto `PoseStudio.exe` after a figure, is applied to that figure once it has loaded.

A pose file names the figure's bones, so it applies best to the figure it was saved from — or to another figure of the same generation, which names its bones the same way. Loaded onto a figure that names them differently, the joints it cannot find are skipped and stay at rest. Characters imported from FBX, glTF / GLB, VRM and USD files all carry the rig standard's bone names (see [Importing Content](importing.md#characters-from-fbx-gltf-and-usd-files)) and the standard's rotation frames and ranges, so a pose saved on one of them loads on any other, whatever tool rigged them and whichever of those formats it came in; a pose from a native figure does not cross to them, nor theirs to a native figure.

Poses saved by version 0.3.15 or earlier may load a little differently: those versions turned each joint about axes that were slightly off the figure's own, most visibly at the thumbs, the fingers, the forearms and the feet. The rotations in the file are applied about the correct axes now.

## Pins travel with the pose

The joints you pinned when you saved are pinned again when you load. Older files without pin rows load fine — they simply set no pins.

## The file format

The file is text, one row per line, and can be edited by hand:

```
hip 0 12.5 0
lShldrBend -40 0 3.2
rShldrBend -40 0 -3.2
@trans:hip 0 -0.31 0.12
@pin:lHand 0.21 0.95 0.14
@join:lHand|rHand 1 0 0
@join1:lHand|rHand|lForearmTwist 0.004 -0.012 0.09
```

Five kinds of row can appear:

| Row | Meaning |
| --- | --- |
| `bone rx ry rz` | The bone's rotation in degrees, in the figure's own rotation order for that joint. |
| `@trans:bone x y z` | A bone's position offset in metres (full-body IK writes one for the root: a crouch, a walk). |
| `@pin:bone x y z` | A pinned joint and where it is held. |
| `@join:` + two bone names | Two joints [pinned together](posing.md#pinning-joints-together). The two names stand after `@join:` with a vertical bar between them, as in the example above; the three numbers are not used. |
| `@join1:` or `@join2:` + three bone names | A [pin point](posing.md#moving-a-pin-point) that was moved off its joint: `@join1:` for the end of the first joint named, `@join2:` for the second's. After the two joints comes the bone the point now rides on, and the three numbers are the point's offset from that bone's joint, in metres, in that bone's own frame. An end that was never moved has no such row. |

A row is one line: the name, then three numbers. The name is everything before the last three numbers, so a bone name may contain spaces — `Left Hand 0 12.5 0` is a row for the bone *Left Hand* — as the bones a character from an FBX, glTF or USD file keeps under its own names sometimes do. Blank lines are skipped. PoseStudio writes each number with enough digits to load back exactly, so a number in a saved file may read `12.3000002` rather than `12.3`; the two load alike.

Loading starts from the rest pose and applies the rows: a joint the file does not name returns to rest, a row naming a bone the figure does not have is ignored, and the pins in the file — of both kinds — replace the current ones. A file with a damaged row — a missing number, a non-numeric value, a last line cut short — is rejected whole (*Could not read the pose file*, with the file's name) rather than half applied. Rotations are wrapped into ±360° on load and then clamped to each joint's limits.
