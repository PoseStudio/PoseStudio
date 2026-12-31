# The Interface

PoseStudio has one main window: a menu bar, the 3D viewport with its floating control strip, and at the right the [Scene panel](scene-panel.md) — a list of everything in the scene — above a side panel with six tabs. Everything else — Preferences, the manual, the import progress dialogs — opens on top of it.

## The main window

The viewport sits on the left; the Scene panel and, under it, the side panel sit on the right. A draggable divider separates the viewport from them, and another the Scene panel from the tabs. The window title shows the version you are running and, once the scene is saved or opened as a project, the project's file name — with a `*` in front while there are unsaved changes. The window opens at a comfortable size for your screen; there is no saved layout yet, so it opens the same way every time.

## The menu bar

**File** — starting a new scene, opening and saving the scene as a `.pss` project, importing models and figures, saving and loading poses, and quitting. The greyed entries — Save Copy and Export — are placeholders for planned features.

| Entry | What it does |
| --- | --- |
| New (`Ctrl+N`) | Resets the scene to a fresh launch: removes every model, light and camera you added, returns every view to its default, restores the startup lighting and HDRI, the Cartoon and Post Processing tabs' defaults, the default shading mode and the skeleton overlay off, and clears the undo history. With unsaved changes it asks first: Save, Discard Changes or Cancel. |
| Open… (`Ctrl+O`) | Opens a `.pss` project — the whole scene. See [Project Files](project-files.md). |
| Open Recent | The projects you opened or saved last, the latest first (up to ten): choose one to open it. **Clear Recent Projects** empties the list; with none, the submenu says *No Recent Projects*. |
| Save (`Ctrl+S`) / Save As… (`Ctrl+Shift+S`) | Saves the whole scene as a `.pss` project. See [Project Files](project-files.md). |
| Import → .OBJ (Wavefront) | Imports a static mesh. See [Importing Content](importing.md#static-models-obj). |
| Import → .DUF (DUF File) | Imports a rigged character figure. See [Importing Content](importing.md#character-figures-duf-dsf). |
| Import → .FBX (FBX File) / .GLB (GL Transmission Format .glTF) / .USD (Universal Scene Description) / .VRM (VRM Avatar) | Imports a rigged character, or a plain model, from one of those formats. See [Importing Content](importing.md#characters-from-fbx-gltf-and-usd-files). |
| Import → .PLY / .SPLAT / .SPZ (Gaussian Splat) | Imports a Gaussian splat scene. See [Importing Content](importing.md#gaussian-splat-scenes-ply-splat-spz). |
| Save Pose… | Writes the active figure's pose to a `.pose` file. |
| Load Pose… | Applies a `.pose` file to the active figure (undoable). |
| Quit (`Ctrl+Q`) | Closes PoseStudio. With unsaved changes it asks first: Save, Discard Changes or Cancel. |

**Edit** — the undo history, the pose utilities, and the keys that turn a joint with the mouse. The greyed entries — Undo History, Copy and Paste — are placeholders for planned features.

| Entry | What it does |
| --- | --- |
| Undo (`Ctrl+Z`) / Redo (`Ctrl+Y` or `Ctrl+Shift+Z`) | One history for pose, lighting, material, light, camera, Cartoon, Post Processing and hair edits alike. See [Posing](posing.md#undo-and-redo). |
| Delete Selected Object | Removes the outlined model from the scene — or the selected light. The `Delete` key does the same while the viewport has focus. Deleting is an undo step: `Ctrl+Z` puts the model back as it was, with its pose, its materials and the hair it wore (see [The Scene Panel](scene-panel.md#undo-and-projects)). |
| Turn Joint with Mouse → Bend (`B`) / Side-Side (`S`) / Twist (`T`) | Turns the selected joint by moving the mouse; see [Posing](posing.md#turning-a-joint-with-the-mouse-b-s-t). |
| Reset Selected Joint / Reset Limb / Reset Pose | Return the selected joint, the joint and everything below it, or the whole figure to the rest pose. The first two are greyed until a joint is selected, Reset Pose until there is a figure to pose. |
| Mirror Pose / Mirror Limb to Other Side | Swap the pose's sides, or copy the selected limb's pose to the other side. Greyed the same way: Mirror Limb needs a selected joint, Mirror Pose a figure. |
| Preferences | Opens the Preferences dialog. |

**Create** — things made from nothing: shapes, an empty marker, a camera, a light. See [Creating Objects](creating.md).

| Entry | What it does |
| --- | --- |
| Null | Makes an empty object: a place in the scene with nothing to draw. See [The null](creating.md#the-null). |
| Primitive → Cube / Wedge / Sphere (UV) / Cylinder / Cone / Torus / Capsule / Plane / Cyclorama (1 Wall) / Cyclorama (2 Walls) | Makes that shape at the middle of the scene, on the floor, and selects it. A cyclorama is a studio backdrop the figure stands in. See [Primitives](creating.md#primitives). |
| Camera | Adds a camera where the viewport is looking from, and looks through it. See [Cameras](cameras.md). |
| Light → Point Light / Spot Light / Area Light / Sun | Adds a light to the scene, two metres from the figure and aimed at it. See [Lights](lights.md). |

**View** — Show Skeleton (the skeleton overlay), the camera views — *Perspective View*, the six flat views, *Flip View*, *Reset View* and *Frame Selected*, each with a keyboard shortcut; see [Navigating the Viewport](navigation.md#the-camera-views) — and VR Mode with Recenter VR View (see [VR Mode](vr.md)). The scene's own cameras are in the strip's View list.

**Render** — *Render Image* (`F12`) opens the Render window on its Cycles tab and makes a Cycles render of the scene as it is now; *Show Render Window* brings an open window to the front, and opens a closed one with a fresh Cycles render (a closed window keeps no picture); *Cartoon Settings…* opens the window on its Cartoon tab, the cartoon renderer's settings — with a Cartoon render of the scene when the window was closed. See [Rendering](rendering.md) and [Cartoon Rendering](cartoon.md).

**Help** — this manual (`F1`), *What's New…* (this version's release notes in their own window — the one that opens by itself the first time a new version starts, see [Privacy and Updates](privacy-updates.md#whats-new-after-an-update)), the release notes (the manual's *What's New* page, the full history), the website, the update check, *Open Log Folder* (the logs PoseStudio keeps of its sessions, see [The log](privacy-updates.md#the-log)), and the About screens.

- **Tutorials** opens [Poses Step by Step](poses.md) in the manual.
- **Support** opens a dialog with links to Discord, GitHub Discussions, bug reporting, and community@posestudio.org. Choose **Troubleshooting** to open the [Troubleshooting page](troubleshooting.md) in the manual.

## The viewport strip

A row of controls floats in the viewport's top-right corner. From left to right:

| Control | What it does |
| --- | --- |
| **Render** (left of the shading picker) | Renders the scene: opens the Render window and starts the render, as **Render → Render Image** and `F12` do. See [Rendering](rendering.md). |
| **Shading picker** (reads *PBR Shaded* by default) | Chooses how the scene is drawn — its second entry, **Rendered**, path traces the scene in the viewport. See [Shading and Display](shading.md). |
| **View picker** (reads *Perspective View* by default) | The View list: the Perspective view, the six flat views, and every [camera](cameras.md) in the scene. Each view comes back where you left it. See [The camera views](navigation.md#the-camera-views). |
| **VR** (right of the view picker) | Enter or leave VR Mode — see [VR Mode](vr.md); lit in blue while the headset has the scene. The view picker's last entry, VR Mode, does the same, and `Esc` leaves. |
| **Home** | Resets the view you are in to its default (also `Ctrl+5`, **View → Reset View**); the other views keep their places. |
| **Ground** | Drops the active figure so its lowest point rests on the floor; landing on her feet, she absorbs the drop with her knees. With a prop or a Gaussian splat scene selected, it sets that object on the floor instead. See [Posing](posing.md#the-ground-button). |
| **Skeleton** | Toggles the bone overlay. Joints can be grabbed with it on or off. |
| **Selection** | Opens [Preferences → Selection](preferences.md#selection): the selection outline and the joint highlight, each switched on or off and given its color and opacity. |

While the mouse is turning a joint (`B`, `S` or `T` with a joint selected: see [Posing](posing.md#turning-a-joint-with-the-mouse-b-s-t)), a small badge under the strip names the motion: Bend, Side-Side or Twist. In the **Rendered** shading mode a line there says how far the traced picture is: *Rendered: 37 / 128 samples*, then *Rendered*. In the **Cartoon Shaded** mode the same line says when the textures are being redrawn as a cartoon's — *Cartoon maps: preview*, then *Cartoon maps: 3 of 12* — and goes when the last one is ready (see [How textures are cartooned](cartoon.md#how-textures-are-cartooned)).

## The Scene panel

Above the tabs, and always in view, the **Scene** panel lists every figure, object, light and camera in the scene as a tree, in collections you can add and rename. Click a row to select it; the eye, the arrow and the picture at its right hide it in the viewport, keep clicks in the viewport from selecting it, or leave it out of renders; a figure's row opens to its bones. See [The Scene Panel](scene-panel.md).

## The side panel

The six tabs sit on the panel's left edge.

- **Properties** — the settings of whatever is selected: a figure's or an object's place, turn, scale and size (with a figure's Standing Height, in metric, imperial or PoseStudio units), a joint's rotation as three dials — Bend, Side-Side and Twist — and a light's or a camera's settings. See [The Properties Tab](properties.md) and [The joint dials](posing.md#the-joint-dials).
- **Asset Manager** — a tree of your asset libraries and Favorites (with its folders) above a thumbnail grid, with a search field at the top. Double-clicking an asset opens it as what it is: a model or a figure is imported, a material goes on the selected surface, a pose onto the figure. See [The Asset Manager](asset-manager.md).
- **Materials** — the selected object's materials as sliders: color, roughness, metallic, specular, opacity, the skin layers — and the overlays layered over the skin: tattoos, marks, makeup; its **Save** button saves a material to your library. See [Materials](materials.md).
- **Materials Library** — the Asset Manager over the *Materials* folders of two libraries: the stock materials that ship with PoseStudio (*Built-In*) and the ones you saved from the Materials tab (*My PoseStudio Library*), by category, with search and Favorites folders of their own; double-click one to put it on the selected object. See [The Materials Library](asset-manager.md#the-materials-library).
- **Soft Body Physics** — the switches and dials for the breasts', the buttocks' and the thighs' motion — on and off, their softness, the breasts' bounce and how much they squash under a limb — the switch and amount for flesh pressing together at folded knees and elbows, and the switch, Style Hold, Weight and Sway for the hair. See [The Soft Body Physics tab](posing.md#the-soft-body-physics-tab).
- **Environment** — the lighting controls: the HDRI picker, the backdrop, exposure and tone, image-based lighting, the key light, shadows, and skin and rim accents. See [Lighting and Environment](environment.md).

On the Properties, Materials, Soft Body Physics and Environment tabs the settings stand in **groups**: click a group's heading to fold it, and again to open it. Each tab remembers which groups you left folded.

The cartoon renderer's settings are a tab of the **Render window**, beside its Cycles and AI Enhance tabs, laid out the same way: open them with **Render → Cartoon Settings…** (see [Cartoon Rendering](cartoon.md) and [The Render window](rendering.md#the-render-window)). The picture's post processing — color adjustments and grading, lens effects, bloom and film grain, which a render carries and the viewport does not show — is the Render window's [Post Processing tab](rendering.md#the-post-processing-tab).

Drag the divider between the tree and the grid inside the Asset Manager or the Materials Library to give either more room.

## Value fields and fine control

Every number in the tabs and in Preferences is the same kind of field: a bar that fills with the value, and the value written on it.

- **Drag** left or right across the field to change the value. A plain drag moves in the field's own steps — whole numbers for most: a joint's dial, a percentage, an opacity.
- **Shift + drag** is fine control: steps a tenth the size, at a tenth of the speed, so a dial that moves in whole numbers is set to 17.1, 17.2, 17.3. Press or let go of Shift at any point of a drag; the drag carries on from where it is at the other pace.
- **Click** the field once to type a value — any value in its range, to whatever precision you type. `Enter` confirms, and so does clicking anywhere else; `Esc` cancels. A field you open and leave without typing keeps its value exactly as it was.

A field shows the extra digit only when the value has one: 17 stays 17, and a value set finely, typed, or simply what the scene holds — a joint posed by dragging the body rarely lands on a whole number — reads 17.3. A plain drag takes such a value back onto whole steps.

A few fields differ. The Soft Body dials step by 5 and, with Shift, by 1; the VR scales step by 0.05 and, with Shift, by 0.01. Fields that are whole counts — how many times a detail map repeats, a subdivision level — have no fine steps.

## Dialogs and overlays

- **Preferences** (Edit → Preferences) is a dialog with pages down its left side. Settings apply as you change them; Close is the only button. See [Preferences](preferences.md).
- **The User Manual** (Help → User Manual, `F1`) is this window. It stays above the main window so you can read while you work.
- **Import progress** dialogs appear while a model or figure loads; they have no cancel button, and the application waits for the import to finish.
- **The About screen** (Help → About PoseStudio) is the splash artwork with the version number; click anywhere to dismiss it.
- **The License box** (Help → License) shows PoseStudio's copyright notice, its license and its trademark notice. **View License** opens the full license text. The license is the GNU Affero General Public License v3, with a few additional terms. You can use PoseStudio for anything, commercial work included, and sell the images and poses you make with it. Whoever shares a changed version of the program itself must publish its source, keep PoseStudio's credit and give it a name of its own. `LICENSING.md` in the project's repository explains this, including the commercial licenses for closed-source products. PoseStudio's base figures are under a license of their own, the PoseStudio Content License (`CONTENT-LICENSE.md`, next to the program): use them in your pictures and sell what you make, but don't pass the figures themselves on. PoseStudio's own stock material files are public domain (CC0).
- **About Qt** (Help → About Qt) shows the notice of the Qt framework PoseStudio is built on.
- **Tooltips**: rest the pointer on a control for about a second and a tooltip says what it does — and, on a greyed control, why it is greyed. A long one is broken into several short lines.
