# The tools: checks, harness, scripted runs, generators

Everything under `tools/` exists to find out whether PoseStudio still does what it did. None of
it ships in a package. There are four kinds of thing here:

| Kind | Where | Runs | Answers |
| --- | --- | --- | --- |
| **Check tools** | one folder each (table below) | by CTest, in seconds, with no window and no graphics device | "does this part of the engine still give the answers we wrote down?" |
| **The IK harness** | `ikharness/` | by CTest (its unit phases always; its figure phases with a skeleton dump) | "does a drag on the real posing loop still end where it ended?" |
| **In-app scripted runs** | `ikscripts/` | by hand or `run_all.sh`, in the real application | "does it still LOOK right?" — pictures, and numbers read off the running app |
| **Generators** | `assets/`, `materials/`, `luts/`, `splat/`, `enhance/`, `projectfile/` | by hand, once | the stand-in content the scripted runs load |

Numbers come from the first two, pictures from the third. A change to posing, shading or import
is not finished on numbers alone: read `ikscripts/README.md`.

## Running the checks

Build the project (`cmake --build build --config Release`); every tool is built with it. Then,
from the repository root:

```
ctest --test-dir build -C Release                                     everything
ctest --test-dir build -C Release -R overlay-check --output-on-failure   one test, with its lines
ctest --test-dir build -C Release -N                                  what there is, without running it
```

A tool can also be run by itself — `build/Release/PoseStudioOverlayCheck` — which is how you
read its output while working on it. Every tool:

- prints **one line a check**, `PASS <what>` or `FAIL <what>` (with what was measured after it,
  where the check says), and last `<n> checks, <m> failed` — **that line is how many checks a
  tool has**; nothing in this repository's prose repeats the number, because it changes with
  every round;
- **exits with the number of failed checks** (255 at most; and 1 for a run in which no check ran
  at all), so `0` is the only green;
- answers `--help` with its usage, and **refuses an argument it does not know** with the usage
  and exit code 2 — a mistyped mode never runs the checks and "passes";
- writes what it must write into **a folder of that run's own** under the OS temp directory and
  removes it when it ends; none touches your settings database, your library or your Documents.

The tools that link Qt (`asset-db-check`, `asset-store-check`, `script-link-check`,
`render-engine-check`, `enhance-protocol-check`, `enhance-model-check`, `enhance-stage-check`, `monitor-check`, `error-report-check`) need Qt's `bin` folder on `PATH` when started
by hand on Windows; under `ctest` that is arranged for them.

### Two tests may read "Skipped"

- **`ik-harness`** — the harness's figure phases need a skeleton dumped from an imported figure,
  which is a content vendor's rig and is not in the repository. Without one the test is reported
  Skipped (its unit phases still run, as `ik-harness-unit`). Make a dump by running the
  application once with `POSESTUDIO_DUMP_SKELETON=<file>` and a figure on the command line, and
  point the test at it with `POSESTUDIO_IK_SKELETON=<file>` in the environment `ctest` runs in.
  `ikharness/README.md` has the rest.
- **`render-engine-check`** — the render engine is an opt-in part of the build
  (`-DPOSESTUDIO_WITH_CYCLES=ON`). In a build without it there is nothing to check and the test
  is Skipped.

Skipped is not failed, and it is not passed either: before a change to the posing code or the
render bridge is called done, run the test that covers it for real.

## The check tools

Each is one small program, registered as one CTest test in `cmake/Tools.cmake`. It compiles the
few application sources it exercises (or links the library that holds them), makes its own
inputs in code — a sphere, a tiny image, a synthetic content library written into the temp
folder — and never reads content from your disk unless you start it in one of its report modes.

