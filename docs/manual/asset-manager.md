# The Asset Manager

The **Asset Manager** tab on the side panel is where your content lives. It browses any number of folders on disk as *asset libraries*, finds assets in them, and lets you gather assets from anywhere into **Favorites** — and into folders of the Favorites, nested as deep as you like — without moving a file.

The panel has two parts, with a draggable divider between them: the **tree** above (search results, Favorites with its folders, and one root per library) and the **grid** below (the thumbnails of whatever you selected in the tree), with an info bar under the grid counting what it shows.

## Asset libraries

An asset library is simply a folder. PoseStudio starts with two:

- **Built-In** — the library that ships with the application. It holds the stock content, one folder for each kind: the base figures (`Reflex`, named after PoseStudio's base character — its two entries are placeholders in this version, and cannot be imported), the materials (`Materials`), the lighting environments (`HDRIs`), the backdrop pictures (`Backdrops`) and the color LUTs of the Render window's [Post Processing tab](rendering.md#the-post-processing-tab) (`LUTs`; a `.cube` file has no picture, so the Asset Manager does not list it — that tab's Color LUT list does). Content that comes from somewhere else stands in a folder that says so — `HDRIs\Poly Haven`, `Materials\Poly Haven` — with a *Poly Haven* entry in it that opens their site. It lies in the application's own folder and belongs to it — an update replaces it — so PoseStudio reads it and never changes it: its saved materials have no Rename, Move or Delete, and nothing can be moved or installed into it.
- **My PoseStudio Library** — created in your Documents folder on first launch, for your own content. It starts empty, and no installer or update ever writes into it.

Add your own with **Edit → Preferences → Assets → Add Asset Folder…** — **Manage Asset Folders** in the tree's context menus is a shortcut to that page. Pick the *root* folder of a content library; everything beneath it is browsed. A folder is registered once, however its path is spelled: adding it again in another spelling or case says it is a library already. Remove a library from the same page — that only unregisters the folder, nothing on disk is touched. The tree lists the built-in library first, then yours by folder name, and skips a library whose folder has gone missing. (Should no library folder exist at all, the tree shows an **Add Asset Folder** link in their place.)

## What shows up as an asset

PoseStudio does not know your file formats; it knows thumbnails. **A file is an asset when an image with the same name sits beside it in the same folder**: `Elena.duf` next to `Elena.png` is an asset shown with that picture, and so is `chair.obj` next to `chair.jpg`. A file without a matching image is not listed, and an image without a matching file is just an image. The two pair whatever the case of their names (`Elena.DUF` and `elena.png`). Recognised image types are png, jpg, jpeg, bmp, webp, gif, tif and tiff. Material sidecars (`.mtl`) are never listed as assets of their own.

The picture can be named after the file in three ways:

- by the file's name — `Elena.png` for `Elena.duf`;
- by its whole name, extension included — `Elena.duf.png`;
- by either of those with `.tip` before the picture's extension — `Elena.tip.png` — which is how some content ships a larger preview beside the small one.

Where several pictures are named after one asset, the largest file is its thumbnail. The grid lists an asset under its whole name without the extension, so `Material.001.psm` and `Material.002.psm` are *Material.001* and *Material.002*, each with its own picture. Whether a file is an asset at all is decided by its name up to the first dot: a `Material.003.psm` with no picture of its own is still listed while one of its neighbours' pictures is there, and wears the largest of them.

Most character content is delivered this way — every preset comes with its own preview — so a content folder added as a library is browsable at once.

**One exception: a `Backdrops` folder.** In a folder named `Backdrops` (in any case), and the folders inside it, a picture is an asset of its own — a backdrop — shown with itself as its thumbnail. Double-click one and it becomes the [picture behind the figure](environment.md#a-picture-behind-the-figure). A picture that is some other file's thumbnail (the *Wikimedia Commons* link's picture beside its link) is still that file's. A lone picture anywhere else is not listed, as above.

## Hiding files and folders

**Anything whose name begins with a dot is hidden.** Rename a folder to `.drafts`, or a file to `.Old Chrome.psm`, in your file manager, and the library no longer shows it: not in the tree, not in the grid, not in a search. A hidden folder hides everything in it. Take the dot away and it is back at the next **Refresh**.

- It works the same for everything a library holds — folders, assets, pictures — and in every library browser: the Asset Manager, the Materials Library, and the HDRI menu of the Environment tab.
- No folder *name* is special. A folder called `textures`, as many content packs have, is an ordinary folder.
- Hiding is only about what the browsers list. A hidden file stays where it is and is still used by whatever refers to it: PoseStudio itself keeps a saved material's pictures in a hidden `.textures` folder beside the material ([Where the textures go](materials.md#where-the-textures-go)).
- A folder you added as a library is shown whatever it is called.
- The library's **Rename…** does not accept a name that begins with a dot — the material would vanish from the list you renamed it in. Hide and unhide in your file manager.

Dot names are the convention macOS and Linux use for hidden files, so their file managers hide such names too (in the macOS Finder, `Cmd+Shift+.` shows them); Windows Explorer shows them like any other name. What the operating system itself marks as hidden is not listed either.

## Browsing

- **Expand a folder** in the tree with its arrow. Folders load as you open them.
- **Click a folder** to show its assets in the grid: subfolders first (as folder shortcuts), then the assets alphabetically. The **breadcrumb** above the grid shows where you are; click any segment to go there.
- **Folder icons** in the tree say whether a folder holds assets of its own, holds them only in subfolders, or holds none.
- **Double-click** an asset and PoseStudio opens it as what it is:
  - a model (`.obj`), a figure (`.duf`, `.dsf`, `.fbx`, `.glb` / `.gltf`, `.vrm`, `.usd` / `.usda` / `.usdc` / `.usdz`) or a Gaussian splat scene (`.ply`, `.splat`, `.spz`) imports into the viewport;
  - a saved material (`.psm`), a MaterialX material (`.mtlx`) or a shader preset is put on the selected object's material — see [Saving and reusing a material](materials.md#saving-and-reusing-a-material) — and a material preset's surfaces each on the material of its name of the object it is for — see [Material presets](importing.md#material-presets-duf);
  - a pose (`.pose`) is applied to the figure you are posing, as **File → Load Pose…** does;
  - a project (`.pss`) is opened, as **File → Open** does — it asks about unsaved changes first;
  - a lighting panorama (`.hdr`, `.exr`) becomes the scene's environment;
  - a picture in a `Backdrops` folder becomes the [picture behind the figure](environment.md#a-picture-behind-the-figure);
  - a script link (`.dsa`) is followed — see [Script links](#script-links);
  - anything else opens in whatever application your system uses for that file type.
- Double-click a folder shortcut to enter the folder.
- **Hover** over an asset for its file type, size, modification date and folder.
- **Refresh** (in every context menu) reads the libraries again — the tree and the grid — after you change files on disk.

A pose, a project or a panorama is listed like every asset: when a picture of the same name lies beside it.

## Script links

Character content often comes with small **scripts** (`.dsa`) among its presets — a thumbnail labelled with the character's name in a *Characters* folder, a vendor's web address in each of the product's folders. Most of them are links: the character's script points at the folder that holds the character, the web-address one at the vendor's site. PoseStudio never runs a script, but it reads a plain-text one for its link and follows it when you double-click it:

- **A link to a folder** shows that folder — in the tree too, when it lies in one of your libraries. When the folder holds exactly **one character**, that character is imported into the viewport as well, as if you had double-clicked it. Clothing, hair and props are not characters: a link to a folder of boots shows the folder and leaves the choice to you, and so does a folder with several characters in it.
- **A link to a file** — a script that loads a preset — imports that file as its own double-click would, when it is a file PoseStudio opens itself: a figure, a model or a Gaussian splat scene. A script that points at any other kind of file — a program, a document — is not followed, and that file is not opened.
- **A link to a web page** opens in your browser.

A script that is not a link (a program, a tool), an encrypted (`.dse`) or compiled (`.dsb`) script, a link whose target has gone missing, or a link to a file PoseStudio does not open is explained in a message instead (**Script Not Followed**), which offers **Open in Default Application** if you want the application that owns the script to run it. The same scripts given to PoseStudio on the command line (or with *Open with*) are followed the same way.

A link written relative to a content library ("/People/…") is looked for in the library the script lies in, then in your asset libraries and the content folders you have located for figures (see [Importing Content](importing.md#when-the-figures-data-cannot-be-found)).

## Searching

Type in the field at the top and press `Enter` (or click the magnifier). The search matches file *and* folder names, case-insensitively, anywhere in every library. Results appear under **Search Results** at the top of the tree as the folders that contain matches; click one to see them in the grid. The clear button (or emptying the field) removes the results.

## Favorites

**Favorites** gathers assets from anywhere — any library, side by side — without moving a file. It has a list of its own, and **folders** you make in it, nested as deep as you like (*Characters / Fantasy / Elves*), each holding assets of its own. The folders are the rows under *Favorites* in the tree; click *Favorites* or a folder to see what it holds in the grid.

- **Add To Favorites** (right-click an asset) puts it in the Favorites' own list. **Add To Favorites Folder** puts it in a folder you choose, or in a **New Folder**. Or **drag** the asset from the grid onto *Favorites* or onto a folder in the tree.
- Right-click **Favorites** → **New Folder**, or right-click a folder → **New Subfolder**. The new folder appears ready to be named; type the name and press `Enter`.
- Right-click a **library folder** → **Add To Favorites** to make a folder of the Favorites out of that folder's own assets (subfolders are not included): **Favorites** puts it at the top, or choose a folder to put it in.
- In the Favorites' list or in a folder, right-click an asset for **Move To** and **Copy To** (another folder, or the Favorites' own list), and **Remove From Favorites** or **Remove From Folder**. Dragging an asset from one folder onto another, or onto *Favorites*, moves it.
- Drag a folder onto another (or onto *Favorites*) to move it, with everything inside it.
- **Rename Folder** (or select it and press `F2`) renames it in place. **Delete Folder** is available when the folder shows nothing: no subfolder, and no asset whose file still exists (entries whose files have gone do not hold it back).

The Favorites' list and every folder's grid are **sortable**: drag thumbnails to set the order — the order is yours and is kept — and the info bar says *Sortable* to remind you. Hold a dragged asset over a collapsed folder for a moment and it opens, so you can drop deeper.

**Find In Library** and **Browse Folder**, offered on assets shown in Favorites or Search Results, jump the tree to the asset's real folder or open that folder in Explorer.

(Versions up to 0.6.2 had the folders under a **Collections** row of their own. They are the same folders: what you had in your collections is in the Favorites' folders now, as it was.)

## The Materials Library

The **Materials Library** tab, right under **Materials** on the side panel, is the Asset Manager over the **Materials** folders of two libraries: the stock materials that ship with PoseStudio, and your own. It is the same browser — the tree, the grid, the breadcrumb, the search, Favorites and its folders, the drags and the context menus all work exactly as this page describes — and whatever the Asset Manager learns to do, the Materials Library does too. What is different follows from its looking at those two folders:

- **Two roots, named by their libraries.** *Built-In* is the stock materials (the `Materials` folder of the built-in library, in the application's own folder); *My PoseStudio Library* is yours (`Documents/My PoseStudio Library/Materials`, or wherever you keep that library — the folder is made inside your library if it is not there yet, and it is where **Save** puts a material). Both are open when you first show the tab, with the stock materials in the grid. Their subfolders are categories. There is nothing to add or remove, so the context menus have no *Manage Asset Folders*.
- **The stock materials are read, not changed.** Double-click one to use it. To make a variant, put it on a surface, adjust it and **Save** it: the copy, with its textures, goes into your own folder.
- **Adding materials** is putting files into your folder: right-click a folder → **Browse Folder** opens it in Explorer, and **Refresh** shows what you put there. What counts as a material is the same rule as for every asset: a file with an image of the same name beside it, which becomes its thumbnail.
- **Search** looks in the two Materials folders and nowhere else.
- **The folders of the Favorites are the library's own.** A folder made here groups materials and is listed here; the Asset Manager's folders are not shown in this tab, nor this tab's in the Asset Manager.
- **The Favorites' own list is shared.** There is one list, and the Materials Library shows the favorites that lie in the two Materials folders — so a material you favorite in either tab is a favorite in both. Dragging the favorites into an order here rearranges the materials among themselves and leaves your other favorites where they are.

Both Materials folders are part of libraries the Asset Manager browses too — *Built-In* and *My PoseStudio Library* — so the same files can also be reached there; the tab is the short way in.

**Double-clicking a MaterialX material** (`.mtlx`) does the same with one of that file's materials — see [MaterialX materials](importing.md#materialx-materials-mtlx). **Double-clicking a shader preset** (a `.duf` file of one surface, in a content library you have added as an asset folder) puts that surface on the selected material — see [Shader presets](importing.md#shader-presets-duf). **Double-clicking a material preset** (a `.duf` file of a figure's or an object's named surfaces — a character's skin, eyes, makeup) puts each surface on its material, on whichever object in the scene it is for — see [Material presets](importing.md#material-presets-duf).

**Double-clicking a saved material** (`.psm`) puts it on the selected object: on the materials the Materials tab has selected, as one undo step. Materials get here from the Materials tab's **Save** button, which writes the material and the picture of it on a ball that is its thumbnail — see [Saving and reusing a material](materials.md#saving-and-reusing-a-material). Any other file opens exactly as it does in the Asset Manager.

## Working with saved materials

A material saved by PoseStudio (`.psm`) is three things on disk — the file, its icon, and its texture files in the `.textures` folder beside it ([Where the textures go](materials.md#where-the-textures-go)) — and the library moves them together, so you never have to do it by hand in a file manager. Right-click a saved material, in the Materials Library or the Asset Manager:

- **Rename…** gives the material and its icon a new name. Its textures stay where they are, and the material finds them as before.
- **Duplicate** makes "*name* copy" beside it, with a copy of the icon. The copy uses the same texture files; nothing is copied in `.textures`.
- **Move To Folder…** moves the material and its icon to the folder you choose, and takes the textures it uses along into that folder's `.textures` (a file that folder already has is not copied again). A file another material in the old folder still uses stays there.
- **Delete** asks, then moves the material and its icon to the trash, together with the texture files it uses — unless another material in the folder uses them too. On a drive that has no trash (some network and removable drives) it says so and offers **Delete Permanently**.
- **A material's icon is the picture that is only its picture.** If the image named after a material is one of the textures the material itself uses — `Bricks.png` beside `Bricks.psm`, used as its color map — the library still shows the material with it, but it is a texture, not an icon: Rename, Duplicate and Move To Folder are refused for such a material with a message, since its picture would not go with it and it would drop out of the list. Save it again from the Materials tab under a name of its own to give it a real icon.
- **When another material in the folder cannot be read** — a damaged file — PoseStudio cannot tell which textures it uses, so nothing is removed from that folder's `.textures`: a deleted material's textures stay, and a message says how many; a moved material's textures are taken along to the new folder and left in the old one as well.
- **A texture no material uses is never removed** — not by a move, not by a delete, not by a save. A map you took out of a slot and left in `.textures`, or a file you put there yourself, stays until you clear it out in a file manager.
- **Export Package…** packs it for sharing — see below.

Favorites and their folders follow a material that was renamed or moved, and drop one that was deleted.

These commands are offered for materials PoseStudio saved. Content from other applications' libraries is read where it lies; PoseStudio never renames, moves or deletes it.

**The stock materials are the exception.** A material in the *Built-In* library has **Export Package…** and nothing else from this list, a material cannot be moved into that library, and a package cannot be installed into it: the folder is the application's, and an update replaces it.

## Packages: sharing materials

A **package** is an ordinary `.zip` file that holds materials with their icons and textures, laid out exactly as they lie in the library.

- **Export Package…** on a saved material packs that material, its icon and the texture files it uses. On a folder — in the tree, in the grid, or by right-clicking the grid's empty space for the folder shown — it packs the folder with everything in it, under the folder's name. A very large folder — more than 5,000 files, or more than a gigabyte — is counted first, and you are asked whether to pack all of it: packing that much takes a while, and PoseStudio does not respond until it is done.
- **Install Package…** on a folder in the tree, or on the grid's empty space, unpacks a package into that folder. Files that are already there and identical are skipped; if some are there with different content, you are asked whether to **Replace** them or **Keep Existing**. A package that would place a file outside the folder you chose is refused, and nothing of it is installed.

Because a package is just a zip of the folder layout, unzipping one into a library folder with any other tool installs it just as well; **Refresh** then shows it.

## Context menus

Right-click almost anything for its commands. In brief:

| On | Commands |
| --- | --- |
| A library folder in the tree | Add To Favorites, Browse Folder, Export Package, Install Package, Expand / Expand Branch / Collapse, Manage Asset Folders, Refresh |
| A folder under Search Results | Find In Library, Browse Folder, then the same as above |
| **Favorites** | Expand / Collapse, New Folder, Manage Asset Folders, Refresh |
| A folder of the Favorites | Rename Folder, Delete Folder, Expand / Collapse, New Subfolder, Manage Asset Folders, Refresh |
| Empty tree space | Manage Asset Folders, Refresh |
| An asset in the grid | Open, Find In Library (outside the library view), Browse Folder, Open in Default Application, Add To Favorites and Add To Favorites Folder (outside the Favorites), Move To and Copy To and Remove From Favorites or Folder (in them), Refresh — and for a saved material: Rename, Duplicate, Move To Folder, Export Package, Delete |
| A folder shortcut in the grid | Open, Find In Library, Browse Folder, Add To Favorites, Export Package, Refresh |
| Empty grid space | Browse Folder, Export Package and Install Package (for a real folder), Refresh |

*Open* does what a double-click does: it imports a model or a figure, applies a material or a pose, opens a project. *Open in Default Application* hands the file to whatever application your system uses for its type — the program a content file was made for, an image viewer for a panorama.

The menus go by what the grid is showing — a library folder, Favorites, a folder of the Favorites — whichever row of the tree was right-clicked last. *Install Package* is left out inside the *Built-In* library of an installed copy, where nothing can be put.

The Materials Library's menus are the same, without *Manage Asset Folders*.
