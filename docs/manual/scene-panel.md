# The Scene Panel

The **Scene** panel lists everything that is in the scene — every figure, object, Gaussian splat scene, light, camera and null — as a tree. It sits above the side panel's tabs and is always there, whichever tab is in front. Use it to see what the scene holds, to select a thing by its name, to organize the scene into **collections**, and to hide things: in the viewport, in renders, or both.

Drag the divider between the panel and the tabs to make it taller or shorter. Its height is remembered between sessions.

## What the rows are

Every row has an icon that says what it is:

| Row | What it is |
| --- | --- |
| **Collection** | A group you organize the scene in. Open or close it with the arrow in front of its name. |
| **Figure** | A posable character. Its row opens to its bones — see [A figure's bones](#a-figures-bones). |
| **Object** | A model without a skeleton: a prop, an imported mesh, a shape made with **Create → Primitive**. |
| **Null** | An empty object made with **Create → Null**: a place in the scene with nothing to draw. See [Creating Objects](creating.md#the-null). |
| **Splat** | A Gaussian splat scene. |
| **Hair** | A hairstyle fitted onto a figure. It is listed under the figure that wears it. |
| **Light** | A light of the [Lights](lights.md) tab. |
| **Camera** | A camera of the [Camera](cameras.md) tab. The camera the viewport is looking through is shown in bold. |
| **Bone** | A joint of a figure, under the figure's row. |

A new scene has one collection, named *Collection*. Everything you import, create or add is listed in it, at the end: an imported model under the name of its file (a second copy of a file gets a number), a created shape under the name of its kind, a light or a camera under its own name.

## Selecting

Click a row to select what it stands for, exactly as a click in the viewport would:

- a **figure**, an **object**, a **splat** scene or a **hair** is selected and outlined in the viewport, and the Materials tab shows its materials;
- a **null** is selected, and its cross in the viewport turns orange;
- a **light** is selected, and the Lights tab shows it;
- a **camera** is shown on the Camera tab. To look through it, right-click its row and choose **Look Through**;
- a **bone** selects that joint of its figure, ready for the Transform tab's dials and for `B` / `S` / `T`;
- a **collection** selects nothing in the scene.

It works the other way round too: whatever you select in the viewport, or on a tab, is the selected row in the panel. A joint clicked in the viewport is shown among its figure's bones when the figure's row is open.

### Selecting several rows

Several rows can be selected at once, as in a file browser:

| Gesture | What it selects |
| --- | --- |
| Click | That row alone. |
| `Ctrl` + click | Adds the row to the selection, or takes it out. |
| `Shift` + click | Every row from the row you last clicked to this one, as the list shows them. |
| `Ctrl` + `Shift` + click | Adds that run of rows to what is selected. |
| `Ctrl+A` | Every row that is showing. |
| Click on the empty part of the list | Nothing. |

With several rows selected:

- a click on the **eye** or the **picture** of one of them switches all of them, in one undo step (a click on the switch of a row that is not selected switches that row alone);
- **dragging** one of them takes the others along, in the order they are listed — objects with objects, collections with collections;
- `Delete`, and the right-click menu's entries, go for all of them.

The scene itself still has one selected thing: the row you clicked last. It is the one outlined in the viewport and shown on the tabs. The exception is **bones**: several bone rows of one figure are that figure's joint group, exactly as if you had Shift-clicked the joints in the viewport — the Transform tab's dials turn them together, and joints you Shift-click in the viewport are selected rows here. (Finger and toe joints are posed alone and join no group.)

Selecting something in the viewport or on a tab replaces the panel's selection with that one row. Closing a row lets go of the selected rows inside it.

## Collections

Collections are groups for the scene: a collection for the characters, one for the lights, one for the set. They all stand side by side at the top of the tree — a collection holds objects, never another collection.

- **New Collection** (the button at the panel's top right, or the right-click menu) adds a collection after the last one, whatever is selected.
- **Rename** it by double-clicking its name, by pressing `F2`, or from the right-click menu. Figures, objects, hair, lights and cameras are renamed the same way. (A light's and a camera's name is the one its tab and the View list show.)
- **Delete Collection** removes the collection and keeps what was in it: its contents move into the first collection. The first collection cannot be deleted and always stays first, so there is always a place for new things.

## Arranging the tree

Drag a row to move it: press on its name, move, and let go where it should land. A line or a frame shows where that is, and `Esc` drops the drag.

- An **object** — a figure, a model, a light, a camera, a null — dropped **on a collection** goes into that collection, at the end. This is how to fill a new, empty collection. Dropped on the upper or lower half of **another object's row** it goes before or after that object.
- A **collection** is dragged among the collections: drop it on the upper or lower half of another collection's row to put it before or after that one. It takes everything in it along. It cannot be put before the first collection, or into another collection.
- Hair stays with its figure, and bones cannot be moved.

The list at the panel's top chooses how each collection's rows are listed:

| Order | What it does |
| --- | --- |
| **Manual Order** | The order you gave them by dragging. |
| **By Name** | Alphabetically. |
| **By Kind** | Figures, then objects, nulls, splat scenes, lights and cameras, each kind by name. |

*By Name* and *By Kind* are ways of looking at the tree: they do not change the order you arranged, which is there again in *Manual Order*. The collections themselves always stand in the order you gave them. In a sorted list a row can still be dragged into another collection.

## Hiding things

Every object and every collection has two switches at the right of its row:

| Switch | What it does |
| --- | --- |
| The **eye** | Shows or hides it in the viewport. A hidden figure or object is not drawn, casts no shadow and cannot be clicked. A hidden light does not light the viewport and has no marker; a hidden camera has no marker. |
| The **picture** | Includes it in renders, or leaves it out. An object left out is in no Cycles or Cartoon render; a light left out lights none. |

The two are separate. Hide a figure in the viewport to work on what is behind it, and it is still in the render; leave a stand-in object out of renders, and it is still there to pose against. The right-click menu has the same switches as **Hide in Viewport** / **Show in Viewport** and **Leave Out of Renders** / **Include in Renders**.

A collection's switches go for everything in it. What is hidden by its collection keeps its own switches as they were — its row is dimmed — so showing the collection again brings everything back as you had it. A hair is hidden with its figure.

A camera has an eye and no picture: a camera is never part of a render, and a render made through a camera you have hidden is made all the same.

The **Rendered** shading mode is a view of the viewport: it shows what the eye shows. The Render window's renders follow the picture.

## A figure's bones

Open a figure's row to see its skeleton as a tree — the hips, and under them the spine, the legs, the arms, each joint under the one it hangs from. Click a bone to select that joint. It is the same selection a click on the figure makes, so the joint is highlighted in the viewport and the Transform tab shows its dials. This is the way to reach a joint that is hard to click: a toe, a finger joint, a bone hidden behind another part. `Ctrl` + click or `Shift` + click more bones of the same figure to select several joints together, as Shift-clicking them in the viewport does. To see the whole skeleton at once, right-click the figure's row and choose **Expand All**.

A row of the face rig selects the head, and a row of the hand's or the foot's own small bones selects the hand or the foot, as a click on them does.

Bones are listed for finding and selecting joints. They have no switches, and they cannot be renamed or moved.

## The right-click menu

| Entry | What it does |
| --- | --- |
| **Look Through** | (A camera.) Switches the viewport to that camera. |
| **Rename** | Edits the row's name. |
| **Hide in Viewport** / **Show in Viewport** | The row's eye. |
| **Leave Out of Renders** / **Include in Renders** | The row's picture. |
| **New Collection** | Adds a collection, after the last one. |
| **Delete** | Removes the object, light or camera from the scene, as the `Delete` key in the viewport does. Deleting a model cannot be undone. |
| **Delete Collection** | Removes the collection; its contents move into the first collection. |
| **Expand All** / **Collapse All** | Opens or closes the row you right-clicked and everything under it, all the way down: a collection with its figures and their bones, a figure with its whole skeleton, a bone with the joints below it. Nothing else in the list changes. Right-click the empty part of the list to open or close everything. |

When the row you right-click is one of several selected rows, the menu's entries go for all of them.

With the panel focused, `Delete` deletes the selected rows and `F2` renames the one clicked last.

## Undo and projects

Adding, renaming, moving and deleting a collection, moving a row, and every switch are undo steps (`Ctrl+Z`), in the same history as everything else.

A [project file](project-files.md) saves the collections, where everything is filed, the names you gave, and both switches of every row. A project from an earlier version opens with everything in one collection, shown and in renders.

## Good to know

- Hiding a hairstyle does not take its shade off the figure's scalp: the shade is baked when the hair is fitted.
- The **Ground** button and **Frame Selected** still count an object that is hidden.
- Expand All on a collection that holds figures opens every bone of every one of them: hundreds of rows. Collapse All on the same row closes them again.
- `Shift` + arrow keys extend the selection row by row, as in any list.
