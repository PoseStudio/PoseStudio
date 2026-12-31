# Importing Content

PoseStudio reads four kinds of content today: static models in the Wavefront `.obj` format, rigged character figures in their native scene format (`.duf` presets backed by `.dsf` data files), rigged characters — or plain meshes — in the interchange formats other tools write: `.fbx`, glTF (`.glb` and `.gltf`), VRM avatars (`.vrm`) and USD (`.usd`, `.usda`, `.usdc` and `.usdz` packages), and Gaussian splat scenes (`.ply`, `.splat` and `.spz`).

There are three ways to import, and they all do the same thing:

- **File → Import → .OBJ (Wavefront)**, **File → Import → .DUF (DUF File)**, **File → Import → .FBX (FBX File)**, **File → Import → .GLB (GL Transmission Format .glTF)**, **File → Import → .USD (Universal Scene Description)**, **File → Import → .VRM (VRM Avatar)** or **File → Import → .PLY / .SPLAT / .SPZ (Gaussian Splat)** — a file dialog, opening in the folder you imported from last time. The file you pick is imported as what it is, whichever entry's dialog you picked it in: an `.obj` chosen under *.FBX* comes in as the model it is. (A MaterialX material or a shader preset is not imported from this menu: it does not add an object, it goes on one — see [MaterialX materials](#materialx-materials-mtlx) and [Shader presets](#shader-presets-duf). A **material preset** — an object's named surfaces — may be: picked under *.DUF*, it is put on the objects already in the scene; see [Material presets](#material-presets-duf).)
- **Double-click** an `.obj`, `.duf`, `.dsf`, `.fbx`, `.glb`, `.gltf`, `.vrm`, `.usd`, `.usda`, `.usdc`, `.usdz`, `.ply`, `.splat` or `.spz` asset in the [Asset Manager](asset-manager.md) grid. (The grid opens other things too — a material, a pose, a project, a panorama: see [Browsing](asset-manager.md#browsing).)
- **Open with** PoseStudio, or **drag files onto** `PoseStudio.exe`: the files on the command line are opened in order, each as a double-click in a library would open it — a model, figure or splat file is imported, a panorama becomes the environment — and a `.pose` file after a figure is applied to it. A `.pss` file given this way is not imported into the scene: it is opened as a [project](project-files.md). Nothing given this way is handed on to another program. A material file (a saved material, a MaterialX file, a shader preset) needs a surface to go on, and at start-up none is selected yet: apply it with the Materials tab's **Import** once the window is up. A **material preset** finds its surfaces by their names, so it can be given after its figure — `PoseStudio hero.duf "hero skin.duf"` imports her and then puts the preset on her.

Every import lands a new object in the scene, unselected — click it to select it (outlined in blue); the camera stays where it is (the Perspective view's default — the strip's Home button — fits a standing figure), and a figure imported into an empty scene is the posing target all the same. Imports run one at a time on the main thread: the application is busy until the object appears.

## Static models (.obj)

An `.obj` file imports with its material groups and the materials its `.mtl` describes: the diffuse color and texture (`Kd`, `map_Kd`) and the MTL format's PBR extension where the file uses it — `Pr` / `map_Pr` roughness, `Pm` / `map_Pm` metalness, `norm` a normal map — with the classic `Ks`, `Ns`, `map_bump` and `d` channels read in their place (see [Materials and the specular / glossiness conversion](#materials-and-the-specular--glossiness-conversion)). The model is lit and shaded like everything else, but it has no skeleton: it can be selected, framed, deleted and looked at, not posed — and its materials are edited on the [Materials tab](materials.md) like a figure's.

Three things about an `.obj`'s materials:

- **Its textures are found even when the `.mtl` names them by another computer's paths** — see [Where a model's textures are looked for](#where-a-models-textures-are-looked-for). A texture that is nowhere leaves its slot empty and is named in the log.
- **Under a diffuse texture the base color is white**, so the texture shows at its own brightness, as the same model does from a glTF or an FBX file; the `Kd` many exporters write beside the map (a grey) is not multiplied in. If the texture was not found, the surface keeps its `Kd` color.
- A roughness, metalness or emission **map named without a value** counts for nothing if the map was not found: the surface is not made fully rough, fully metal or glowing in its place.

A model whose file has no normals, or only one per face — which looks faceted — is smoothed by angle as it comes in (the Materials tab's **Smooth by Angle**: see [Smooth shading](materials.md#smooth-shading)); the same holds for FBX, glTF and USD models.

An `.obj` that cannot be imported adds nothing to the scene, and a message says why: *Could not import "…"*, with the reason on the line below it. Besides a file that cannot be parsed, two kinds are refused: a file that holds no faces — vertices, lines or points alone are not a model — and a compressed download saved under an `.obj` name, which the message calls *gzip-compressed* and which has to be unpacked first.

## Character figures (.duf, .dsf)

A figure preset is a small file that *refers* to the figure's geometry, skeleton, skin weights, morphs, UV layout and materials, which live in a content folder alongside it, in a `data` subfolder. Importing one brings in the whole figure:

- **The shape** — the base figure with the character's own morphs baked in, then smoothed once (Catmull-Clark subdivision) so limbs and faces read round. A character is usually one dial that drives several shapes — a head, a body, the feet, sometimes a share of another character — and every shape it reaches is applied, each held to the range its morph allows.
- **The materials** — per-material physically based materials with diffuse, normal or bump, roughness, specular-mask and translucency maps, the eyes' clear shells rendered transparent, and eyelash and eyebrow cards cut out by their masks. Each material's maps are read through the UV layout it names, so a character that paints its skin on one generation's layout and its eyes on another's renders both correctly.
- **The rig** — every bone with its rest position, rotation order and the anatomical limits authored for it, plus the skin weights that let the mesh follow it.
- **Pose correctives** — the corrective shapes that fix the mesh at deep elbow, knee, shoulder and hip bends; they blend live as you pose.
- **Follower add-ons** the preset declares, such as eyelashes, eyebrows and replacement anatomy, merged into the figure.
- **The character's scale**, so a tall or a small character lands at its true height.

The figure is placed **standing on the floor** — its lowest skin point at height zero — facing the camera's default view. Several figures can be in the scene at once; see [Posing](posing.md#several-figures) for how posing chooses between them.

Import takes a few seconds for a fully textured character. The progress dialog names the stages: reading the figure, decoding textures, baking ambient occlusion, uploading to the graphics card. Textures larger than 4096 pixels on a side are downscaled while decoding, which saves memory and time at no visible cost in the viewport.

### Files that are not figures

Pose, material, light and other presets share the `.duf` extension. Importing one of those shows *"This file may be a pose, material, or other preset rather than a figure"* — pick the character's own preset instead. Two kinds are the exception, since they are materials: a **material preset** (a figure's or an object's named surfaces) imported from the *.DUF* entry is put on the objects in the scene — see [Material presets](#material-presets-duf) — and a **shader preset** (one surface) goes on an object through the Materials tab — the message says so, and [Shader presets](#shader-presets-duf) has the steps. (Pose presets in this format are not readable yet; PoseStudio has its own [pose files](pose-files.md).)

The same goes for a character that is distributed as **shaping presets** — a "head", a "body", a "feet" preset to apply to a figure that is already loaded — with no preset of the character as a whole: those are not figures, and PoseStudio cannot apply one to a figure in the scene yet. Import the preset that loads the whole character.

### A file that holds several figures

A character saved from a scene is often saved *with* what she wore: her eyelashes, her hair, a ring, sometimes a second character — each a figure of its own in the same file, with its own shape dials and materials. PoseStudio imports the **first figure in the file**, which is the character, with the dials and the materials the file lists for *her*: a morph dialed on her hair is not added to her body, and where two figures have a material of the same name (her eye and her eyelash figure both have an eye-moisture material) each keeps its own.

The other figures of such a file — hair, eyelashes, clothes and accessories saved as separate figures beside her — are **not imported yet**. Followers a preset *declares* as add-ons are (see the list above), which is how the standard characters get their eyelashes. A hair that comes as a preset of its own is fitted onto her by importing it: see [Fitting hair onto a figure](#fitting-hair-onto-a-figure).

### Fitting hair onto a figure

A **hair preset** — a hairstyle made for a figure's generation, to be fitted onto the figure — is imported *onto the figure you are posing*: import its `.duf` with **File → Import → .DUF**, or double-click it in the Asset Manager, with her in the scene. The hair comes in as an **object of its own, attached to her**, shaped to her head if she is a character with a shape of her own — smoothly, each strand following the shape of the skin around it, so a lock keeps the line it was styled in, and no part of it ends nearer her skin than it was modelled to the base figure's, so its scalp cap stays over her scalp rather than under it. She is not loaded again: nothing of hers changes — her pose, her place and turn, her pins and the material edits you made stay as they are. The hair is posed by her skeleton, goes wherever she goes, and hangs and moves as her own hair would (see [Hair](posing.md#hair)).

- **Select the hair** by clicking it. It gets its own outline, and the **Materials** tab shows its materials, so its colors, gloss and maps can be changed like any object's. A drag that starts on the hair still poses her: the hair is never in the way of her joints. Shift- and Ctrl-clicks are her joints', as always.
- **One hairstyle at a time.** A second hairstyle replaces the first. A hair **accessory** — a clip, a band, pins, hair sticks, a comb, an add-on ponytail or tail, a scalp, a flower that comes with a hairstyle — goes on beside the hair she has. PoseStudio tells the two apart by the file's own name and the folder it is in: a file named for an accessory (*Hair Clip*, *Hairband*, *Hair Sticks*) is one, though its name says hair too.
- **Braids stay braids.** A hairstyle's braids hang from the head as ropes, each in one piece, with their beads, ties and end tufts (see [Hair](posing.md#hair)).
- **A preset of several parts** — a hairstyle shipped as a bun and the hair it is fitted onto, say — comes in whole.
- **Remove Hair**, on the context menu of a figure that wears hair or of the hair itself, takes it all off; **Delete** with a hair selected takes that piece off; deleting the figure takes her hair with her. Fitting, replacing, removing and deleting are each one step of **Undo**, and a hair brought back by Undo comes back with the material edits it had.
- A **project** remembers what each figure wears, with the hair's own material edits, and fits it again when it is opened. A hair file that has moved since is asked for, as a figure's is (see [If a figure file has moved](project-files.md#if-a-figure-file-has-moved)).
- **Its cap hides her scalp, in every pose.** The part of a hairstyle that lies on the skull — its cap or scalp — is lifted half a millimetre clear of her skin where it was any nearer, so her skin never shows through it as specks, and the hair lying on the cap is lifted with it. And the cap moves exactly as the skin under it does: it takes her skin's weighting and the shapes her figure makes at a bend, so with the head tilted back her nape does not come up through the cap's lower edge. A hair base modelled standing a few millimetres off the skull is kept half a millimetre clear of it the same way, wherever it touches her. Where a cap is cut round her ears, the ears still stand out of it, as they should. Nothing of hers is changed for it.
- The hair is used **as it was modelled**: a hair whose file declares its mesh a plain polygon mesh is not smoothed the way the figure is, so its cards stay as shaped as its artist made them — but for the rounding every hair gets, which cuts a strip finer where it turns and moves none of its points (see [Hair](posing.md#hair)).
- Fitting takes a moment — the hair is loaded and shaped to her; a hairstyle with many textures takes longer.
- **Its shading follows.** How much light reaches each strand, and how dark her scalp lies under the hair, is worked out when the hair is fitted. For a very dense hairstyle — and whenever a material preset gives the hair other cut-out maps — it is worked out after the hair appears, in the background: the viewport says **Shading the hair…** under the Render button, you can go on working, and the hair and her scalp darken when it is done.
- **Parts its file switches off are left out.** Some hairstyles carry alternative parts — a second bun, a longer back — that their own file hides; they are not drawn. (The same holds for a character: the stock eyes under a character's own replacement eyes, for one.)
- **A hairstyle that comes in white** has no textures of its own in its file: select it and apply the material preset that comes with it (see [Material presets](#material-presets-duf)).

What is not fitted, with a message saying why:

- **Strand-based hair**, whose strands its own application generates from guide curves when the scene is rendered: PoseStudio draws hair made of cards.
- **Clothing** and other wearables that are not hair: only hair is fitted so far.
- Hair onto a character imported from an **FBX, glTF or USD** file: a hair preset fits a figure imported from a `.duf`.

A few hairstyles are made to be **draped by a simulation** in their own application and are modelled spread out around the head, waiting for it. Such a hairstyle comes in as it was modelled; turn its **Style Hold** down in the Soft Body Physics tab and it falls.

### When a shape is missing

A character's shape is spread over several morph files, and those belong to the content, not to the preset: a character built on another one needs that one's files too. A morph whose file is not in any content folder is left out, and the rest of the character still imports — she may come in with a plain head on her own body, or as the base figure wearing her skin. PoseStudio's log names every shape it applied and, as a warning, every one it could not, with the file it looked for (see [Troubleshooting](troubleshooting.md#seeing-what-posestudio-is-doing)).

## Characters from FBX, glTF and USD files

An `.fbx`, `.glb` / `.gltf` or `.usd` / `.usda` / `.usdc` / `.usdz` file carries everything in itself (or beside itself), so there is no content folder to locate. The three formats take the same route and end in the same place; what differs is listed under each format below. Importing one brings in:

- **The meshes** with their materials — the base color, the normal or bump map, the roughness, metalness and opacity where the file links them — and their textures, embedded in the file or found on disk (see [Where a model's textures are looked for](#where-a-models-textures-are-looked-for)).
- **The skeleton** with its skin weights. Skinless end markers at the tips of the chains are left out of the skeleton (they still tell PoseStudio which way a fingertip or a single-bone toe points). The bones take the rig standard's names — `hips`, `spine1`, `neck1`, `head`, `collar_l`, `upper_arm_l`, `forearm_l`, `hand_l`, `thumb1_l`, `index2_r`, `thigh_l`, `shin_l`, `foot_l`, `ball_l` and so on, the side last — whatever the file called them; the face rig, the helper bones and any bone PoseStudio could not place keep their file names. That is what the Properties tab and the joint menu show, and what a pose file carries: because every imported character shares the standard's names, frames and ranges, a pose saved on one loads on any other (see [Pose Files](pose-files.md)).
- **The bind pose**: an `.fbx` or a USD file saved mid-animation imports at rest, from the skin's bind; a glTF imports with its joints where the file's nodes stand (see the format notes below).

The figure lands in metres, standing on the floor over the origin, turned to face the camera's default view with her left at the viewer's right — whatever axes and units the file was written in.

### FBX files (.fbx)

Binary and ASCII FBX. The file's own axes and units are converted, its skinning method (linear or dual quaternion) is kept, and a file saved mid-animation imports at rest, from the skin's bind pose.

### glTF files (.glb, .gltf)

A `.glb` holds everything in one file; a `.gltf` keeps its buffers (`.bin`) and images beside it, or embedded as data URIs — both import. glTF is metres and Y-up by definition, so nothing is converted; a file written in centimetres (a character 20 m tall) is read as such and scaled down. The joints stand where the file's nodes put them — glTF stores no bind pose apart from the skins' matrices, and this is what every viewer shows at the default pose — so a file whose nodes are saved posed imports in that pose (its animations are not read). The metallic-roughness material model is read (the base color and map, the metallic-roughness map's green channel as the roughness map and its blue as the metalness map, the normal map with its scale, the occlusion map with its strength as the material's [Ambient Occlusion](materials.md#geometry) map, the alpha mode as the opacity, with the base map's alpha as the cutout for masked and blended materials); a file in the older specular-glossiness extension is converted to it at import (see [Materials and the specular / glossiness conversion](#materials-and-the-specular--glossiness-conversion)). Not read: morph targets, vertex colors, a texture transform on any map but the base color's, a second UV set. A file whose meshes are compressed with Draco or meshopt, or that requires Basis Universal textures, is refused with a message naming the extension: export it without compression.

### VRM avatars (.vrm)

A VRM avatar is a `.glb` with a humanoid bone map (VRM 0.x and VRM 1.0 alike), so everything said of glTF applies. The map names the bones outright — the hips, the spine links, each arm and leg, the hands, every finger joint, the eyes and the jaw — and PoseStudio takes the file's word over its own structural reading of the skeleton: those bones get the rig standard's names (`hips`, `spine1`, `upper_arm_l`, `thumb1_r` …) and roles as the map says, which matters on an avatar whose hair or skirt chains would otherwise be mistaken for limbs; the import log names every bone where the two readings differed. The avatar's title is logged. The hair hangs from the file's own spring-bone chains that hang from the head (see [Hair](posing.md#hair)); a skirt's and other chains import as ordinary bones that ride their parents; the toon material (MToon) renders as its base color and texture under the viewport's lighting; expressions (blend shapes) are not read.

### USD files (.usd, .usda, .usdc, .usdz)

ASCII (`.usda`), binary crate (`.usdc`, or `.usd` in either encoding) and USDZ packages, whose textures are read from inside the package. The stage's `metersPerUnit` and `upAxis` are honoured (a Z-up stage is turned Y-up; a stage that authors no unit is centimetres, as the format's own fallback says), and a file whose skeleton would stand 20 m tall is read as centimetres regardless. The skeleton is the UsdSkel one — the joints with their bind transforms, the meshes' joint weights — with the geometry bind transform and the skeleton's own transform applied; a file with several skeletons imports the largest as the figure and the others' meshes rigid. Materials are UsdPreviewSurface: diffuse color and map, roughness (a value or a map, whichever channel the map's output names), metalness, the normal map, opacity (the base map's alpha when that is what the opacity reads, else its own map). Not read: blend shapes, animation, point instancers, MaterialX networks (such a mesh renders with its color alone).

### Posing an imported character

An `.fbx`, glTF or USD file carries no anatomy: no joint limits, no notion of which bone is a knee. PoseStudio reads that off the skeleton's structure — the hips, the spine, the neck and head, each arm and leg with their twist helpers, the hands and fingers, the feet and toes — and gives every joint the standard rotation frame and the anatomical range the native figures author for that part of the body. From then on the character poses like any other: the full-body IK, the joint dials, `B` / `S` / `T`, pins, the Ground button and pose files all work, and a click on a helper bone (a corrective bone beside a knee or an elbow, an anchor) selects the joint it belongs to.

What to expect, compared with a native figure:

- **A T-pose character** imports with her arms out, and the posing engine reads arms held out as *posed* (see [Posing](posing.md)): lower them first, with the dials or the mouse mode, and the idle-arm behaviour follows. An A-pose character (arms down, a little out) needs nothing.
- **Skinning and helper bones.** A rig authored for linear blend skinning is skinned linearly, as in its authoring tool. Its helper bones — the twist helpers along a limb, the corrective bones at a knee or an elbow — are driven from the joints they serve (the file carries no driver expressions), so a twist spreads along the limb and a knee folds in two steps. There are no pose correctives, as a native figure has, so a very deep fold is the rig's own.
- **The face** is not posed (a face rig, where the file has one, lights with the head as the native figures' does).
- **Hair.** Hair made of cards, in a part of the character named as hair — or, on a VRM avatar, hung from the file's own spring bones — hangs from her head and moves with her instead of following the skin weights it was saved with; what lies on the skull, and short hair, rides the head (see [Hair](posing.md#hair)).
- **A biped rig from an animation package** — the digits named only by number, the twist bones carrying end markers of their own, the chest one long bone on a two-link spine — reads like the others: the thumb is the digit whose base sits at the wrist, the twist helpers spread the limb's twist, the one toe bone curls as a toe, and she sits on her hips (such a rig has no pelvis bone). Take hold of the chest where the chest is, up by the breastbone, to bow her; the chest joint itself sits low on this kind of rig and is read as the waist.
- A rig whose structure PoseStudio cannot read completely — no arms found, say — still imports and poses joint by joint with the dials; the import log names the roles it could not place.

A static file (no skeleton) in any of the three formats imports as a model, like an `.obj` — a prop, a helmet, a building — with its textures and materials; it can be selected, framed and deleted, not posed.

## Where a model's textures are looked for

An `.obj`, `.fbx`, glTF or USD file names its texture files by path, and the path is often its author's — another computer's drive, or a folder layout that was flattened when the files were packed. So PoseStudio looks for each texture in turn:

1. **Inside the file**, where the format embeds its images (a `.glb`, an FBX with embedded media, a USDZ package).
2. **Where the file says**: the path as written, then relative to the model's folder, then relative to the folder above it (exports commonly keep a `textures` folder beside the folder the model is in).
3. **By file name**: beside the model first, then anywhere under the model's folder, then — less deep — under the folder above it.

A texture found nowhere leaves its slot empty; the import still succeeds, and the [log](troubleshooting.md#seeing-what-posestudio-is-doing) names the first few that were missing.

Two limits, and one thing to know:

- **A path on a network share is not opened because a file names it** — only if the model itself lies on that share. The texture's name is still looked for beside the model.
- **The search by name stops after 20,000 picture files**, and the log says so: a texture reported missing may then lie deeper under the model's folder. Keep a model and its textures in a folder of their own rather than at the top of a large picture collection.
- **The search by name looks into neighbouring folders** (everything under the folder above the model). If the model's own textures are missing and another model next door has files of the same names, those are used. Keeping each model with its textures in its own folder avoids it.

## Materials and the specular / glossiness conversion

PoseStudio renders one material model — **metallic / roughness with a specular weight** — and every importer produces it, so the [Materials tab](materials.md) edits every object with the same sliders. What each format gives:

| Format | Read as the material |
| --- | --- |
| `.duf` / `.dsf` figures | The preset's physically based shader: base color, the dual-lobe or glossy specular as roughness and a specular weight (its reflectivity, with 0.5 the standard dielectric), Metallic Weight, Top Coat, Translucency, the normal, bump, roughness, specular-mask, translucency and pore-detail maps, Cutout Opacity and Refraction. |
| `.glb` / `.gltf` / `.vrm` | The metallic-roughness model as the file has it — the base color and map, the metallic-roughness map's green channel as roughness and its blue as metalness, the normal map with its scale, the occlusion map with its strength, the alpha mode as opacity. A file in the older **specular-glossiness** extension is **converted**: see below. |
| `.fbx` | A PBR material's base color, roughness, metalness (value or map), normal map and opacity. A **3ds Max specular / glossiness** material is converted; a **Phong or Lambert** material's specular color is a highlight, not a reflectance, so only its brightness is read, as the specular weight (the default grey 0.5 = the standard dielectric, black = matte), and its map as the specular mask. |
| `.usd` family | UsdPreviewSurface in the metallic workflow as the file has it (metallic as value or map). A surface in the **specular workflow** (`useSpecularWorkflow`) is converted. |
| `.obj` / `.mtl` | `Kd` / `map_Kd`, and the MTL PBR extension — `Pr` / `map_Pr` roughness, `Pm` / `map_Pm` metalness, `norm` normal map — with the classic channels in their place where the extension is absent: `Ks` as the specular weight (its brightness; Blender's default 0.5 = the standard dielectric), `map_Ks` as the specular mask, `Ns` as the glossiness in Blender's own convention (`Ns` = (1 − roughness)² × 1000), `map_bump` / `bump` as a bump map with its `-bm` strength (where the material names no `norm` map), `disp` as a displacement map, `d` / `map_d` as opacity. |

**The wider material.** The table lists the base layer; each reader also fills what its format carries of the rest of the [material](materials.md) — a `.duf` preset's Emission Color and Luminance, Refraction Weight (and, for a refracting surface such as the eye's shells, its Refraction Index — a skin's reflectance is its Reflectivity, which the Specular row already carries), Transmitted Color and distance, Thin Walled, Translucency Color (the tint under the skin; the Translucency Weight map is kept too), SSS Color, Scattering Measurement Distance and SSS Direction (the Subsurface section's Scattering rows), Glossy Anisotropy, Diffuse Roughness, Top Coat Color and IOR, and its Horizontal / Vertical Tiles and Offsets; a glTF file's emission (with `KHR_materials_emissive_strength`), `KHR_materials_ior`, `_specular`, `_transmission`, `_volume`, `_sheen`, `_clearcoat`, `_iridescence` and `_anisotropy`, and a `KHR_texture_transform` on the base map as the material's tiling, offset and rotation; an FBX material's unified PBR channels — emission, IOR, anisotropy, transmission, subsurface color, sheen, coat, thin film, thin walled; an MTL's `Ke` / `map_Ke`, `Ni`, `Pc` / `Pcr`, `Ps`, `aniso` / `anisor` and `Tf`; a USD preview surface's emissive color, IOR and clearcoat. The maps these carry go into the matching texture slots where the material has one — the specular color, transmission, sheen, top coat, thin-film and anisotropy maps of a glTF or an FBX material; [Texture maps](materials.md#texture-maps) says which of them the viewport samples.

**The conversion.** A specular / glossiness material gives a surface a diffuse color, a specular color (what it reflects at normal incidence) and a glossiness. PoseStudio turns it into the metallic / roughness equivalent with the standard solve the Khronos glTF tools use: roughness is one minus glossiness; the metalness is the value that makes a metallic-roughness material's diffuse and specular come out as the source's, with 4 % as the dielectric baseline; the base color is the diffuse for a dielectric and the specular color for a metal, blended by the square of the metalness. Where the material carries maps — a diffuse map, a specular color map, a glossiness map — the solve runs per texel at import and the result is a base-color map and a metalness map (and a roughness map from a glossiness map) in their place; the sliders then scale those. The conversion is exact for a physically plausible material: a dielectric's specular is a grey near 4 % and a metal's diffuse is black. A tinted specular on a non-metal, or a dielectric much brighter than 4 %, has no exact equivalent and comes out as the nearest metallic / roughness material. Every converted material is named in the import log (its `[gltf]`, `[fbx]` and `[usd]` lines: see [Seeing what PoseStudio is doing](troubleshooting.md#seeing-what-posestudio-is-doing)).

## MaterialX materials (.mtlx)

MaterialX is the format material libraries are published in: a small text file that describes a surface — its values, and the image files it uses — in a way many applications read. A `.mtlx` file is not a model, so it does not add an object to the scene: **its material is put on an object you already have**, exactly as a [saved material](materials.md#saving-and-reusing-a-material) is.

1. Select the object and click the surface you want; the Materials tab shows which material that is.
2. Click **Import**, at the top right of the Materials tab beside **Save**, and pick the file — or double-click a `.mtlx` in the [Asset Manager](asset-manager.md) or the Materials Library (it is listed there when a picture of the same name lies beside it, which is how most material packs come).
3. If the file holds several materials, a list asks which one.

Each selected material takes it, all of them as one undo step: its values, and its images in their texture slots. A slot the material has no image for is emptied; each material's overlays stay. From there it is a material like any other — adjust it in the Materials tab, and **Save** it to keep it in your library, which also copies its images in beside it ([Where the textures go](materials.md#where-the-textures-go)).

What is read:

- The four shading models material libraries use: **Standard Surface** (`standard_surface`), **OpenPBR** (`open_pbr_surface`), **glTF PBR** (`gltf_pbr`) and **USD Preview Surface** (`UsdPreviewSurface`). PoseStudio's material has the same layers — base, specular, coat, sheen, thin film, transmission, subsurface, emission — so the values carry over nearly one to one.
- Image files, with what the file says of each: which slot it belongs to (a color map, a roughness map, a normal map, a height map used as bump, a displacement map …), which **channel** of the image holds the value (a file that packs occlusion, roughness and metalness into the red, green and blue of one picture is read channel by channel, whether the file says so with a node of its own or with the input's `channels` attribute), a constant it is multiplied by, its tiling, and whether it is read **inverted** (one minus the image — a glossiness picture used as roughness).
- Files that are put together from parts: a document that includes others, which may include others in turn, and a material whose image file is named on the graph's interface rather than on the image itself.
- Images are looked for where the file says — relative to the `.mtlx` that names each image, including a document it includes — and, if they are not there, by name beside the imported file and in the library it lies in. A message says how many could not be found.

What is not: MaterialX can also describe a surface by a *procedure* — a noise, a brick pattern, one picture blended into another — and those have no single image PoseStudio could put in a slot. Such an input keeps its default, and after the material is applied a message lists what could not be carried over. A file whose materials use a shading model other than the four above is refused, with the model's name.

## Shader presets (.duf)

Content libraries in the native figure format ship surfaces as **shader presets**: one `.duf` file a surface — a metal, a fabric, a glaze, a glass — usually in a *Shader Presets* folder, each with a thumbnail beside it. A shader preset is not a figure and adds nothing to the scene: **its surface is put on an object you already have**, exactly as a [saved material](materials.md#saving-and-reusing-a-material) is.

1. Select the object and click the surface you want; the Materials tab shows which material that is.
2. Click **Import**, at the top right of the Materials tab beside **Save**, and pick the preset — or double-click it in the [Asset Manager](asset-manager.md), once the content library it lies in is one of your asset folders.

Each selected material takes the surface, all of them as one undo step: its values, and its texture maps in their slots. A preset stored compressed and one stored as plain text are read alike. From there it is a material like any other — adjust it in the Materials tab, and **Save** it to keep it in your Materials Library with an icon of its own.

What is read:

- Presets of the format's **standard physically-based surface shader** — the one figures' own surfaces use — in each of its three base mixing modes: metallicity / roughness, specular / glossiness, and weighted. PoseStudio's material is a metallic / roughness one, so the other two are converted to it.
- The shader's layers: the base, the top coat, metallic flakes, backscattering, refraction, translucency, emission, the thin film, normal, bump and displacement maps, the cutout, and the tiling.
- **Texture maps**, which a preset names relative to its content library. They are looked for under the library the preset lies in (the nearest folder above it that holds a `Runtime` or a `data` folder), then under your figure content folders and asset libraries, then by file name. A message says how many could not be found.
- **Partial presets.** Many packs include presets that change only part of a surface — *tile the maps six times*, *this bump map*, *this cutout*. Such a preset changes just what it names on each selected material as it already is, and leaves every other value and map alone. Apply the pack's surface first, then its partial presets on top.

A shader has layers PoseStudio's material has no exact equal for; each is brought in as the nearest thing the material does have:

| In the preset | Becomes |
|---|---|
| A plain clear top coat | The **Top Coat**, its index set from how much it reflects |
| A top coat that reflects strongly or in a color (a "specular layer", a glaze) | Merged into **Base Color**, **Metallic** and **Roughness** |
| Metallic flakes | A plain metallic share of the base — the sparkle of single flakes is not carried |
| A glossiness map | The **Roughness** map, read inverted |
| Backscattering (cloth's soft bloom) | **Sheen** |
| A solid that scatters the light it lets in (wax, jade) | **Subsurface**, in the volume's color |
| A light source's emission (a bulb, a fire) | **Emission** at the top of its range — lower it to taste |

When something could not be carried over exactly, a message after applying lists it.

What is not read:

- A preset made for **another shader** — a custom shader graph, an older renderer's surface. Its look lives in that shader's own code, not in values that could be carried over, so it is refused with a message.
- A **material preset** made for one figure's or one object's own named surfaces (it sets *Torso*, *Face*, *Lips* … all at once) is not a shader preset: it is read as the next section says, each surface on the material of its name.
- A partial preset whose settings have no single counterpart in a PoseStudio material (the size of metallic flakes, a coat's layering mode). The message names them.

Presets and their texture maps stay under the licence of the content they came from. A material you save from one copies those maps into your library, and an exported package carries them along — share such a material only if that licence allows it.

## Material presets (.duf)

A character's **look** — her skin, her eyes, her lips and nails, her makeup — usually comes as **material presets**: `.duf` files that set an object's named surfaces all at once (*Torso*, *Face*, *Lips*, *Irises* …). Content libraries put them beside the character, often in a *Materials* folder, one preset a look (a skin tone, a makeup, eye colors) and smaller ones that change a part (*Lips Red*, *Eyes Green*, *Nails Matte*). A clothing item or a hair comes with its own presets of its own surfaces too. A material preset adds nothing to the scene: **each of its surfaces is put on the material of that name of the object it is for**.

1. Import the figure or the object the preset is for — the base figure of its generation, or the character itself.
2. Pick the preset under **File → Import → .DUF (DUF File)**, or the Materials tab's **Import**, or double-click it in the [Asset Manager](asset-manager.md) once its content library is one of your asset folders.

What you get:

- **Every named surface on its material.** A material is found by its name, as written and then without regard to case. Each material takes what the preset sets for it — values, and texture maps in their slots — and keeps everything the preset does not set: its overlays, its smoothing, and the maps and values of a partial preset's other settings.
- **Partial presets** — a preset that changes only part of a look (*the lips red*, *the eyes this color*, *the nails glossy*) — change just that, on the materials as they already are. Apply the whole look first, then its partial presets on top.
- **The object it is for.** A preset goes to the **selected object** when that object has materials of its surfaces' names; otherwise to the object in the scene that has the most of them. A preset of only one surface that no object in the scene has a material of is put on the materials the Materials tab has selected, as a shader preset is.
- **Several objects at once.** A *hierarchical* material preset — one saved from a figure together with what she wore — carries the surfaces of each part by the part's name: her body's go to the figure, her eyelashes' to her eyelashes, her hair's to the hair she wears, her clothes' to those clothes where they are in the scene. A part that nothing in the scene is named after takes an object only where no other part of the preset took it, so a preset saved with clothes on never paints a clothing surface onto her skin.
- **One undo step.** **Ctrl+Z** takes the whole preset back — on every object it changed — and **Ctrl+Y** puts it back. Afterwards the object the preset changed is selected, so the Materials tab shows what it did.
- **Texture maps** are looked for as a shader preset's are: under the content library the preset lies in, then your figure content folders and asset libraries, then by file name. A map that is found nowhere leaves its slot **empty** (the preset said that slot has a map, and the material's old one is not it), and a message says how many could not be found. A character's look is a few dozen large maps, read at once on every core: expect a few seconds.

A message after applying names the surfaces no object in the scene has a material of — the parts of a figure the scene does not hold, often her eyebrows, or a clothing item she is not wearing — and says so if the preset holds only settings of another renderer's own (an older preset made for another engine), which change nothing here.

What a preset says is drawn as it says it. A character's own eyelash preset, for one, can give her lashes **shorter and lighter** than the base figure's: its cutout mask may have finer strands that fade to grey, and its opacity may be under 100 %. Raise the eyelashes' **Opacity** on the Materials tab, or choose another cutout map, if you want them stronger.

Not read: presets made for another shader (their look lives in that shader's code), and a material preset that names no surface at all. A material preset's own geometry choices — which of several texture layouts a surface uses — are not switched: a preset meant for another layout than the figure's own may put its maps a little off.

The presets and their maps stay under the licence of the content they came from.

## Gaussian splat scenes (.ply, .splat, .spz)

A Gaussian splat scene — a photographed place or person reconstructed as hundreds of thousands of soft, colored, translucent points — imports as a static object: **File → Import → .PLY / .SPLAT / .SPZ (Gaussian Splat)**, a double-click on the file in the Asset Manager, or the file on the command line. PoseStudio reads the `.ply` the reference 3D Gaussian Splatting trainers write (positions, scales, rotations, opacity and spherical-harmonic color up to degree 3), the compact `.splat`, and the compressed `.spz` (versions 1 to 3, the gzip layout most tools write today). A chunked `.ply`, an `.spz` of version 4 and a `.ksplat` are refused with a message naming them; export one of the three readable forms from your splat tool instead.

The scene is drawn as the trainers meant it: every splat sorted far to near for the current view and blended over what is behind it — in the same color space the training used, so the blend comes out as the photographs did — its color evaluated for the direction you look from, so highlights shift as you orbit. A splat smaller than a pixel keeps only the share of its pixel its size earns (the antialiased formulation's opacity compensation, applied to every scene), so a capture seen from a distance stays smooth instead of breaking into dark speckles. It keeps its photographed colors exactly, whatever the lighting dials say — a splat scene carries its own light, so the Environment tab's exposure, tonemap and lights leave it alone, and in the viewport it casts and receives no shadow (a render drops the figure's shadow onto its floor). Figures stand in it and in front of it as solid objects do: a figure between you and the scene hides that part of it, and a splat scene between you and the figure covers her — her skin's shading, specular and subsurface scattering stay her own underneath and never bleed into the capture. Her outline is smoothed against the capture itself, in every shading mode and in a headset: no line of the viewport's backdrop shows between her and what stands behind her.

A trained scene almost always comes out of its camera frame upside down, so PoseStudio turns it over on import; most captures then stand the way they were photographed, at their trained scale (a scene trained from phone video is usually roughly life-size). If yours stands wrong, select it and use the Properties tab's **Transform** group: Turn, Tilt and Roll set its orientation, Left-Right / Up-Down / Back-Forward place it, and **Scale** sizes it in percent of the size it was imported at, along each axis (see [The Properties Tab](properties.md#transform)). Seen from outside, a capture is selected by clicking on it — on the capture itself, wherever its splats cover the spot under the cursor, also with a figure standing close in front of it. A splat scene you are standing inside cannot be clicked — a click there goes to the figure in it — so select it from outside its extent or right after import (a selected scene wears the blue outline like any model), and remove it with Edit → Delete Selected Object.

Half a million splats sort in a few milliseconds when the camera moves; a scene of several million takes a moment per view change and a few hundred megabytes of graphics memory. Drawing them is the larger cost: a capture of half a million splats filling the viewport takes a laptop GPU several times longer than the figure does, so a large window on a lighter GPU orbits less smoothly with a capture loaded (in a headset, Preferences → VR → Splat scale draws them smaller; see [VR Mode](vr.md#quality)). A project (`.pss`) carries the scene by its file path and its placement.

A capture is part of a **render**, too: the figure is path traced into it, with her shadow on its floor — see [Gaussian splat scenes in a render](rendering.md#gaussian-splat-scenes-in-a-render).

## When the figure's data cannot be found

A preset only works together with its content folder — the folder that directly contains a `data` folder. PoseStudio finds it by walking up from the file you imported. Content is often split, though: a folder of character presets may not contain the `data` folder they refer to. Then the import stops with the message *"PoseStudio couldn't find the geometry and morph data for…"* and the button **Locate Content Folder…**:

1. Click **Locate Content Folder…** and pick the folder that directly contains the `data` folder for this figure.
2. PoseStudio retries the import at once with that folder, and remembers the folder if the import succeeds.

A folder that made an import work is remembered, so you only do this once per content folder; one that did not — a mis-click — is forgotten again. If you pick a folder without a `data` folder inside, PoseStudio says so (*No "data" Folder*) and tries it all the same; pick the right one if the import still fails. The remembered folders are used for every later import, after the folder the file itself is in.

## Import problems

| Message | What it means |
| --- | --- |
| *This file may be a pose, material, or other preset rather than a figure.* | The `.duf` does not describe a figure. Import the character preset. |
| *Material Preset Not Applied* | No object in the scene has a material named for any surface of the preset. Import the figure or object it is for first — see [Material presets](#material-presets-duf). |
| *The figure's geometry and morph data (its "data" folder) couldn't be found.* | Locate the content folder as described above. |
| *Could not import a character figure from… Details: …* | Something in the files could not be read; the details line names it. |
| *Could not import "….fbx"* | The file could not be read as FBX (a damaged file, or one in a version of the format the reader does not know), or it holds no mesh. The second line names the cause. |
| *Could not import "….glb"* / *"….gltf"* / *"….vrm"* | The file could not be read as glTF 2.0 (a glTF 1.0 file, malformed JSON, a damaged or cut-short file, a `.bin` or image it refers to that is missing beside it), it holds no triangle mesh, or it uses Draco / meshopt compression or requires Basis Universal textures. The second line names the cause. |
| *Could not import "….usd"* (or `.usda`, `.usdc`, `.usdz`) | The file could not be read as USD (a damaged file, a layer it references that is missing), or it holds no mesh. The second line names the cause. |
| *Could not import "….obj"* | The file could not be parsed, it holds no faces (vertices, lines or points alone), or it is a compressed (gzip) download saved under an `.obj` name, which has to be unpacked first. The second line names the cause — see [Static models](#static-models-obj). |
| *Could not import "….ply"* (or `.splat`, `.spz`) | The file is not a Gaussian splat scene PoseStudio reads — a plain point cloud, a chunked `.ply`, an `.spz` of version 4 — or it is damaged or cut short. The second line names the cause — see [Gaussian splat scenes](#gaussian-splat-scenes-ply-splat-spz). |

These messages are shown for an import you start while PoseStudio is up — from the File menu, by a double-click in a library, or by opening a project. A file handed over at start-up, on the command line, may be imported before the window is ready, and such an import shows no dialogs: if it fails, nothing appears and the reason is in the [log](troubleshooting.md#seeing-what-posestudio-is-doing), which names the reason of every failed import.

A materials preset a figure lists for one of its followers is applied to every follower it addresses by name, so eyelashes and tears that share one preset both receive their maps.