| CTest test | Program (`PoseStudio…`) | Folder | What it guards | Other modes |
| --- | --- | --- | --- | --- |
| `asset-db-check` | `AssetDbCheck` | `assetdb/` | the library browsers' data layer: collections, favorites, the registered libraries, the stock library's location, the settings database's schema and its migrations, a setting set to nothing stored as nothing, an isolated run's private database | |
| `asset-store-check` | `AssetStoreCheck` | `assetstore/` | where a saved asset's files live: collecting textures, finding them again, rename / duplicate / move / delete, packages (and the ones that must be refused) | |
| `backdrop-check` | `BackdropCheck` | `backdrop/` | the Color backdrop's fill (scene/backdropimage.h, the shader's twin): a solid color, a linear gradient at its angles — 180 color 1 at the top, 90 at the left, corner to corner through its centre whatever the frame's shape —, a radial one round on screen out to the farthest corner, the stops (a hard edge, crossed stops reversed), the blend in display values, the dither's size and mean, a moved centre, and the plate a render is laid over | |
| `enhance-protocol-check` | `EnhanceCheck` | `enhance/` | the AI Enhance helper's protocol and the application's backend for it, against the stand-in helper `PoseStudioEnhanceFake` (the real helper's command loop with a generation that only alters the picture): bad lines answered, a diffusion model with its text encoder and a whole checkpoint without one loaded, runs and their progress, the helper and its model kept, cancel, a crash, another protocol version, a mute or missing helper, the idle quit; THE LORAS — what a file's header says the layers it changes or holds are (`engines/enhance/modelfile`'s shapes: kohya and diffusers pairs, a convolution's, a full difference, a product kind whose layers are not known, a text encoder's layers left out, GGUF read in safetensors' order), a LoRA probed as a LoRA, a run's LoRAs refused when they are not a list, too many, too strong or not there, and handed to the generation at their weights | `--run <helper> <model files…> <input> <output> [<denoise>] [<prompt>] [lora=<file>[@<weight>]…]`: one real pass through the backend |
| `enhance-model-check` | `EnhanceModelCheck` | `enhance/` | the AI Enhance models: the Civitai pages of the AI Enhance tab (`civitailinks.h`: both addresses as the site writes them, the base models each family of model maps to and every one a name Civitai has); the manifest, families and override readers and every description shipped in `engines/enhance/models` (the negative prompt's guidance, `negativeCfg`, and the hand and foot close-ups, `closeups`, read and their mistakes refused); the model store over folders it writes, read by the stand-in helper (which files are models, which can run, what a diffusion-only file borrows, the probe cache, a helper that crashes or hangs on a file; ONE models folder laid out as ComfyUI's — the user's models in `checkpoints`, `diffusion_models` and `unet`, the LoRAs in `loras`, the standard model's files in the folders of their roles or at the top (as downloaded before the layout) and moved into place from there, a model file at the top listed as in no model folder, the standard files no user files, a file that is no model listed with its reason, a part a model's settings name not; THE LORAS — a LoRA's settings file read and its mistakes refused, the LoRAs listed with their names, trigger words and weights, which model each fits by the sizes of its layers (the standard model's diffusion file read for them once it is downloaded), the probe cache keeping a LoRA and its sizes and one of the version before read again; the downloader against an HTTP server in the check (each file into the folder of its role; resume by a retry and by a second start, a server without ranges, a redirect, a checksum or a size that differs, a 404, a timeout, a cancel, nothing in a scripted run) | `--download <manifest> <folder> [<stop after MB>]` (one real download, stopped and continued), `--list <helper> <models folder> [<more folders…>]` (the store over a real models folder, read as the application reads it, by a real helper, with the files at its top in no model folder, the LoRAs and which model each fits; writes nothing) |
| `enhance-stage-check` | `EnhanceStageCheck` | `enhance/` | the AI Enhance pass as a render's last step: the exposure keep on pictures it makes (a lift restored, detail kept, the alpha, no halo at a hard edge where a plain blur of the same correction leaves one, no ghost where the pass moved an edge); `--keep <render> <enhanced> <out> [first]` applies the keep (or the first one) to two files; and the stage run through the process's service with the stand-in helper over stand-in models (nothing runs until it is asked — a render handed over and a setting changed run nothing — then a run, the result's size and alpha, compare, another Strength run when asked with the last result shown meanwhile, asked again at the same settings no run, a job ended by another's and by a render starting, a run stopped (the Render window's Esc: the picture shown as it was, the earlier result kept), a model not downloaded, no helper; THE PROMPT — the model's own unless the settings give one, another prompt run with the last result standing in, a result kept with its prompt; THE NEGATIVE PROMPT — the model's own or the user's, handed to the helper, the guidance it takes on a model without one; THE CLOSE-UPS — the hands and feet found through a render's camera (`findRenderParts`: a part hidden behind another is no part, a see-through one hides nothing), each enlarged and run at its own denoise, laid back over that part's flesh alone with the rest of the picture untouched, a part too big for a close-up given none, none with the switch off, a stop during them keeping the whole picture's result; THE LORAS — a LoRA that fits the model handed to the helper at its weight and the result kept with it, one made for another model left out and named, the same LoRA in both slots going once, the LoRAs taken off giving the picture without them to the pixel; THE SEED — the settings' seed handed to the helper, a result kept with its seed, another seed another picture (also through the exposure keep), the seed back the first picture to the pixel, a seed out of range cut to it) | — |
| `environment-check` | `EnvironmentCheck` | `environment/` | the environment's reflection map (the PBR mode's prefiltered panorama): every rough mip held to the exact GGX lobe average, summed over every texel of the panorama, on panoramas it makes — a small bright sun high and low, a smooth sky — and no texel a hot dot; the mirror mip is the panorama itself; and a Radiance `.hdr` read as the render engine reads it (`radiancefile.h`: without stb_image's half step) | `--report <file.hdr>`: a real panorama, baked (timed) and held to the exact average at 15 % |
| `error-report-check` | `ErrorReportCheck` | `errors/` | what an error report may hold (`src/diagnostics/reportscrub.h`): paths taken out of a text in every form they come in (Windows, UNC, POSIX, `file:` addresses, quoted with spaces; the kind of file kept), the account's and the computer's names and e-mail addresses taken out, a text cut to its limit; the FINGERPRINT that groups reports (the same error with other numbers and other files is the same problem, another message or category another; a crash by its place in PoseStudio and Qt and by the NAMES of the system libraries above it, so another Windows build is the same crash); and the session's timings (`perflog.h`: an operation's count, total and longest, the slow frames, what is running now, from several threads at once) | |
| `displace-check` | `DisplaceCheck` | `displace/` | displacement in a render: subdivision, welding, the height's sampling, shared borders, normals | `--digest` |
| `figure-shape-check` | `FigureCheck` | `figurecheck/` | the native figure importer (`.duf` / `.dsf`): a character's shape, limits, scale, skin and materials, and the wearables loaded against her to be fitted onto her (her fit basis; each subdivided as its own file declares; her skeleton, her place on the floor; a preset of several parts; strand-based hair told apart; a wearable's smooth follow of a shaped figure, asked directly: a strand standing off her skin moves as one; and the clearance a wearable keeps — a cap modelled a fifth of a millimetre over the skull ends no nearer a shaped skull than that; and THE COVER — a coarse cap on a finely meshed dome, her skin bulging through its flat faces as fitted, lifted clear by the margin and given her weights and her corrective, a strand on it riding up with it; and THE PARTS A FILE HIDES — a hairstyle's alternative section switched off by its own node-visibility switch is left out of the import, and reported), on a synthetic library | `--report`, `--dump <preset> [content root…]`, `--wearable <figure> <wearable> [content root…]`: a real hair fitted onto a real figure, each zone read against her skin (how much lies within 1 cm and 3 mm of it, how much is inside her, how many of her vertices stand through it; `POSESTUDIO_WEARABLE_COVER_TRACE=1` for what the cover did, `FIGURECHECK_POKES=1` for where each poke is) |
| `fold-contact-check` | `FoldContactCheck` | `foldcontact/` | the flesh pressed at a folded knee or elbow: the frame, the press, the spread, the lips, the shading | `--hash` |
| `ground-sampler-check` | `GroundSamplerCheck` | `groundsampler/` | a model's surface on the CPU as posed: its lowest point (the Ground button), what a click's ray meets first, and how deep the body is under it — where the ray leaves the part it entered, and by whose skin (a joined pin's point dragged onto it) | |
| `gutter-check` | `GutterCheck` | `gutters/` | the import's gutter fill of a texture's unused background | |
| `hair-check` | `HairCheck` | `hair/` | THE HAIR (`src/viewport/scene/hair`, `hair.h` its map): the builder — six locks of cards round a head, half of them wavy and grown at different heights, every vertex bound within 5 mm of where its card lies along its lock, a lock's tip kept off the floor by its cards' spread, cards painted the other way round rooted by the head, cards whose texture runs at a slant across them read along their length (read by their rows, two and a half times too long); THE ROUNDING — a card modelled in a few straight pieces cut finer where it turns, its own points unmoved, a straight card left as it is; a bent lock's strands flowing (no step at a segment's middle); long hair that parts at 30 cm grouped into locks that each stay on one side; THE CHAINS — an avatar's twin tails and bang as a file's chains of bones give them, each tail a free guide the length of its strand, every vertex hanging from it where its ring lies with the head keeping the file's share, a vertex between two tails on both, the bang held whole, the chains numbered on after card hair's — and the motion on a figure made in the tool (a head, a neck, a torso, the shoulders, the floor): standing as imported the hair stands as modelled, and lying on her back and her side at every style hold, laid down from standing and with the head turned and stopped every chain COMES TO REST with no node in the floor, the head's skin or the body's; a pose that ARRIVES (a pose file, an Undo) is SETTLED, standing, on her back and on her side at every Style Hold and Weight, and the hair stays where the settle left it, clean and within 2 cm of where it comes to rest when left to hang; a crease narrower than the margins (THE PINCH) and a skin whose push flickers (the still ball) come to rest too; an upswept lock stands as modelled; the Weight and the Sway order the droop and the swing; THE HANG — long hair on a head bent far back, far forward and to the side falls until it hangs (a few degrees from it, where hair carried with the head's tilt reads 40 to 50), and at a Weight of 0 keeps the tilt; HAIR FALLS STRAIGHT DOWN — locks modelled leaning 25 degrees over a bust keep that lean, to the bit, while the bust is where it was, hang plumb once it has gone from under them or the head is bowed over it, lean again when it is back, a lock modelled rising is never turned down, and at a Weight of 0 the lean is kept; once the head has stopped the hair neither swings back nor travels far (the air's growing drag), what falls still falls at its own pace, and a segment squeezed to a stub puts no card in the floor; a zone with a texture coordinate that is no number is no card zone (and is read at once), a card is not cut past the size at which it would stop being read as one, and sleeping hair goes with a head that creeps slower than a tick's wake mark; BRAIDS (`check_braids.cpp`) — a hairstyle of TUBES made in the tool: a braid of three strands wound round each other is ONE rope, a braid in two pieces with a bead between them is one rope and the bead rides it, the tufts of cards at the braids' tips ride them and each rope is carried on through its tuft, two braids that meet at a parting stay two ropes rooted at the parting, a scarf wound round the head rides the head, a braid tucked under the scarf is a rope of its own, no vertex far from the head hangs from nothing, and with the head bowed 70 degrees every rope comes to rest unstretched and hangs; and a hairstyle on BONES of its own: a thin tube on a chain of eight bones is a rope, a thick tube whose bones are named for a braid is a rope, a loose pigtail of cards as thick with no such name is none, a stub of two bones and a fork are none, and every vertex of a rope is bound to its rope | `--trace <scenario>`: one scenario tick by tick; `--digest`: a hash of everything the builder makes and every scenario's nodes, tick by tick — the same before and after a change of the hair's code says it moved nothing; `--bench`: what a tick of the motion costs (120 locks, 2,800 nodes, a head that nods and turns: microseconds a tick at the default, at a Weight of 0, at a Sway of 0.5, and asleep) — run before and after a change meant to make it cheaper |
| `import-check` | `ImportCheck` | `importcheck/` | the model readers — OBJ, glTF / GLB / VRM, FBX, USD, Gaussian splats — and what they share, on files the tool writes, sound and damaged | `--digest <file>…` |
| `material-file-check` | `MaterialFileCheck` | `materialfile/` | the saved material (`.psm`), the material's JSON codec value by value, and the ball a material's icon is drawn on | |
| `material-preset-check` | `MaterialPresetCheck` | `materialpreset/` | a content library's material preset — an object's named surfaces, plain or hierarchical — read surface by surface: the values and maps each sets, a partial preset's alone, a definition in another file, the nodes of a hierarchical one, what is refused | `--report <file or folder> [--root <content root>] [--surfaces]` |
| `materialx-check` | `MaterialXCheck` | `materialx/` | the MaterialX reader | `--report`, `--report-all <file>…` |
| `length-units-check` | `LengthUnitsCheck` | `lengthunits/` | the Properties tab's lengths (`scene/lengthunits.h`): a length shown in Metric, Imperial (to a tenth of an inch, rounded before it is split into feet and inches) and PoseStudio Units, and read back from text in any unit — `cm`, `mm`, `m`, `km`, `in` / `"`, `ft` / `'`, `5' 11"`, `psu` — a bare number in the units shown, and what is refused | |
| `monitor-check` | `MonitorCheck` | `monitor/` | the Render window's Performance tab below its widgets (`src/render/monitor`): Windows' graphics counter names read and put together per card and per process (a card as busy as its busiest engine, never the engines summed; a card's memory its own instance's, a process's that process's), Windows' power and disk counters (the processor's power its package's meter alone; the disks as busy as the busiest, not their mean), Linux's `/proc` files, the readings kept (the newest N in order, the marks), THE TIME THE GRAPHS SHOW (`resourceSpanShown`: from a little before the last run began until now, a render and the AI pass right after it one run, the last minute with no run, never a sliver, no further back than the readings kept), THE SAMPLER'S THREAD over the stand-in computer (`POSESTUDIO_MONITOR_FAKE`: readings in order, the cards told once, stopped and started again), and THIS COMPUTER READ FOR REAL (every number in its range, this process found, a reading cheap — which numbers a machine gives is its own: a build server has no graphics card) | `--watch [seconds]` prints this computer's readings as they come, with what each cost |
| `outline-check` | `OutlineCheck` | `outline/` | the Scene panel's data rules (`scene/sceneoutline.h`): the first collection, collections side by side (none in another), hidden by its collection — in the viewport and in a render separately —, a removed collection's contents going to the first, the third switch (unselectable: its own or its collection's), names, a damaged list made sound | |
| `primitive-check` | `PrimitiveCheck` | `primitives/` | the Create menu's shapes (`scene/primitives.h`): each of the ten finite, sized as documented, standing on the floor, its normals unit and pointing out (up from a plane, into the room from a cyclorama), its triangles wound to agree with them, UVs in 0..1, no triangle without area, a closed shape closed; a cyclorama's floor and walls where they are said to be; the names, keys and project sources | |
| `overlay-check` | `OverlayCheck` | `overlay/` | the overlay compositor: blends, adjustments, placement, relief, masks, metal | |
| `project-file-check` | `ProjectFileCheck` | `projectfile/` | the `.pss` project and the `.pose` file: round trips (the hair attached to a figure among them, each with its material edits; the scene's cameras and the views' places; the post processing — every number, the five colors, the grain's switch and the LUT's file; the Scene panel's collections with each object's name, place and three switches), refusals, how both are saved | `--keep <folder>` |
| `render-engine-check` | `RenderCheck` | `rendercheck/` | the render engine through its plugin interface, on the processor (among its checks: the backdrop seen through forty clear surfaces in a row — the engine's limit of clear surfaces a ray passes, 16 as it came, left dense hair black; and a camera's lens: depth of field, a shift, a field of view given for the picture's larger side) | `--list`, `--device <text>`, `--out <png>`, `--engine <folder>` |
| `script-link-check` | `ScriptLinkCheck` | `scriptlink/` | where a content library's script link leads, and what is never followed | `--follow <script> [content root…]` |
| `shader-preset-check` | `ShaderPresetCheck` | `shaderpreset/` | a content library's one-surface shader preset read as a material | `--report`, `--report-all <file or folder> [--root <content root>]` |
| `smoothing-check` | `SmoothingCheck` | `smoothing/` | smoothing by angle, and the import's rule for a faceted file | |
| `splat-composite-check` | `SplatCompositeCheck` | `splatcomposite/` | a render composited into a Gaussian splat capture | |
| `camera-look-check` | `CameraLookCheck` | `cameralook/` | THE PICTURE'S LOOK (`src/viewport/scene/cameralook`, the processor's twin of `composite.frag`'s lens block: a camera's white balance and fisheye with the scene's post processing, `scene/postsettings.h`): no look changes nothing; a look is the camera's share with the post processing, and a view of the viewport's own wears the post processing alone; the white balance (neutral at 5500 K to the bit, a tungsten setting blue, a shade setting warm, the luminance kept, the tint, the presets); the vignette; barrel and pincushion distortion and their round trip; the fisheye's formula, its image circle and its empty surround (a supersampled matte's circle has no dark rim); chromatic aberration and softness; the flare (none from a picture with nothing bright in it, ghosts across the middle); THE GRADE (`check_grade.cpp`: exposure in stops; brightness, contrast, the four tonal ranges, saturation, vibrance and hue on a display value; the three tints; the `.cube` reader — its sizes, domains, comments and refusals — the lookup and the stock tables; the grade through the tone curve on whole pictures), IMAGE ENHANCEMENT (sharpening and its radius, texture, clarity, each leaving a flat picture alone and a silhouette without a black or white line; dehaze), THE GLOW (the bloom's softness and tint, halation), FILM GRAIN (it roughens a flat picture and keeps its light, the same grain every time, coarser at a larger Grain Size, its roughness, a grain per color, the same look at 1080 and at 4K, left out of the supersampled half of a Cartoon picture) and BLOOM (the processor's twin of the viewport's passes: nothing under the threshold glows, a larger radius carries the glow further, the pass scales of `util/bloompasses.h`, the same reach at 1080 and at 4K); the two halves a transparent Cartoon render applies the look in; and the camera's arithmetic (exposure modes, the automatic shutter, the limits) | |
| `toon-map-check` | `ToonMapCheck` | `toonmap/` | the cartoon map: a texture redrawn in flat areas, an eye's map | `--bake …` |
| `zone-class-check` | `ZoneClassCheck` | `zoneclass/` | what the cartoon renderer takes a material zone for, from its name: an eye's parts, an outlined feature, lashes, a brow | |
| `manual-check` | `manual/check_manual.py` (Python) | `manual/` | the user manual: its contents file, links, anchors, and menu entries no page mentions | |
| `ik-harness`, `ik-harness-unit` | `IkHarness` | `ikharness/` | see below | `<dump>`, `--only`, `--list`, `--custom`, `--verbose` |

Each tool's file comment says what it checks in full, and `--help` prints its modes. The report
and digest modes are not checks: `--report` reads a real file of yours and prints what the
reader makes of it (the first thing to run when an import looks wrong), and `--digest` /
`--dump` / `--hash` / `--report-all` print everything at full precision so that **two builds can
be compared line for line** — the instrument for a change that must not change results.

## The IK harness

`PoseStudioIkHarness` drives the application's own posing loop — the same object code, through
the same cursor filter and tick order as the viewport — on a dumped skeleton, and gates what it
measures. Its rows carry values and limits, so it has a report format of its own and does not
use the check tools' shared header. `ikharness/README.md` describes its phases, its options and
the character sweep under `ikharness/sweep/`.

## The in-app scripted runs

`ikscripts/` holds scripts the real application runs when started with
`POSESTUDIO_IK_SCRIPT=<file>`: they click, drag, set dials, change materials, render, save
pictures of the viewport and assert on numbers read off the running program. `run.sh` runs one
and lays its pictures out on a contact sheet; `run_all.sh` runs the folder as a suite and
compares every picture with a reference; `run_extra.sh` runs the scripts of the subfolders
(materials, library, soft body, splats, render, hair), making the stand-in content they load with the
generators below. They need a figure preset of your own (figures are not in the repository) and
a graphics device. `ikscripts/README.md` is the command reference.
`vr/validate_vr.ps1` does the same for VR Mode under the Vulkan validation layer, with a headset
connected.

## The generators

Python scripts that write the stand-in content the scripted runs load — nothing here is
anyone's product, and their output is not committed, except the two stock generators', which
write into `resources/assets`:

| Script | Writes | Read by |
| --- | --- | --- |
| `assets/make_test_library.py` | a stand-in Materials library (folders of saved materials with their thumbnails) and a model to start on | `ikscripts/library/*.txt` |
| `materials/make_test_assets.py` | cubes, spheres, a wall, maps and overlays for every material feature; a shader-preset library | `ikscripts/materials/*.txt`, `ikscripts/render/*.txt` |
| `materials/make_smoothing_assets.py` | faceted and smooth test meshes | `ikscripts/materials/smoothing.txt` |
| `materials/make_stock_materials.py` | the stock materials of the built-in library, by driving the application (needs the render engine for the icons) | — (its output is `resources/assets/Materials`) |
| `luts/make_stock_luts.py` | the stock color LUTs of the built-in library: thirteen `.cube` tables (25 points a side), each from a formula in the script, and their `license.txt` (CC0). `python tools/luts/make_stock_luts.py [<folder>] [--size N]` | — (its output is `resources/assets/LUTs/PoseStudio`; `check_post.txt` and `render/post.txt` pick *Sepia*, *Teal and Orange* and *Black and White* by name) |
| `splat/make_test_scene.py` | a small synthetic Gaussian splat scene | `ikscripts/render/splats.txt`, `ikscripts/splats/*.txt` |
| `splat/make_test_capture.py` | a large synthetic capture of a standing person, for timing | performance runs by hand |
| `enhance/make_standin_models.py` | stand-in AI Enhance models (a description and files of a few bytes) that the test helper `PoseStudioEnhanceFake` runs | `ikscripts/render/enhance.txt` |
| `projectfile/make_backdrop_projects.py` | project files of the Image backdrop whose picture has moved, is missing, or was never chosen | `ikscripts/render/backdrop.txt` |

## Error reports: reading them, and testing the path

Two Python scripts in `tools/errors/` (standard library only), neither of them a check:

- **`errors.py`** reads the error reports users' copies have sent, from the server's `/errors` page (`server/errors/README.md`). It is what a developer — or an assistant working in the editor — uses to see what is going wrong in the field and to close a problem once it is fixed. The token is read from the environment variable `POSESTUDIO_ERRORS_TOKEN` (or `--token-file`); it is never written into the repository.

  ```
  python tools/errors/errors.py list                          the open problems, the newest first
  python tools/errors/errors.py list --kind crash --sort reports
  python tools/errors/errors.py show <fingerprint>            one problem: its reports, systems, log tail
  python tools/errors/errors.py show <fingerprint> --map build/Release/PoseStudio.map
  python tools/errors/errors.py stats                         counts by kind, version, system, card
  python tools/errors/errors.py mark <fingerprint> fixed --in 0.6.3 --note "what was wrong"
  ```

  `--map` turns a crash's `PoseStudio.exe+0x…` frames into function names. It needs the linker map of THE BUILD THAT CRASHED: the release workflow keeps each release's as the artifact `PoseStudio-symbols-<version>`; a local Release build writes `build/Release/PoseStudio.map`. `--json` prints what the server answered, for a tool. A problem marked fixed in a version opens again by itself when a later version reports it.
- **`mock_server.py`** is a stand-in for the server on this computer: it verifies a report's signature as `report.php` does, keeps what it receives as files, and answers `errors.py`. With it the whole path can be tried from a local build, which has no key and sends only to a local address:

  ```
  python tools/errors/mock_server.py --port 8766 --out <folder>
  POSESTUDIO_REPORT_URL=http://127.0.0.1:8766/report POSESTUDIO_REPORT_CONSENT=1 \
      POSESTUDIO_REPORT_TEST=crash build/Release/PoseStudio.exe      (start it a second time: the crash is reported)
  POSESTUDIO_ERRORS_TOKEN=test-token python tools/errors/errors.py --url http://127.0.0.1:8766/errors list
  ```

  `POSESTUDIO_REPORT_TEST` takes `error`, `failure`, `critical`, `crash`, `throw`, `abort` or `hang`; `POSESTUDIO_DIAG_DIR=<folder>` keeps that run's log and reports out of your own. The stand-in is a test double: the PHP files are the server.

## Writing a check

**Add it to the tool whose subject it is.** A check is one call:

```cpp
#include "checktool.h"          // tools/common, on every tool's include path
using checktool::check;

check(result == expected, "what must be true, as a sentence");
check(error < 0.01f, "the seam stays closed", "worst gap " + std::to_string(error));   // what was measured
```

`tools/common/checktool.h` is the whole framework, and its file comment is the reference:
`check`, `section` (a heading), `note` (a line for the reader that decides nothing), `nearly`,
`TempDir` (the run's own folder), `writeFile` (a file that cannot be written is a failed check),
`argumentsExit` (first thing in `main`), `finish` (last thing in `main`), and `sideBySide` for a
tool whose groups of checks are slow and independent (its lines and its count stay in one order;
`POSESTUDIO_CHECK_SERIAL=1` in the environment runs such groups in turn, for when a crash must
say which check it was in). The engine's own parallel loops inside a tool
(`src/viewport/util/parallelfor.h`) run over one pool of threads, as in the application:
`POSESTUDIO_PARALLEL_SPAWN=1` runs them the old way, each call starting and joining its own
threads — the A/B when a tool's result differs or it does not end — and
`POSESTUDIO_PARALLEL_TRACE=1` prints the pool's counts when the tool ends. Beside it: `checktool_qt.h` for the tools
that link Qt, `checktool_gzip.h` for the ones that write compressed files, and
`materialvalues.h`, a material with every value set, shared by the two tools that check the
material codec.

The rules, each of which is here because a check once broke it:

1. **A check must fail on the code without the thing it guards.** Before you commit it, break
   the code it is about — delete the line, swap the two arguments — build, and see `FAIL`. A
   check that passes either way is a comment that costs build time. Say in the commit how you
   saw it fail.
2. **Assert the setup before an absence.** "The hostile file was not written" passes just as
   well when the archive could not be built at all. Check that the thing you set up is there,
   then that the outcome is not.
3. **Compare against something independent.** A reference made by the code under test agrees
   with it whatever it does. Work the expected value out by hand, or from another construction
   (real geometry for what a normal map should look like).
4. **Make your own inputs, in code.** No file of a content vendor, no file of yours, no path of
   the machine: a check that needs something from your disk fails on everyone else's. The
   figure and material formats are exercised on synthetic files the tools write themselves.
5. **Nothing of the machine in the outcome.** Take the application's environment levers out of
   the run where they could reach your code (`checktool::unsetEnvironment`), write only inside
   the run's `TempDir`, and never fall through to a real folder when the sandbox could not be
   made — return instead.
6. **Initialise what you compare,** and test shapes that are not the easy one: an image that is
   not square, a limb that does not lie along an axis, a count that is not a multiple of three.
7. **Say what was measured** in the check's detail or a `note`, so that a gate that fails on
   another machine says by how much.
8. **Do not time things** unless time is the subject; a busy machine fails such a check. Pin
   the behaviour that makes it fast instead.

## Adding a tool

A new subject gets a folder and one call in `cmake/Tools.cmake`:

```cmake
posestudio_check_tool(PoseStudioThingCheck thing-check
    SOURCES   tools/thing/check_thing.cpp
              src/viewport/scene/thing.cpp        # the application sources it exercises
    INCLUDES  src/viewport/scene
    LIBRARIES posestudio_glm)                     # GLM's include path and the project's GLM settings
```

- Keep it small in what it links. Most tools are std + GLM; link Qt only to test Qt code. The
  less a tool needs, the more machines it runs on and the faster it builds.
- Start the file with the three-line license notice every code file carries, then a file
  comment that says what is checked and names the CTest test.
- `main` is: `argumentsExit` → the check functions → `return checktool::finish();`.
- Name the test `<subject>-check` and the program `PoseStudio<Subject>Check`.
- Add its row to the table above, and — if it guards something a user can see — say in
  `.github/CONTRIBUTING.md`'s terms what a contributor must run before sending a change to that
  part.
