# The Scene Panel

The **Scene** panel lists everything that is in the scene — every figure, object, Gaussian splat scene, light, camera and null — as a tree. It sits above the side panel's tabs and is always there, whichever tab is in front. Use it to see what the scene holds, to select a thing by its name, to organize the scene into **collections**, to hide things — in the viewport, in renders, or both — and to keep things from being selected by a stray click.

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
- a **light** is selected, and the [Properties](properties.md) tab shows its settings;
- a **camera** is selected, and the Properties tab shows its settings. To look through it, right-click its row and choose **Look Through**;
- a **bone** selects that joint of its figure — exactly the bone of the row, also where a click in the viewport would take another (see [A figure's bones](#a-figures-bones)) — its dials on the Properties tab, ready for `B` / `S` / `T`;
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

- a click on the **eye**, the **arrow** or the **picture** of one of them switches all of them, in one undo step (a click on the switch of a row that is not selected switches that row alone);
- **dragging** one of them takes the others along, in the order they are listed — objects with objects, collections with collections;
- `Delete`, and the right-click menu's entries, go for all of them.

The scene itself still has one selected thing: the row you clicked last. It is the one outlined in the viewport and shown on the tabs. The exception is **bones**: several bone rows of one figure are that figure's joint group, exactly as if you had Shift-clicked the joints in the viewport — the joint dials turn them together, and joints you Shift-click in the viewport are selected rows here. (Finger and toe joints are posed alone and join no group.)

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

Every object and every collection has three switches at the right of its row: the eye, the arrow and the picture. Two of them hide things:

| Switch | What it does |
| --- | --- |
| The **eye** | Shows or hides it in the viewport. A hidden figure or object is not drawn, casts no shadow and cannot be clicked. A hidden light does not light the viewport and has no marker; a hidden camera has no marker. |
| The **picture** | Includes it in renders, or leaves it out. An object left out is in no Cycles or Cartoon render; a light left out lights none. |

The two are separate. Hide a figure in the viewport to work on what is behind it, and it is still in the render; leave a stand-in object out of renders, and it is still there to pose against. The right-click menu has the same switches as **Hide in Viewport** / **Show in Viewport** and **Leave Out of Renders** / **Include in Renders**. (The arrow, between them, is [Keeping things from being selected](#keeping-things-from-being-selected).)

A collection's switches go for everything in it. What is hidden by its collection keeps its own switches as they were — its row is dimmed — so showing the collection again brings everything back as you had it. A hair is hidden with its figure.

A camera has an eye and no picture: a camera is never part of a render, and a render made through a camera you have hidden is made all the same.

The **Rendered** shading mode is a view of the viewport: it shows what the eye shows. The Render window's renders follow the picture.

## Keeping things from being selected

The **arrow**, between the eye and the picture, says whether a click in the viewport may select the row's object. Click it and the arrow is struck out: the object is drawn and rendered as before, but the pointer passes over it. A click there selects what is behind it, or nothing; none of its joints is taken or lit under the pointer; a light's or a camera's marker cannot be clicked or dragged.

Use it for whatever you keep clicking by accident: a set or a cyclorama behind the figure, a second figure you have finished posing, a light whose marker sits in front of her face.

- The object can still be selected **by its row**, and everything then works as usual: its tabs, its dials, `Delete`. Only the viewport's clicks pass over it.
- A collection's arrow goes for everything in it, each object keeping its own, as with the eye. A hair follows its figure.
- A camera has an arrow too (its marker).
- The right-click menu has it as **Make Unselectable in Viewport** / **Make Selectable in Viewport**. It is an undo step, and a project saves it.

## A figure's bones

Open a figure's row to see its skeleton as a tree — the hips first, and under them the spine, the legs, the arms, each joint under the one it hangs from. (The figure's row itself stands for the whole figure: there is no second row for the figure above the hips.) Click a bone to select that joint: it is highlighted in the viewport and the Properties tab shows its dials. This is the way to reach a joint that is hard to click: a toe, a finger joint, a bone hidden behind another part. `Ctrl` + click or `Shift` + click more bones of the same figure to select several joints together, as Shift-clicking them in the viewport does. To see the whole skeleton at once, right-click the figure's row and choose **Expand All**.

A bone's row selects **that bone**, even one the viewport never selects by itself. A click on the face takes the head and a click on the palm takes the hand, because the face's own bones (the eyes, the jaw, the lips, the brows) and the small bones inside the hand and the foot are not what you want to drag. Their rows are how you reach them: select an eye or the jaw here and turn it with the Properties tab's dials or with `B` / `S` / `T`. Dragging in the viewport while such a bone is selected still moves the head, the hand or the foot it belongs to, and a pin (`P`) goes on that part.

Bones are listed for finding and selecting joints. They have no switches, and they cannot be renamed or moved.

## The right-click menu

| Entry | What it does |
| --- | --- |
| **Look Through** | (A camera.) Switches the viewport to that camera. |
| **Rename** | Edits the row's name. |
| **Hide in Viewport** / **Show in Viewport** | The row's eye. |
| **Make Unselectable in Viewport** / **Make Selectable in Viewport** | The row's arrow. |
| **Leave Out of Renders** / **Include in Renders** | The row's picture. |
| **New Collection** | Adds a collection, after the last one. |
| **Delete** | Removes the object, light or camera from the scene, as the `Delete` key in the viewport does. `Ctrl+Z` brings it back. |
| **Delete Collection** | Removes the collection; its contents move into the first collection. |
| **Expand All** / **Collapse All** | Opens or closes the row you right-clicked and everything under it, all the way down: a collection with its figures and their bones, a figure with its whole skeleton, a bone with the joints below it. Nothing else in the list changes. Right-click the empty part of the list to open or close everything. |

When the row you right-click is one of several selected rows, the menu's entries go for all of them.

With the panel focused, `Delete` deletes the selected rows and `F2` renames the one clicked last.

## Undo and projects

Adding, renaming, moving and deleting a collection, moving a row, and every switch are undo steps (`Ctrl+Z`), in the same history as everything else.

**Deleting can be undone too.** Delete a figure, an object, a null, a light or a camera — here or with `Delete` in the viewport — and `Ctrl+Z` puts it back exactly as it was: its pose, its place and size, its material changes, the hair it wore, its name and its place in the list, and it is selected again. Several rows deleted together come back together, in one step, and `Ctrl+Y` deletes them again. PoseStudio keeps a deleted model in memory for as long as its delete is in the undo history; **File → New** and opening a project let it go. (If you delete many large models one after another, the oldest of those deletes are given up once the kept models pass about two gigabytes of graphics memory; the latest delete can always be undone.)

A [project file](project-files.md) saves the collections, where everything is filed, the names you gave, and the three switches of every row. A project from an earlier version opens with everything in one collection, shown, in renders and selectable.

## Good to know

- Hiding a hairstyle does not take its shade off the figure's scalp: the shade is baked when the hair is fitted.
- The **Ground** button and **Frame Selected** still count an object that is hidden.
- Expand All on a collection that holds figures opens every bone of every one of them: hundreds of rows. Collapse All on the same row closes them again.
- `Shift` + arrow keys extend the selection row by row, as in any list.
