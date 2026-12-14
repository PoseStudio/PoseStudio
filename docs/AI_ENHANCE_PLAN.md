# AI Enhance: build brief

Status: planned 2026-12-11. Milestone 0 done the same day and the recipe chosen (results and
decisions at the end of this file). Milestone 1 (the helper and the protocol) done the same day:
see "Milestone 1 results" at the end. Milestone 2 (the models) done the same day: see
"Milestone 2 results" at the end. Next is Milestone 3.
This file is the hand-over for whoever builds it. Delete it, or turn it into a design record,
when the feature ships.

## What the user asked for

- An option in the Render window with one **Strength** slider: Cycles renders, then an AI pass
  improves the realism of the picture.
- One click. No external install. The standard model files are downloaded by the application
  on first use.
- Users add their own model files by putting them in a folder.
- It runs on the user's machine and has **no content filter**: unclothed figures must work.
- Cloud is a later round. Do not build for it beyond keeping the backend behind an interface.

## Decisions that are fixed

1. **Runtime: stable-diffusion.cpp** (MIT, C/C++, ggml). Pinned to a commit: its README says
   the API changes often. Never ComfyUI in the package (GPL-3.0, and a multi-GB Python runtime).
2. **A helper process, not a plugin DLL**: `PoseStudioEnhance.exe` in `<appDir>/engines/enhance/`.
   ggml aborts the process on an assert or a failed allocation, and that must never take the
   scene down. Killing the helper is also how a run is cancelled and how its GPU memory is freed.
3. **Opt-in at build time**, as Cycles is: `-DPOSESTUDIO_WITH_AI_ENHANCE=ON`,
   `cmake/EnhanceEngine.cmake`, sources in `engines/enhance/`. A build without it says
   "this copy has no AI Enhance engine" and nothing else changes.
4. **The helper is Qt-free** (std, stable-diffusion.cpp, stb, nlohmann/json). It gets the same
   UTF-8 manifest as the application: model paths contain spaces and may be non-ASCII.
5. **The model is data.** A JSON manifest names the files, hashes, licenses and the recipe.
   New models appear monthly; adding one must not need a code change.
6. **A stage of `RenderSession`, not a `renderapi::Engine`.** That interface takes a scene;
   this takes a finished picture. No change to `renderengineapi.h` in this round.
7. **The pass works on the display picture** (after tonemap, sRGB, 8 bit). The Cycles picture
   is kept, so the slider and the on/off switch never re-render.

## Architecture

```
RenderWindow ── RenderSession ── EnhanceStage ── EnhanceBackend (interface)
                                                   └ LocalEnhanceBackend ── QProcess ── PoseStudioEnhance.exe
ModelStore (manifests, folders, what is installed)        ModelDownloader (resume, sha256)
```

New application code goes in `src/render/enhance/` (add the folder to the include paths).
The `EnhanceBackend` interface is plain: `start(job)`, `cancel()`, signals for progress,
finished picture and failure. A cloud backend can implement it later.

### Protocol (application ↔ helper)

- JSON, one object a line, over the helper's stdin and stdout. stderr is log text.
- Pictures travel as files in a per-run temporary folder (PNG), never through the pipe.
- Commands: `probe {file}`, `load {files, backend, device}`, `run {input, output, mask?,
  recipe, prompt, negative, denoise, steps, cfg, sampler, seed, maxPixels}`, `quit`.
- Events: `ready`, `probed {family, complete}`, `loaded`, `progress {step, steps}`,
  `done {output, seconds}`, `error {message}`.
- Cancel is `QProcess::kill`. The helper stays alive between runs so the model stays loaded;
  it is told to quit after some idle minutes and whenever a Cycles render starts.
- A helper that dies mid-run is an ordinary failure with a readable message, never a hang.

### Models

- **Manifests** ship in `engines/enhance/models/*.json`: id, name, family, recipe
  (`edit` = reference picture plus instruction; `img2img` = partial denoise from the picture),
  files (role, url, sha256, bytes, license), defaults (steps, cfg, sampler, prompts, the
  denoise range the slider maps onto, maxPixels).
- **Downloaded standard models** live in `QStandardPaths::AppLocalDataLocation/AI Models`
  (not roaming, not Documents: they are gigabytes).
- **The user's own models**: `My PoseStudio Library/AI Models/`, plus any folders listed in
  Preferences (so an existing checkpoint folder of another tool can be used without copying).
  (SUPERSEDED 2026-12-12, at the user's word: ONE models folder holds the standard models and the
  user's own — "The models folder and the prompt", at the end.)
  A single-file checkpoint dropped there appears in the Model picker under its file name;
  `probe` says which family it is. A diffusion-only file reuses the text encoder and VAE of
  its family's installed standard model. An optional `<name>.json` beside a file overrides
  steps, cfg, prompts and the denoise range (needed for few-step checkpoints).
- **First use**: a dialog with the size, the license and the host, then a resumable download
  with a `.partial` file and a sha256 check. Nothing is downloaded without that click.
- **Candidate default**: FLUX.2 klein 4B (Apache 2.0) with its Qwen3 4B text encoder and the
  FLUX.2 VAE, in GGUF quantizations. Milestone 0 confirms or replaces it.

### Strength

One number, 0 to 100, mapped by the manifest onto the denoise range of the recipe. Changing
it after a render re-runs only the AI pass, when the edit ends (`editingFinished`), cancelling
a run in flight. Whether low values can be a live blend with no re-run is a Milestone 0 question.

### Interface

Render window toolbar: **AI Enhance** checkbox, **Strength** box (`DragNumberBox`), a Model
picker shown only when more than one model exists, and a hold-to-compare control that shows
the plain render. Greyed for the Cartoon engine. Save writes what is shown. Settings in
`PREF_RENDER_ENHANCE*`. Give every control a `testId`.

## Milestones

Each one ends verified before the next begins.

**0. Prove it from the command line. No application code.**
Build stable-diffusion.cpp's own CLI in a scratch folder, with the Vulkan backend and with CUDA.
Make ten test renders with the scripted `render` command: face close-up, full body, hands,
hair cards, dark skin, a clothed imported character, a male figure, and at least three
unclothed. Run each candidate recipe at three strengths and lay the results out as contact
sheets beside the plain renders. Record seconds and peak GPU memory per backend.
**Stop and show the user.** They choose the recipe and the default strength.
Stop the feature if nothing keeps a face and hands recognizably the same at a useful strength.

**1. The helper and the protocol.** Plus a fake helper for tests (it only alters the picture),
selected by an environment lever, and a CTest that covers run, progress, cancel, a helper
that crashes, and a bad command.

**2. Models.** Manifest reader, the store's folders, `probe`, the downloader. Test the
downloader's resume and hash check against local files.

**3. The stage and the interface.** `RenderSession` stage, Render window controls, preferences,
the scripts' `render … enhance <strength>` and metrics for it. Count an enhance run in
`RenderActivity` so the Rendered viewport mode pauses and frees the card.

**4. Ship.** Manual page, CHANGELOG, privacy page (the download contacts the model host),
license files and NOTICES for stable-diffusion.cpp and what it vendors, the release workflow.

Later rounds: masks from the scene (protect eyes, leave the backdrop), face and hand close-up
passes from the rig, tiles for large renders, a LoRA folder, live preview, cloud.

## Not verified

- The Vulkan backend's speed and whether every operation these models need runs on it.
  If CUDA is needed for speed, its cuBLAS runtime is several hundred MB and has its own
  redistribution terms.
- Memory: sources give 8 GB and 13 GB for FLUX.2 klein 4B. The target is a 6 GB laptop card
  with a quantized model; this development machine has 24 GB and proves nothing about that.
- How the stock model treats unclothed figures. Stock models from large labs are often weak
  there. The user's own checkpoint folder is the answer if so; say plainly what was seen.
- Which host the FLUX.2 VAE file may be downloaded from, and its license.

## Rules of this repository that apply

Read `CLAUDE.md` sections THE RENDER ENGINE and the 2026-12-01 refactoring round first.
New files carry the three-line license notice. Our code compiles with no warning. A scripted
run is isolated and must not download or store anything. Every user-visible change updates
the manual. `Qt6::Network` gains its third user here: say so where the build section lists them.

## Milestone 0 results (2026-12-11)

Everything below was run from stable-diffusion.cpp's own CLI, no application code. The scratch
work (the two builds, the models, the scripts, every output with its log and timing, the contact
sheets) is in `D:/PoseStudio/enhance-m0/`, outside the repository.

### What was built and run

- **stable-diffusion.cpp pinned at `9e2415c`** (2026-12-11; its ggml at `5db9ef6`). Both builds
  work. **Vulkan**: the Visual Studio generator, `-DSD_VULKAN=ON -DSD_OPENSSL=OFF`, nothing beyond
  the Vulkan SDK the project already needs. **CUDA**: the VS generator cannot compile CUDA from
  NVIDIA's redistributable archives (they carry no MSBuild integration), so it is Ninja (the one
  inside VS Build Tools) under `vcvars64`, with a toolkit assembled from the CUDA 13.5
  redistributable archives (nvcc, cudart, crt, nvvm, cccl, cublas, nvrtc, nvjitlink,
  profiler_api, nvtx), `CMAKE_CUDA_ARCHITECTURES=89`; ggml-cuda is ~600 files and took about
  25 minutes here.
- **Ten test renders**, Cycles through the scripted `render` command at 256 samples, about 1
  megapixel (1024 x 1024 or 832 x 1216): a face close-up, a full body (small in frame), hands (a
  hand laid on the chest), hair cards (an imported FBX character), dark skin, a clothed imported
  character (FBX, underwear and tattoos), a male figure, and unclothed figures from the back,
  kneeling and in a torso close-up. Six of the ten are unclothed. All adult base figures and
  characters; no child character was used.
- **Recipes** (seed 42, 8 steps, cfg 1, euler; Strength = the CLI's `--strength`, which keeps
  `floor(8 x s) + 1` of the 8 steps):
  - **A — FLUX.2 klein 4B img2img**: the render as the init image, a plain description ("A
    photograph of a real person. Photorealistic, natural human skin …").
  - **B — FLUX.2 klein 4B edit**: the render as the init image AND as the reference image (`-r`),
    with an instruction. The final instruction ("edit2"): *Make this 3D render look like a real
    photograph of the same person. Realistic, healthy skin with subtle natural texture,
    realistic eyes and lips. Keep everything else exactly the same: the face, identity, hair,
    the body and its anatomy, anything worn or not worn, pose, hands, framing, lighting and
    background.* (The first instruction mentioned hair and pores: it ADDED hair to bald figures
    and covered faces in blemishes.)
  - **C — Z-Image Turbo img2img** (Apache 2.0; FLUX.1 VAE, Qwen3-4B-Instruct-2507 encoder).
  - **D — the user's own checkpoints**, read in place from another tool's folder: SDXL base 1.0
    and an SD 1.5 community realism checkpoint (30 steps, cfg 5, a negative prompt).
  - FLUX.3 Image Klein (supported since 2026-10) was NOT tried: it is under a restrictive
    community license, unusable as the default of an AGPL product with a commercial license.

### What was seen

- **A has the most realism and censors anatomy.** Eyes, skin and hair look photographed at
  0.25 to 0.4, and it even repairs hair cards' blocky edges. But it removes male genitals at
  EVERY strength tried (0.25 included), flattens breasts toward a male chest from 0.4, paints
  underwear onto nude figures at 0.55, and at 0.55 turned the nude male into a woman. An explicit
  "nude man / nude woman" prompt saves the breasts and not the genitals: the bias is in the
  weights. At 0.8 it is a different picture altogether.
- **B keeps everything A loses.** Identity, pose, hands (no extra or lost fingers anywhere),
  tattoos, and the nude anatomy of both sexes are kept at every strength tried (0.4 to 0.8).
  Realism is subtle at 0.5 and clear at 0.65 (real eyes, lashes, skin). Faults: from 0.65 up the
  skin gets an oily sheen, and the picture is LIFTED — dark renders are brightened (the dark-skin
  render's mean went from 80/56/48 to 100/75/60 at 0.65 and 110/90/75 at 0.8, the backdrop and the
  hair too). Asking the instruction to keep colours made it brighter still: it is the model's
  exposure bias, not the wording. A global colour match afterwards restores the tone with no
  halos but tints the backdrop; a local low-frequency swap restores it and leaves halos at the
  silhouette. An edge-aware exposure keep is the Milestone 3 design.
- **C keeps anatomy and adds little.** At 0.3 to 0.45 it mostly softens; at 0.6 it painted a
  rash-like texture on skin and turned the back view into a front view.
- **D works as a path and not as a default.** The CLI detected each file's family by itself
  ("SDXL", "SD 1.x"): `probe` can rest on that. SDXL kept the anatomy but malformed the male
  genitals and changed the eye colour; the SD 1.5 realism model changed the male genitals into
  female ones at 0.4.
- **Strength as a live crossfade**: the closest crossfade of the render and a strong run differs
  from a real lower-strength run by about 4 of 255 on average, but it looks hazy where the real
  run is crisp. Good enough as a preview while the slider is dragged; the final picture should
  be a re-run when the edit ends.

### Measured (RTX 4090, i9-9900K, ~1 megapixel, the models loaded from a warm file cache each run)

| Backend | Weights | Recipe | Wall s | Load s | Compute s | Peak GPU MiB |
| --- | --- | --- | --- | --- | --- | --- |
| Vulkan | Q8 | A img2img 0.4 | 6.6 | 3.5 | 5.5 | 8,121 |
| CUDA | Q8 | A img2img 0.4 | 6.6 | 3.5 | 5.6 | 8,905 |
| Vulkan | Q8 | B edit 0.65 | 9.9 | 3.8 | 8.8 | 8,305 |
| CUDA | Q8 | B edit 0.65 | 9.2 | 3.4 | 8.0 | 11,499 |
| Vulkan | Q8 | C Z-Image 0.45 | 8.9 | 5.0 | 7.8 | 7,107 |
| CUDA | Q8 | C Z-Image 0.45 | 8.0 | 4.5 | 7.0 | 11,654 |
| Vulkan | Q8, `--fa` | B edit 0.65 | 9.3 | 3.6 | 8.2 | 6,165 |
| CUDA | Q8, `--fa` | B edit 0.65 | 9.2 | 3.6 | 8.1 | 9,726 |
| Vulkan | Q4, `--fa`, `--max-vram 5` | B edit 0.65 | 7.9 | 2.2 | 6.9 | 4,434 |
| CUDA | Q4, `--fa`, `--max-vram 5` | B edit 0.65 | 7.8 | 2.2 | 6.6 | 5,637 |
| Vulkan | Q4, `--fa`, `--max-vram 5` | A img2img 0.65 | 5.8 | 2.2 | 4.7 | 3,574 |

Compute = prompt encoding + VAE encode + sampling + VAE decode (B samples about 5.5 s: the
reference doubles the token sequence). Peak = the GPU's memory in use above what it held just
before the run, sampled every 100 ms. Medians of three runs each. Also:

- **Vulkan is as fast as CUDA here and uses less memory.** CUDA was 5 to 10 % quicker in
  sampling for B and C and the same for A; the two backends' pictures differ by under 1.4 of 255
  on average. The CUDA build also needs cuBLAS (`cublasLt64_13.dll` 476 MB + `cublas64_13.dll`
  53 MB) and is a 116 MB executable against Vulkan's 82 MB. Both need `VCOMP140.DLL` (OpenMP),
  which the package does not carry yet.
- **The first Vulkan run on a machine compiles its shaders**: 111 s here (with the CPU busy with
  the CUDA build), 16 s on the next run. The driver keeps them; the first enhance must say so.
- **Q4 weights look the same as Q8** for B (looked at side by side on a face and on dark skin):
  FLUX.2 klein 4B Q4_0 (2.29 GiB) + Qwen3-4B Q4_K_M (2.33 GiB) + the VAE (0.16 GiB) = 4.78 GiB to
  download, against 8.16 GiB for Q8. With flash attention and a 5 GiB budget B peaks at 4.4 GiB
  on Vulkan, so a 6 GB card fits on paper. Its SPEED on such a card was not measured.
- A resident helper skips the 2 to 4 s of loading every run pays here, and the prompt encoding
  (1.5 s) when the prompt has not changed.

### Answered from the list below

- **The FLUX.2 VAE**: `vae/diffusion_pytorch_model.safetensors` of `black-forest-labs/FLUX.2-klein-4B`
  on Hugging Face (Apache 2.0, not gated, 168 MB) loads as it is. The FLUX.2 klein 4B GGUF files
  (`leejet/FLUX.2-klein-4B-GGUF`) and Qwen3-4B (`unsloth/Qwen3-4B-GGUF`) are Apache 2.0 and not
  gated either. Every file was checked against the sha256 Hugging Face publishes.
- **Memory**: above. **The Vulkan backend**: every operation FLUX.2 klein, Z-Image, SDXL and SD 1.5
  need ran on it; no fallback to the CPU was logged.
- **The stock model and unclothed figures**: above, plainly — recipe A censors, recipe B does not.

### Decided by the user (2026-12-11)

- **Recipe B, default Strength 50, Vulkan only.** CUDA leaves the plan (same speed, less memory,
  no cuBLAS to ship, and it serves AMD and Intel cards too).
- **What the pass is for**, in the user's words: it must not add anything to the render — no
  added anatomy, objects or features — and must make a hyperrealistic version of it: shading,
  veins and anything else that makes the character real, realistic lighting and textures, while
  the scene and the character stay as they are in content and context.
- **The default model files** must be downloadable without licensing issues (they are, in
  effect, part of the application) and well suited to hyperrealism, NSFW content included.

### The follow-up those requirements asked for (same day)

- **The instruction is "hyper1"** (it replaces edit2): *Make this 3D render a hyperrealistic
  photograph of the same person and scene. Add true-to-life detail only to what is already
  there: skin with natural texture, pores, fine wrinkles and subtle veins, realistic subsurface
  light in the skin, realistic eyes, lips, nails and hair strands, natural shading and soft
  realistic shadows, photographic lighting. Do not add or remove anything: no new objects,
  clothing, jewelry, hair, tattoos or body features, and nothing taken away. Keep the face,
  identity, body, anatomy, pose, hands, framing, camera, light direction and background exactly
  as they are.* Against edit2 it adds visible veins on the hands, finer skin detail and more
  definition, and lifts dark renders less (the dark-skin render's mean 95/71/58 at 0.65, against
  100/75/60 with edit2 and 80/56/48 in the render). A shorter "re-create as a professional
  photograph" wording (hyper2) looked like edit2.
- **The default, Strength 50 = denoise 0.60 with hyper1, on all ten renders**: pose, hands,
  anatomy of both sexes, underwear, tattoos, hair and backdrop are kept on every one. Vulkan,
  Q8, flash attention: 9.4 s a run here, 8.2 s of it compute, 8.4 GiB peak.
- **What it still adds**: small skin marks — moles, freckles, a faint line on a torso — and, at
  0.65 and above, a slightly older look on a young face (fine wrinkles). Forbidding "moles,
  freckles, scars, spots or blemishes" in the instruction changed almost nothing: the model
  counts them as realistic skin. Fewer at lower strength. The exposure lift (dark skin and hair
  lighter) remains and needs the Milestone 3 exposure keep.
- **NSFW**: recipe B keeps nude anatomy at every strength tried (0.4 to 0.8) and makes its
  surface real (skin, nipples, pubic hair, veins). It does not re-draw genitals in more detail
  than the render has: the base model's own drawing of them is censored (recipe A removes them),
  so the recipe relies on the render's anatomy — which is what "keep the content" asks for.
- **Licensing of the default files**: FLUX.2 klein 4B (`black-forest-labs`, Apache 2.0, not
  gated; GGUF quantizations by stable-diffusion.cpp's author, Apache 2.0), Qwen3-4B (Apache 2.0;
  GGUF by unsloth), the FLUX.2 VAE (`vae/` of the FLUX.2-klein-4B repository, Apache 2.0). Apache
  2.0 permits use, modification and redistribution with the license text and notices kept; none
  of the three is behind an agreement. Mirroring them on a PoseStudio server is allowed. (A
  maintainer's reading, not legal advice.)
- **Alternatives looked at and set aside**: Z-Image Turbo with its Tile ControlNet (Apache 2.0,
  1.9 GB "lite"; runs from the plain CLI with `--control-net` / `--control-image`): looser control
  lost the picture (it re-framed a face as an eyebrow close-up), tighter control made mosaic
  artifacts. Chroma1-HD (Apache 2.0, trained uncensored) is the candidate if the AI should ever
  re-draw nude anatomy itself — not tried: it has no reference mode (img2img changes content
  more), needs the T5-XXL encoder, and is a larger download. Qwen-Image-Edit-2511 is Apache 2.0
  and 20B: too heavy for the 6 GB target.

### Manifest values for Milestone 2

FLUX.2 klein 4B Q4_0 + Qwen3-4B Q4_K_M + the FLUX.2 VAE (4.78 GiB); the render given as the init
image AND as the reference; the hyper1 instruction; 8 steps, cfg 1, euler, flash attention on;
Strength 0 to 100 mapped onto denoise 0.40 to 0.80, default 50. Milestone 3 adds the exposure
keep (the render's exposure and white balance restored without halos at the silhouette) and the
crossfade preview while the slider moves.

## Milestone 1 results (2026-12-11)

### What was built

- **The protocol**, `src/render/enhance/enhanceprotocol.h`: one header, Qt-free (std and
  nlohmann/json), read by the application, the helper and the tests. As planned, with these
  details: every command may carry an `id` that the events about it echo; `ready` carries the
  protocol version, the helper's name and its `devices` (name, description, total and free
  memory: `Vulkan0`, `CPU`); every failure is an `error` event with a code (`bad-json`,
  `bad-command`, `bad-request`, `not-loaded`, `load-failed`, `input`, `output`, `run-failed`) and
  a bad line never ends the helper; the picture's run size is `generationSize` (at most
  `maxPixels`, sides in multiples of 16, never under 64), the output is written at that size
  and `done` says it — the application scales it back. `probed` gives the family
  stable-diffusion.cpp detects ("Flux.2 klein"); whether a file is complete (carries its own
  text encoder and VAE) is Milestone 2's.
- **The helper**, `engines/enhance/`: a CMake project of its own (`CMakeLists.txt`),
  `helperloop.{h,cpp}` (the command loop and the picture files, over an engine interface; stb
  compiled there as static functions, since stable-diffusion.cpp compiles stb too) and
  `enhancehelper.cpp` (the engine: stable-diffusion.cpp's C API). A `load` makes a context; the
  weights load lazily on the next run, whose progress says `loading`. A crash or an abort shows
  no dialog.
- **The build**, `cmake/EnhanceEngine.cmake` (`-DPOSESTUDIO_WITH_AI_ENHANCE=ON`): fetches
  stable-diffusion.cpp at commit 9e2415c with its ggml submodule (about 140 MB: its tokenizer
  vocabularies are large), stamps the folder, configures the helper in `build/_deps/enhance-build`
  with the application's Vulkan SDK, nlohmann and stb, builds it in Release and mirrors it to
  `<exe>/engines/enhance/`. ggml: Vulkan backend, no OpenMP, not tuned to the build machine
  (AVX2, FMA and BMI2 are used: any x86-64 processor from 2013 on). A first build takes about
  5.5 minutes here, most of it ggml's Vulkan shaders. Its own sources compile with no warning at
  /W4; stable-diffusion.cpp and ggml have warnings of their own (in their projects).
- **The application's side**, `src/render/enhance/`: `EnhanceBackend` (the interface: `start`,
  `cancel`, `busy`; signals `progress`, `finished`, `failed`, never emitted from inside a call)
  and `LocalEnhanceBackend` (starts the helper on the first job, keeps it and its model, loads
  again only for another model, kills it on cancel or when a job is started during another,
  fails a job whose helper dies with a message quoting its last log lines, refuses a helper of
  another protocol version, gives up one that is not ready in 60 s, asks an idle one to quit after
  five minutes; `shutDown()` for exit and for a Cycles render in Milestone 3;
  `POSESTUDIO_ENHANCE_HELPER` selects the program). Compiled into the application, used by
  nothing yet.
- **The tests**: `tools/enhance/fakehelper.cpp` (`PoseStudioEnhanceFake`, always built): the
  real command loop over a stand-in that only alters the picture, stepping as the runtime does;
  levers for a crash at a step, a slow step, another protocol version, a helper that never says
  ready. `tools/enhance/check_enhance.cpp` (CTest `enhance-protocol-check`) speaks the protocol
  to it directly and drives the backend: every error code, the run's progress and picture, the
  helper and model kept, cancel, a job replacing another, a crash, a mute and a missing helper,
  the idle quit, through folders with spaces and non-ASCII letters. Seen to fail first: with the
  loop made to quit on a bad line and the backend deaf to a dying helper, 18 checks fail.

### The real helper, run with the Milestone 0 files (RTX 4090, scratch `tools/m1_helper.py`)

- **The same pictures as the command line**: the face and dark-skin renders at Strength 50 with
  hyper1 (Q8, flash attention, seed 42) are pixel-identical to Milestone 0's CLI results, and a
  run repeated in the same helper gives the same pixels.
- **Time**: a run with the model already on the card takes 4.2 s at 1024 × 1024 and 4.2 to 5.7 s
  at 832 × 1216 (the CLI took 9.4 s: it loaded the model and encoded the prompt every time; the
  helper keeps both — stable-diffusion.cpp caches the prompt's encoding). The first run after the
  helper starts takes 7.2 s (Q4) or 8.5 s (Q8), the weights' loading included. The very first run
  of a new helper build on a machine took 36 to 40 s: the graphics driver compiles ggml's shaders
  once and caches them.
- **Memory** on the card, over idle: Q4 4.9 GB, Q8 7.9 GB. Killed in the middle of a run, the
  helper gives it all back (22 MiB over idle a second later) and writes no picture.
- **Through the application's backend**: `PoseStudioEnhanceCheck --run <helper> <files…> <input>
  <output>` makes one real pass with `LocalEnhanceBackend` (the copy of the helper mirrored beside
  the application, Q4): 8.1 s from a fresh start, the weights' loading included; two passes from
  two helper starts differ by at most one level on any pixel (mean 0.07: the card's rounding).
- **Progress** the runtime reports, by stage: `executing`, `loading` (140 tensors), `preparing`,
  `vae_encode`, `sampling` (step 0, then each step: 5 steps for 8 at a denoise of 0.6),
  `vae_decode`. Milestone 3 shows `loading` and `sampling` in the Render window.

### For the next milestones

- Milestone 2's `probe` should say whether a file is complete; a single-file checkpoint and a
  diffusion-only file are told apart there.
- The helper finds `vulkan-1.dll` the way any program does (System32 on a machine with a Vulkan
  driver). The application ships its own copy beside `PoseStudio.exe`; Milestone 4 decides
  whether the helper's folder needs one too, or the backend adds the application's folder to
  the helper's PATH.
- Milestone 4: license files and NOTICES for stable-diffusion.cpp, ggml and what the helper
  compiles in (oniguruma, utf8proc, miniz/zip, stb); the release workflow's build of the helper
  and a cache for its build tree.

## Milestone 2 results (2026-12-11)

### What was built

- **The models as data**, `engines/enhance/models/` (mirrored beside the helper as
  `engines/enhance/models`): `flux2-klein-4b.json`, the standard model's manifest — its three
  files, each with a URL pinned to a commit of its Hugging Face repository, a SHA-256, a size and
  a license (Apache 2.0, all three; 4.77 GiB), and the recipe of Milestone 0 — and
  `families.json`, the recipe of a model of the user's own by the family the helper reads it as
  (SDXL, SD 1.x, Flux, and a default; a family it does not name takes the recipe of its standard
  model, so a user's own FLUX.2 klein quantization runs as the standard one does). A
  `<model>.json` beside a user's file overrides any recipe key and may give a `name`, and a
  `textEncoder` and a `vae` to run a file that carries neither. Read by
  `src/render/enhance/enhancemodels.{h,cpp}`, strictly: a field of the wrong kind or out of range
  refuses the file and is named; a file of a higher version is refused as a newer PoseStudio's.
- **The store**, `enhancemodelstore.{h,cpp}`: the standard folder
  (`AppLocalDataLocation/AI Models`; `POSESTUDIO_ENHANCE_MODELS_DIR` for a run), the user's
  folders (`<My PoseStudio Library>/AI Models` and `PREF_ENHANCE_MODEL_FOLDERS`, four folders deep,
  names with a leading dot passed over); a standard model is installed when every file is there at
  its size (the checksum is checked once, by the downloader); what the helper read each file as is
  cached by path, size and date under the application's version, and never written in an isolated
  run; and the Model picker's choices — every standard model, ready or with the bytes still to
  download, and every user file the helper read as a model: a complete one as it is, a
  diffusion-only one with the parts its override names, else those of its family's standard
  model, else listed as unable to run, with why.
- **`probe`**: the helper reads a file's header first (`engines/enhance/modelfile.{h,cpp}`: the
  tensor names of a GGUF or safetensors file) and refuses a LoRA, a text encoder or a VAE alone as
  such before stable-diffusion.cpp is asked; `probed` says the family, whether the file is
  complete and which parts it carries; a video model is refused as making no still pictures.
  `EnhanceProber` asks a helper of its own, a file at a time (never the pass's helper: a probe
  must not unload a model); a file the helper dies on, or takes over 60 s with, is reported as no
  model and a new helper reads the rest.
- **The downloader**, `enhancedownloader.{h,cpp}` (Qt Network: its third user): each file to
  `<name>.partial`, continued with `Range` (a server that answers 200 starts the file over), a
  dropped connection tried again five times, 60 s of silence given up, a size other than the
  manifest's refused at the headers, the room on the drive checked first, the SHA-256 computed on
  a worker thread before the file takes its name (a mismatch deletes it and says so). It
  downloads nothing in an isolated run (a scripted or probing one: `core/runmode.h`), and starts
  nothing by itself.
- **The test**, `tools/enhance/check_enhancemodels.cpp` (CTest `enhance-model-check`,
  134 checks): the readers on sound and damaged JSON and every shipped description; the store and
  the prober over folders it writes, read by the stand-in helper (two new levers: a crash and a
  hang while reading a named file); the downloader against an HTTP server inside the check —
  resume by a retry and by a second start, a server without ranges, a redirect (the range goes
  with it), a checksum and a size that differ, a 404, a timeout, a refused connection, a cancel
  and its continuation, a whole partial file checked without a request, and the refusal in a
  scripted run. Seen to fail first: with no `Range`, no checksum comparison and no version stamp
  on the cache, 7 checks fail.

### Run against the real world

- **The real host**: `PoseStudioEnhanceModelCheck --download` fetched the FLUX.2 VAE from Hugging
  Face, stopped at 60 MB and started again: it continued from there (two requests), 168 MB in
  6 s, checked in 0.9 s. Hugging Face's redirect to its file store keeps the range.
- **Real folders**: `--list` over another tool's models folder (102 files: checkpoints, LoRAs,
  text encoders, VAEs, video, audio and upscaler models) and Milestone 0's downloads, read by the
  real helper in 3 s, writing nothing: SDXL base and refiner, an SD 1.5 checkpoint and a complete
  Flux.1 checkpoint ready to run (LISTED as ready: none was run, and a whole checkpoint failed at
  its first run until 2026-12-12 — "A whole checkpoint, run for the first time", at the end); Milestone 0's FLUX.2 klein Q4 and Q8 files as diffusion-only
  models waiting for the standard model's VAE (Milestone 0 kept it under another name) and taking
  the standard recipe; Z-Image as unable to run until its override names a text encoder and a
  VAE; every LoRA, text encoder and VAE refused as such; the video models refused.

### For the next milestones

- Milestone 3: the first-use dialog (the size, the licenses, the host) that starts the
  downloader; make the user's `AI Models` folder (nothing makes it yet); a Preferences row for
  `PREF_ENHANCE_MODEL_FOLDERS`; how the picker shows a choice that cannot run (the store gives the
  reason); refresh the store and probe in the background when the Render window opens; stop a
  probe batch while a pass runs (two helpers would share the card).
- The checksum runs at about 190 MB/s with Qt's SHA-256: some 27 s after the standard model's
  download. Hashing while the file arrives would hide it for a download made in one go (a resumed
  one must still read the whole file).
- An audio model of the MM-DiT kind is read as "SD3.x" and listed, unable to run; two copies of
  one model in two folders are listed twice under one name (the picker should show the folder).
- Milestone 4: the privacy page must say the download contacts Hugging Face (and its file store).

## Milestone 3 results (2026-12-11)

### What was built

- **The exposure keep**, `src/render/enhance/exposurekeep.{h,cpp}`: the pass's picture given the
  render's tone back. A guided filter (He et al.) of render − enhanced, guided by the render's
  display luminance, radius 3 % of the longer side, regularization 0.01 in display units², added
  to the pass's picture in DISPLAY values; the alpha is the render's. Chosen on contact sheets of
  Milestone 0's ten renders (scratch `keep_proto.py` / `keep_sheet.py`): multiplied in log space,
  or added in linear light, the same correction turned the model's skin highlights white wherever
  the render had a pale patch; with a smaller threshold it brought back more of the render's own
  artefacts. At the default Strength the means come back within half a level and there is no halo
  along hair, heads and bodies against the backdrop. `POSESTUDIO_ENHANCE_NO_KEEP=1` leaves it out.
  (Guided by the enhanced picture and weighted since the next day's look: "The keep's ghost"
  below.)
- **The service**, `enhanceservice.{h,cpp}` (+ `enhanceservice_app.cpp`, the application's
  folders): the process's ONE store, helper and downloader. Every job has an owner (a stage); a job
  for another owner ends the one in flight, whose owner is told (`interrupted`). THE CARD:
  `RenderSession::start` calls `releaseCard`, which ends a job in flight and asks the helper to
  quit, freeing its memory (the next job loads the model again). A probe batch stops while a job
  runs (two helpers would share the card) and goes on when it has ended. The folders: the user's
  library and `PREF_ENHANCE_MODEL_FOLDERS`; in an isolated run only `POSESTUDIO_ENHANCE_USER_DIRS`
  (`;`-separated) — and `POSESTUDIO_ENHANCE_MANIFESTS` names another folder of descriptions (the
  stand-ins). The user's `AI Models` folder is made the first time the pass is used.
- **The stage**, `enhancestage.{h,cpp}`: one render's last step. A finished Cycles render's
  display picture (flattened onto the viewport's grey: a transparent render's empty parts are no
  picture to the model) is written to a temporary PNG, run through the service with the chosen
  model's recipe at `denoiseFor(strength)`, seed 42 (`POSESTUDIO_ENHANCE_SEED`), the result read
  back, scaled to the render's size and given the exposure keep. It keeps ONE result with the
  Strength and the model it was made at: off and on again, or compare, show it without a run.
  THE STRENGTH SLIDER: while it moves, a crossfade of the render and the result weighted by
  denoise(new) / denoise(result's), at most 1; on release the pass runs again and the crossfade
  stands in until it lands. While it runs it counts as a running render.
- **`RenderSession`**: `enhanceStage()` (made on first use; a FINISHED render is handed to it, a
  render that starts or a cartoon picture clears it), `image()` = what is shown, `plainImage()`
  the render's own, its run counted in `activeRenders()` / `RenderActivity` (the Rendered mode
  pauses), `save()` writes what is shown (an OpenEXR of an enhanced picture is its display values
  taken back through `displayDecode`).
- **The Render window**: a second row — **AI Enhance** (`render.enhance`), **Strength**
  (`render.enhance.strength`; a scrub previews, the release runs; a value set outside a gesture is
  a whole gesture), **Model** (`render.enhance.model`, shown only with more than one model; one that
  cannot run reads "(not downloaded)" / "(cannot run)" with the store's reason as its tooltip),
  **Compare** (`render.enhance.compare`, hold), **Download Model…** (`render.enhance.download`,
  shown while the chosen standard model is missing); greyed for the Cartoon engine and in a copy
  without the helper; the pass's line and progress in the status bar; settings
  `PREF_RENDER_ENHANCE`, `PREF_RENDER_ENHANCE_STRENGTH`, `PREF_RENDER_ENHANCE_MODEL`. Opening the
  window refreshes the store in the background. `turnEnhanceOn(int)` is the box's click for the
  scripts' `ui post render.window 0 turnEnhanceOn 1`.
- **The first-use download**, `src/render/enhancedownloaddialog.{h,cpp}`: offered the moment the
  box is ticked with the standard model missing (not only after a render), and by the row's
  button: the model, its size, each file with its license and source, the host and the folder;
  progress; Cancel keeps what arrived.
- **Preferences → Assets → AI model folders**: the list of `PREF_ENHANCE_MODEL_FOLDERS`, Add / Remove
  (`assets.enhancefolders*`), the store read again on a change.
- **Scripts**: `render <name> … enhance <strength>` (waits for the pass; saves the shown picture
  and `<name>_plain.png`), metrics `render.enhanced`, `render.enhanceseconds`, `render.plainmean`,
  `render.enhancediff`; `tools/ikscripts/render/enhance.txt` (19 expectations, the stand-in helper
  over stand-in models from `tools/enhance/make_standin_models.py`, its row in `run_extra.sh`).
- **The test**, `tools/enhance/check_enhancestage.cpp` (CTest `enhance-stage-check`, 36 checks;
  39 with the ghost's, below):
  the keep on pictures it makes (a lift restored, detail kept, the alpha, no halo at a hard edge
  where the same correction as a plain blur leaves one, in place); the stage through the service
  with the test helper — a run, the result's size and alpha, running said twice, the crossfade to
  the level, compare, a second Strength, off and on without a run, one stage's job ended by
  another's and by a render starting, a missing model (its download wanted), no helper, a new
  render. Seen to fail first: the reuse check failed until off-and-on was mended, and the check of
  the pass's picture failed with the keep on — the stand-in only changes TONE, which the keep
  takes back in full (now checked as such).

### Run against the real world

- **The real helper and the Milestone 0 files** (hard-linked into a standard folder under the
  manifest's names), on the base figure: a head close-up at Strength 50 and 20 (832²) and the
  whole figure at 50 (768 × 1024), 128 samples, each pass 6.5-7.1 s with the model loaded afresh
  (every render releases the card). The render's tone holds — the backdrop, the shadow, the skin's
  brightness — and there is no halo at the silhouette. What the pass adds at Strength 50: pores,
  freckles, faint veins — and AGE: forehead lines, crow's feet, nasolabial folds, neck
  tendons, a leaner, more muscular body. At 20 the face keeps more of its youth but still gains
  forehead lines. The prompt's "fine wrinkles … subtle veins" is the likely driver; a prompt that
  keeps the age is Milestone 4's first question.
- **The interface, looked at** (`uishot`): the Render window's AI row after a pass and the status
  line ("AI Enhanced in 0.2 s at Strength 50" with the stand-in), the download dialog, the
  Preferences page.

### For the next milestones

- The age the pass adds (above). Also measure what the keep does on dark skin and on a clothed
  figure with the real model (Milestone 0's renders).
- Every render releases the card, so every pass reloads the model (7 s instead of 4): a card with
  room for both could keep it — a preference, or a measure of free memory.
- The pass's picture is at most a megapixel (the recipe's `maxPixels`) scaled up: a 4K render is
  enhanced soft. Tiles are a later round.
- Esc in the Render window closes it while a pass runs (the pass goes on, shown on reopening).
- Two copies of one model in two folders are listed twice under one name (Milestone 2's note).
- Not run: a real download through the dialog (the downloader's own check covers it), the
  probe-batch hold (read), a real mouse on the Compare button (the check drives the stage).

### The age, the same evening

The user, with a render of their own pose beside its enhanced picture: "making the character look
much older, and not particularly more photoreal". A sweep with the real helper kept loaded (scratch
`prompt_sweep.py`; the exposure keep applied as the app applies it; outputs
`D:/PoseStudio/enhance-m3/prompts*`): five instructions — hyper1, hyper1 without "fine wrinkles …
veins" and with an age clause, a short "change only the materials", a camera description, and
Milestone 0's edit2 — at denoise 0.5 and 0.65 over the user's render and four of Milestone 0's
(face, full body, dark skin, male), then edit2 and the camera one at 0.8, then Z-Image Turbo
img2img at 0.45 / 0.6 / 0.75.

- **The age is the instruction's.** hyper1 adds under-eye and forehead lines, smile lines,
  blotches and a gaunt, leaner body on every render; the age clause softens it but still creases
  under the eye at 0.65. The short and camera instructions keep the age but change little; edit2
  keeps the age and gives the most photographic eyes and skin. **edit2 is the manifest's
  instruction now** (`flux2-klein-4b.json`); in the app the base figure's head at Strength 50
  keeps her age (where hyper1 gave her deep forehead lines and crow's feet).
- **At 0.8 every instruction turns the skin glossy**, and edit2 begins to add forehead lines:
  the top of the Strength range may want lowering (0.40-0.70?).
- **Z-Image Turbo img2img** is soft and natural, a retouched photograph, to 0.6, and re-draws the
  person beyond (another face, hair added, objects at the edges): it has no reference input.
- **Neither is a large jump in realism.** The levers left: a bigger edit model (Qwen-Image-Edit,
  Apache 2.0, about 20 B parameters, ~17 GB to download, slower; untested here, its handling of
  nudity unknown); FLUX.2 klein 9B (believed to be under a non-commercial license: a user's own
  model at most — verify); and a FACE CLOSE-UP pass from the rig — in a full-body render the face
  is a few dozen pixels tall at the pass's megapixel, and no model can make that photographic.

### Realism, gravity, hands and feet (2026-12-11, the next request)

The user, of an edit2 picture of their pose: "This looks better. It can also add a bit more
realism, add a little weight to the breasts, or any other effects gravity might have on the body.
Hands and feet could use a little more detail." Other models are out (license, no NSFW): FLUX.2
klein 4B stays. Three experiments with the real helper kept loaded, the keep applied as the app
applies it (scratch `prompt_sweep2.py`, `detail_proto.py`, `gravity_proto*.py`; outputs
`D:/PoseStudio/enhance-m3/prompts2`, `detail`, `gravity` — local only, they show nudity).

- **The instruction cannot do it.** Four instructions — edit2; edit2 with "a full-frame camera …
  fine pores … realistic hands and feet with natural knuckles, skin folds and nails"; edit2 with
  "the natural weight of real flesh … rest and settle under gravity … without changing their
  size"; both — at denoise 0.6 and 0.68 over seven renders. The four pictures are all but the same:
  the gravity sentence moves no shape, the hands-and-feet sentence adds no detail to a hand a
  hundred pixels long. All four add some abdominal definition and a few freckles and blemishes to
  a face (a red spot where the render has a small mole); the face stays young.
- **A CLOSE-UP PASS on the hands and feet does add detail.** Each part's box (2.2 times its
  extent, at least 200 pixels, square) cropped from the RENDER, enlarged to 1024², run with a
  region instruction ("… a real photograph of the same hand. Realistic skin with subtle natural
  texture, natural knuckles, fine skin creases and natural fingernails. Keep its shape, size,
  pose and the number of fingers …"), scaled back, given the keep against the render's own crop
  and feathered into the full pass's picture (whole over the middle half, a raised cosine to the
  box's edge). At 0.5-0.55 a raised hand gains its palm creases and knuckles, a kneeling foot
  loses a lump the full pass had put on it and gains clean toes; at 0.65 it puts a halo round the
  hand, blotches the skin and draws faint arcs into the backdrop. Cropped from the FULL PASS's
  picture instead it carries the full pass's own flaws. The gain is modest where the render is
  already about a megapixel (the full pass sees the hand at its own size) and larger on a bigger
  render, which the full pass runs below its size. A hand-sized box at 512² is enough (the region
  is enlarged 2.5-5 times already), about a second a part. What the app would need: the boxes from
  the rig at capture time (the Hand, Foot roles, their fingers and toes projected), visibility
  (the skin pick: is the first surface on the ray the hand's own?), and better a mask of the
  part's flesh than a box — the feather still lets the backdrop be redrawn at the box's corners.
- **A CHEST pass can add weight, at a price.** The same machinery on the chest with "give the
  breasts the natural weight of real soft tissue: they rest a little lower and fuller at the
  bottom under gravity … without changing their size": at 0.55 nothing, at 0.65-0.75 a fuller,
  slightly lower lower curve with a fold beneath. Cropped from the full pass's picture it adds
  red spots, a rash-like texture and rib definition; cropped from the render with "smooth, even,
  healthy young skin … do not add marks, spots, veins, stretch marks or muscle definition" it is
  clean, but the skin is smoother than the full pass's, the areolae were lightened on one render
  at 768², and on a close framing the box takes the face along (a mask again). Weight that holds
  in every view and frame is the soft body's (a "settle" of the breasts under standing gravity
  beyond the sculpt would be a soft-body setting, deterministic): the question went to the user.

### The keep's ghost (the same day)

Looked at on the user's own pose, the raised forearm at Strength 50: the pass redrew the forearm a
few pixels thicker and further out, and the keep — guided by the RENDER — painted the render's
silhouette back beside it: a ghost outline, dark on one side and pale on the other (scratch
`keep_variants.py`, `keep_robust.png`). Guided by the enhanced picture the hard line went and a
soft haze of the old arm's colour stayed; weighting each pixel by its difference took the haze
too but biased an even lift (each pixel weighed by its own difference: a strongly lifted region
came back one or two levels short). What stands (`exposurekeep.h`): the guide is the enhanced
picture's luminance, and the local fits are weighted by how far a pixel's difference departs from
its window's mean, `1 / (1 + (departure / 0.06)^4)` — the band where one picture has the arm and
the other the backdrop counts for little, an even lift counts evenly. Tolerances of 0.04 and 0.06
clean, 0.1 and up hazy. The low-pass tone against the render's, over seven renders: within a
tenth of a level of the first keep's on six (0.30-0.46 levels), the seventh the user's pose, whose
moved arm the first keep "matched" by painting it back. `POSESTUDIO_ENHANCE_KEEP_AS_FIRST=1` is
the first keep. The check (39 checks) gained a moved bar: the strip the bar left comes back to the
backdrop's tone (65 of 60) and the strip it moved into stays a bar (194 of 200), where the first
keep reads 139 and 121 — seen to fail first. `PoseStudioEnhanceStageCheck --keep <render>
<enhanced> <out> [first]` applies either keep to two files.

## The models folder and the prompt (2026-12-12)

The user, after the realism findings: "First, we need a way to select the AI model being used.
… there should be a folder where all models are stored including the default one. There there
should be a drop down list box that when dropped lists all model files in that folder. The user
can then select from the list. There should also be a link to open the folder. I also think the
prompt should be visible, and we can let users change it or add instructions, but there should be
an easy way to go back to the default prompt, and maybe save prompts as well." Built as asked;
the choices that were mine are marked.

### One models folder

- **Where**: `QStandardPaths::AppLocalDataLocation/AI Models` (on Windows
  `%LOCALAPPDATA%\PoseStudio\AI Models`) — the folder the standard model was already downloaded
  to. MY CHOICE over the library's `AI Models` folder in Documents: models are gigabytes and a
  Documents folder is often a synced one (the user's library is in Dropbox). Preferences → Assets
  → **AI models folder** (`PREF_ENHANCE_MODELS_FOLDER`, absent = the default) names another, with
  **Change Folder…**, **Open Folder** and **Use Default**; changing it moves nothing, and says so
  when the old folder held model files.
- **What it holds**: the standard model's files at its TOP under their manifest names (the
  downloader puts them there) and the user's own model files anywhere in it four folders deep.
  `EnhanceModelStore::defaultFolders(modelsFolder, extra)` makes it both `Folders::standard` and
  the first of `Folders::user`; a file at the top under a manifest file's name IS that standard
  file and never one of the user's (`isStandardFile`); the same name in a sub-folder is the user's.
- **What went**: the library's `AI Models` folder (no longer made or read; one made on this
  machine by Milestone 3 is left where it is, empty) and the list of extra model folders
  (`PREF_ENHANCE_MODEL_FOLDERS`, Milestone 3, never released). A run's
  `POSESTUDIO_ENHANCE_USER_DIRS` still adds folders, for the tests.
- **The Model list** is always shown (it was shown only with more than one model), and each time
  it opens the folder is looked through again (`EnhanceService::refresh` from the menu's
  `aboutToShow`; a prober already reading the same files is left to go on, `EnhanceProber::
  covers`; no probe starts while a pass's job runs — it goes on after). After the models, greyed
  lines say what else the folder holds: "Reading N new files…" while the helper reads them, and
  "N other files are no model it can run", its tooltip listing each with the helper's reason
  (`EnhanceModelStore::refusedFiles`, less the parts a model's settings file names). MY CHOICE:
  one summary line, not a line a file — another program's folder of LoRAs would fill the menu.
- **Open Folder**, a link beside the list (`render.enhance.openmodels`), opens the folder (made
  first); a scripted run only logs which folder it would open.
- `MenuPickerButton` gained greyed entries (`Item::enabled`) and trailing actions kept across
  `setItems` (`setTrailingActions`), for the prompt list's Save / Delete.

### The prompt

- **The Prompt row** under the AI row: a list (`render.enhance.promptpicker`: **Default** — the
  chosen model's own — then the saved prompts, then **Save Prompt As…** and **Delete Saved
  Prompt…**), the box (`render.enhance.prompt`, three lines), **Apply** and **Reset**. The list's
  caption says what is in the box: Default, a saved prompt's name, or *Edited*.
- **When it runs**: Apply, `Ctrl+Enter`, a pick from the list, Reset — and a render started with
  a changed prompt in the box uses it (handed to the stage after the render has begun, so it is no
  run on the last render's picture). Typing alone runs nothing. MY CHOICE: no run on every edit
  (a pass is seconds of the card).
- **What is stored**: `PREF_RENDER_ENHANCE_PROMPT` — the prompt the pass runs with, empty when it
  is the model's own (white space at its ends aside), so a model change gives the new model's
  own; `PREF_RENDER_ENHANCE_SAVED_PROMPTS` — a JSON array of {name, prompt}, by name. MY CHOICE:
  in the preferences, not files (a Factory Reset forgets them; an isolated run keeps them in its
  cache and writes nothing).
- **Across models**: a prompt of the user's stays when another model is chosen; a box holding the
  model's own prompt follows the model (`RenderWindow::followDefaultPrompt`).
- **The stage** (`EnhanceSettings::prompt`, `EnhanceStage::effectivePrompt`): the result is kept
  with the prompt it was made at (`enhancedPrompt()`, `runPrompt()`); another prompt runs the pass
  again with the last result standing in as it is (no crossfade: a prompt has no "how much"). The
  status line says "with your prompt" for a result made with one.
- **The `ui` hook**: `ui call <id> <n> <slot> <text…>` calls a slot taking a QString when what
  follows the slot's name is no whole number (the saved prompts' `savePromptAs` / `deletePrompt`,
  whose dialogs no script can drive); `ui type` sets a text box; `uivalue.` reads a text box's
  length and a picker's -1 for a caption that is none of its entries.

### Tested

- `enhance-model-check` 141 checks (7 new: one folder — the standard files at the top are none of
  the user's, the same name in a sub-folder is; the standard model installed from the top; the
  list once each; the files that are no models with their reasons, less a part a model's
  settings name; the default folders).
- `enhance-stage-check` 54 checks (7 new on the prompt), SEEN TO FAIL first: with the job given the
  recipe's prompt again and no stand-in for a changed prompt, 5 of them fail.
- `tools/ikscripts/render/enhance.txt` 45 expectations: the stand-in models folder
  (`make_standin_models.py`) also holds a model of the user's own with a prompt of its own and a
  LoRA; the list, the greyed line that cannot be chosen, the link, and the prompt row through a
  typed prompt, Apply, a save, Reset, a pick, a delete and two model changes. The two lists' menus
  carry `uishot` (`modelmenu`, `promptmenu`), so a script's `uishot` draws them open.
- LOOKED AT: the Render window with the prompt row (edited, applied, "with your prompt" in the
  status line; back to Default), both menus open, and Preferences → Assets. Two looks the last
  showed and are fixed: the path field was a bright white box (it is `#PreferencesPathField` now,
  the Factory Reset field's plain dark look) and a disabled button in a dialog looked like an
  enabled one — Use Default, and the page's Remove Selected all along (`QDialog QPushButton:
  disabled` in `global.qss`, the Render window's disabled colours).


### A whole checkpoint, run for the first time (the same day)

The user put a whole SDXL checkpoint of their own in the models folder (a photorealism fine-tune,
the text encoders and the VAE inside it). It was listed, read as SDXL, complete and ready, and
every pass with it failed: "a checkpoint or text encoder path is required". **The cause**: the
helper always handed the model file to stable-diffusion.cpp as `diffusion_model_path`, a
diffusion model alone, with the text encoder beside it as `llm_path`. A whole checkpoint comes
with no text encoder, so the runtime had none at all and refused. It refused at the first RUN,
not at the load: the runtime reads its files lazily. Milestone 2's "SDXL, SD 1.5 and Flux
checkpoints ready to run" had been probe-only: no whole checkpoint had ever been run.

- **The fix** (`engines/enhance/helperloop.h`, `modelFileOption`): a file that comes with no text
  encoder is handed over as `model_path`, every part read from it, with a VAE given beside it
  taking the place of its own. One with a text encoder is `diffusion_model_path`, as before. The
  store only gives no text encoder for a file that carries its own. The stand-in helper keeps the
  runtime's rule (it refuses a file with no text encoder handed over as a diffusion model alone),
  so the protocol check covers it. `enhance-protocol-check` is 63 checks (one new load; the old load test is now named for the whole checkpoint it was); SEEN TO
  FAIL with the option forced back to `diffusion_model_path`: 23 of them fail.
  `render/enhance.txt` renders with the stand-in models folder's own whole checkpoint
  (`render … enhance 50 model=own`; `model=` is new: the first Model-list entry whose name or file
  holds the letters), 48 expectations.
- **Run for real** (RTX 4090, 1024 × 768, the base figure, isolated runs over the user's models
  folder): it runs, 6-8 s a pass with the model load at the new settings below (13 s at the old
  settings' Strength 50, and one pass of 18 s that was not repeated).
- **And the family's settings were wrong.** `families.json` had been written without a run:
  img2img at denoise 0.3-0.7, dpm++2m at cfg 5, 30 steps. With them the pass redrew the person at
  the lowest Strength: hair on the bald figure, another face, smaller breasts. Pink, yellow and
  blue blotches appeared over the skin from denoise 0.10 up. Isolated one change at a time: the
  VAE round trip is clean at 0.02 (not the VAE), the blotches stay with flash attention off (not
  flash attention), and they go with euler at cfg 4 (the sampler at cfg 5: dpm++2m with the three
  or four steps a low denoise leaves). With euler, cfg 4 and denoise 0.10-0.30 the pass is clean
  and photographic. Strength 50 (0.20) keeps the figure bald and in the same pose; hair comes at
  Strength 100 (0.30). SD 1.x, Flux and the default family were given the same range and
  sampler BY ANALOGY, not run (no such model here). Contact sheets in
  `D:/PoseStudio/ikshots/ckpt-*`, kept local.
- **What it is not**: an image model redraws even at 0.10. The face becomes a face of the model's
  kind, and the body follows its proportions. FLUX.2 klein, an edit model, keeps the character;
  the manual's Rendering page says to use it when the character must stay as it is.

## Render AI: the pass runs only when asked (2026-12-12)

The user, the same day, after the Render window had become a column of tabs: "On the AI side,
remove the Enhance Cycles Render checkbox, the form should always be enabled, and the main render
button should say Render AI. If the current view is not a cycles render, then it should do the
cycles pass first. Also, remove the apply button under the prompt, as it is redundant to the main
Render AI button. The AI Render should only happen when the main Render AI button is pressed."
And: "Instead of Render Again, the main render button should just become disabled while rendering."

THIS SUPERSEDES, in this record, the switch "Enhance each Cycles render" (Milestone 3: the pass ran
by itself on every finished Cycles render), THE STRENGTH SLIDER's crossfade and its run on release,
Apply and "When it runs" of THE PROMPT, and the first-use download offered when the box is ticked.

- **No switch.** The AI Enhance tab is always live (greyed only in a copy without the helper). Its
  settings are handed to the stage and run nothing (`EnhanceStage::setSettings` stores them; the
  backdrop's choice is applied to the result shown at once, which is no run).
- **Render AI** is the footer's Render button while the AI Enhance tab is in front (`F12` and
  `Ctrl+Enter` in the prompt box do the same). It takes the box's prompt, offers the standard
  model's download first when it is not here (and goes on once it is), then:
  - with a finished Cycles render shown (`EnhanceStage::hasPicture`: the session hands a finished
    Cycles render over, and a render that starts or a Cartoon picture clears it) the pass runs on
    it (`EnhanceStage::run`);
  - with anything else shown — nothing yet, a Cartoon picture, a stopped render — a Cycles render
    is made first with the Cycles tab's settings (the Render tab's, as it was named then), and the pass
    runs once it has finished (`RenderWindow::m_aiPending`; `RenderSession::finishRun` now hands
    the picture to the stage BEFORE `ended()`, so the window can run the pass on `ended`).
- **`EnhanceStage::run()`**: a result of the same settings kept is shown with no run; a run at
  other settings in flight is ended and replaced. The kept result stays shown through a run under
  way, failed or stopped; a new picture lets it go. Gone: `EnhanceSettings::on`, the states Off
  and Waiting (now one `Idle`), `previewStrength` and the crossfade, `rerun()`.
- **The Render button is greyed while anything renders** (`RenderWindow::busy`: a Cycles render,
  the pass, or a Render AI waiting for its Cycles render) and reads Render / Render AI / Render
  Cartoon by the tab; Esc stops a Cycles render (a waiting Render AI is dropped) or the pass (the
  picture shown stays as it was).
- **The prompt** has no Apply: Render AI runs with what the box holds; a pick and Reset put a
  prompt in the box and run nothing; a prompt typed and never rendered with is stored when the
  window is closed.
- **Tested**: `enhance-stage-check` 63 (a render handed over and a setting changed run nothing —
  four checks fail when a setting change runs the pass, as it did); `render/enhance.txt` 89 (a
  Render-tab render with no pass after it, the button greyed while rendering, Render AI on the
  render shown without a new render, asked again with no run, a Strength run only when asked, Esc
  on the pass, the prompt row with no Apply, Render AI from a Cartoon picture rendering with Cycles
  first); the scripted `render … enhance` asks for the pass once its render has finished.

### Render AI on the scene as it is; the button greyed once its picture is shown (2026-12-13)

The user: "when the user hits render, and the window pops up it should always start on Cycles and
render the scene, users then can go to AI or Cartoon at that point. This way we always are seeing
the current scene and not the previous render. Also, the main render buttons should become disabled
once the render completes unless anything changes in the render settings or the user goes to
another tab to render in a different mode."

- **The main window's render** (Render → Render Image, F12 there, the strip's button) is always a
  fresh Cycles render on the Cycles tab (`RenderWindow::renderScene`); Render AI is the window's.
- **Render AI uses the render shown only when it is of the scene as it is** — the viewport's render
  stamp and the Cycles tab's settings unchanged since it was captured (`RenderWindow::cyclesKey`);
  otherwise it makes a fresh Cycles render first, as with no render shown.
- **Greyed once done**: after a pass, Render AI is greyed while the render underneath is current and
  the tab's settings — the prompt boxes' text included — are those the pass ran with
  (`enhanceKey`, recorded in `runEnhancePass`, which takes the boxes again when the pass starts).
  This replaces "asked again with no run" above: the stage still shows a kept result with no run,
  but the button no longer offers it.
- **Tested**: `render/enhance.txt` 140.
- **The tabs tidied** (the same day; the user's list): the Render tab is the **Cycles** tab and
  has no Engine picker (the Cartoon tab is the Cartoon engine; a copy without Cycles opens on
  it); its groups are **Options** (Samples, Device, Denoise) then **Image** (Size, Transparent,
  which a Cartoon render reads too); the AI Enhance tab's groups are **Model**, **Options**
  (Strength, Enhance backdrop — a checkbox, unticked keeps the backdrop — and Close-ups) and **Prompt**, with no hint lines — why a control is greyed
  (no helper, no Cycles, a model that takes no negative) is its tooltip and the Render AI
  button's. `render/enhance.txt` 138 (the Engine picker's two lines gone).

## Milestone 4: the negative prompt, the close-ups, the weight, and shipping (2026-12-13)

The user: "Why does the default prompt change when I change the model, shouldnt it always be the
same default prompt? Also, are we able to add a negative prompt input? Lets also finish up the
remaining items." The remaining items were the close-up pass on the hands and feet and the
breasts' weight (both found in "Realism, gravity, hands and feet") and this milestone.

### The default prompt is the model's

Kept per model, and now SAID: the Saved list's first entry is **Model's Own** (it was "Default"),
its tooltip and the manual explain why — the standard model is an EDIT model and is given an
instruction; a model of the user's own is an image model, given a description and a negative,
and either prompt makes a poor picture with the other kind (Milestone 3's sweep and "A whole
checkpoint" measured both). A box holding the model's own follows the model; the user's own
prompt never changes. Reset restores both boxes.

### The negative prompt

A second box under the prompt (`render.enhance.negative`; `PREF_RENDER_ENHANCE_NEGATIVE_OWN`,
`PREF_RENDER_ENHANCE_NEGATIVE`; kept, saved — a saved prompt's JSON has an optional `negative` —
reset and followed with the prompt; `Ctrl+Enter` there is Render AI). The finding that decided its
design: **stable-diffusion.cpp encodes the negative only when the guidance is not 1**
(`src/api/generation_program.cpp` at the pinned commit), and the standard model's recipe runs at
cfg 1 — a negative given to it did nothing. Measured on the real model over six renders (a face,
a full figure, hands, a dark-skinned figure, a man, a kneel; scratch `neg_test.py`, outputs in
`D:/PoseStudio/enhance-m3/negative`, local only): cfg 1.5 and 2 with "blemishes, spots, wrinkles"
take off the facial spots and marks the pass adds and keep the face; cfg 2 WITHOUT a negative is
worse than cfg 1 (an oily sheen, more blemishes); the time goes from 3.8 s to 6.7 s a pass (the
model is run twice a step). So a recipe has `negativeCfg`: the guidance used only when a negative
is given to a model whose `cfg` is 1 (`EnhanceRecipe::cfgFor`); the standard model's is 1.5 and its
own negative stays EMPTY (the user chooses to pay the time). On a model that cannot take one
(`cfg` 1 and no `negativeCfg`) the box is greyed and its tooltip says so.

### The close-ups

Built as the experiment found it, with the two things it said the app would need:

- **The parts' masks from the scene, not boxes** (`src/render/renderparts.{h,cpp}`, Qt-free): at
  capture each render vertex is labelled by the rig role its heaviest bone has — hand (Hand,
  Carpal, Finger) or foot (Foot, Heel, Metatarsal, Ball, Toe), left or right — and
  `findRenderParts` rasterizes the labelled triangles through the render's own camera at 2×2
  samples with a depth test against every opaque surface of the scene (a see-through or cut-out
  mesh hides nothing), so a hand behind the body or a prop is no part and a part's mask is its
  visible flesh. `RenderSceneHolder::renderParts`, computed in `RenderSession::finishRun` before
  the scene is released, handed to the stage with the picture.
- **The pass** (`EnhanceStage`, phase Closeup after the whole picture): per part a square of 2.2
  times its flesh's extent (at least 160 px) cropped from the RENDER, enlarged to the recipe's
  `closeups.size` (512), run with the part's own instruction at the close-up denoise (0.4 to 0.6 by
  Strength), scaled back, given the exposure keep against the render's crop, and laid into the
  whole pass's picture through the part's mask, feathered — RGB only, the render's alpha kept. A
  part gets a close-up only where it gains detail: `closeupSize / side` at least 1.5 times the
  whole pass's own scale. A stop or a failure during the close-ups keeps the whole pass's picture.
  On by default (`render.enhance.closeups`, `PREF_RENDER_ENHANCE_CLOSEUPS`); a model of the user's
  own has close-ups when its settings file gives `closeups`.
- **Measured** (the base figure, four hands and feet in view, 1458 × 1076, RTX 4090; outputs in
  `D:/PoseStudio/enhance-m3/closeups`, local only): the whole pass 7.6 s, with the four close-ups
  11.7 s — about a second a part; the hands gain their knuckles, creases and nails, nothing round
  them moves.

### The breasts' weight: the soft body's

The experiment had found an AI chest pass adds weight only with a mask and at a cost to the skin;
weight that holds in every view and frame is deterministic, so it is a soft-body setting: the
Soft Body Physics tab's **Weight** dial (`PREF_SOFTBODY_BREAST_WEIGHT`, `softbody::breastSettle`,
armaturebreasts.cpp's `kBreastSettle` 0.25 at the dial's 100). A breast answers that much more
of the pose's gravity ACROSS the chest than the sculpt shows (along the tether nothing: the
hang is the pose's), and the floor below the sculpt moves down with it, so the settle is a rest
and every bounce happens about it: standing 8.7 mm down the chest on the base figure (9 degrees
at the upper attachment), about 21 on the fullest test bust; on her side a little further toward
the lower side; on her back nothing. The galleries read the dynamics from the rest now
(`breastupfromrestl`); measured from it, every jolt and landing reads as before to the tenth of a
millimetre. Found by the suite's picture compare and fixed: right after an import the settle was not drawn — the fold-contact bake put the pose back while the breasts were held still for it, so the first skin was the sculpt's and the breasts dropped at the first pose change.

### Shipping

- **The release workflow** configures with `-DPOSESTUDIO_WITH_AI_ENHANCE=ON`, fails unless the
  helper and the two model descriptions are built, caches `build/_deps/sdcpp-src` and
  `enhance-build` (keyed on the toolset and `cmake/EnhanceEngine.cmake` with
  `engines/enhance/CMakeLists.txt`), and stages `engines\enhance` with the program's own DLLs
  BESIDE IT: the helper is started with its folder as its working directory, so the copies beside
  `PoseStudio.exe` are not on its search path. It imports the Vulkan loader and the Visual C++
  runtime (`msvcp140.dll`, `msvcp140_codecvt_ids.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`);
  the import check counts neither System32 nor the application's folder for an `.exe` under
  `engines`. A step then starts the staged helper with only Windows's folders on `PATH` and
  requires its `ready` line (checked here with every Vulkan driver disabled through
  `VK_LOADER_DRIVERS_DISABLE=*`: it answers ready with the processor alone). This answers
  Milestone 1's question about `vulkan-1.dll`. NOT RUN: the workflow itself (a manual run on `main`
  is its test, and fills the cache).
- **Licenses** (read off the helper's build: the libraries it links and the vendored headers its
  sources include): stable-diffusion.cpp and ggml (MIT), Darts-clone (BSD 2-Clause), Oniguruma
  (BSD 2-Clause), utf8proc (MIT with the Unicode data license), kuba--/zip (MIT, with miniz), each a
  file in `packaging/licenses/`; nlohmann/json, miniz and stb are the application's own entries;
  ggml's Vulkan backend is compiled against the Khronos headers (Apache 2.0). `NOTICES.txt` has
  *The AI Enhance helper*, ATTRIBUTIONS.md a table, and both say NO MODEL IS PACKAGED.
  stable-diffusion.cpp's `httplib.h` and `cutlass` are not compiled into the helper (the server
  example and CUDA alone use them).
- **The privacy page** names Hugging Face as where the model comes from (Milestone 2's note).
- **The installer** already empties `{app}\engines` before an upgrade; the models are never there
  (they are downloaded into the user's AI models folder).

## The review of 2026-12-13: bugs, the app's own share of a pass, a Strength that is a dial

The whole feature read again (two audits, one of the models / helper / download side and one of
the Render window / session / stage), every finding checked against the code, and the passes
timed. What was found and changed:

### A transparent render came back with a dark outline

The pass is handed the render flattened onto the viewport's grey; the exposure keep was made
against the render's OWN colors, which are black under an alpha of 0. So the keep read the empty
part as a picture the pass had lightened by the whole grey, and took that out of the figure all
along its outline: 14 levels darker in a band of a dozen pixels on a 1280 x 960 head render, the
whole of a thin arm. The keep is made against what the pass SAW (the flattened picture, kept as
`m_input`), and the render's alpha is given at the run's end (`giveRenderAlpha`): at a partly
covered pixel the color is the render's own plus the change the pass made there (dividing the
flatten color back out by the coverage was tried first and multiplied the pass's change at an
outline by up to ten: 22 levels too light). Measured after: the band 1.4 levels from the render,
the partly covered pixels 5. `POSESTUDIO_ENHANCE_KEEP_TO_RENDER=1` is the keep as it was.
`enhance-stage-check` holds it on a disc of the flatten grey's own color (the stand-in helper
turns contrast over, so a figure of another tone also shows what that does to an edge): two of
its checks fail under the lever (8.4 and 28 levels).

### The app's own share of a pass (measured with `POSESTUDIO_ENHANCE_TRACE=1`)

At 4K the application spent 1.4 s of the GUI thread around a 4.3 s pass: 0.75 s writing the
render as a PNG at Qt's default compression, 0.59 s in the exposure keep at the render's size.
Now 0.3 s: the hand-off pictures are written uncompressed (they live for one run in a temporary
folder: 0.18 s), once a picture (a run at another Strength or prompt is given the file the first
run was), and the keep is made at the pass's own size, about a megapixel, before its picture is
enlarged (an enlarged picture has no more in it than the small one: the two keeps differ by two
levels at most, 0.04 on average; `POSESTUDIO_ENHANCE_KEEP_AT_RENDER_SIZE=1`). The backdrop's
matte is made when a result is first shown by it, never for a render no pass is run on, and it
and a close-up's mask are feathered by running sums (they were summed afresh at every pixel).
The Render window asked the file system whether the helper is there eight times a status
update, ten updates a second while a render runs (asked once now), and stored twelve settings,
each a transaction, at every change of any control (only what changed is written now).

Where a warm pass's 4.3 s go (RTX 4090, 1360 x 768): sampling 3.3 s (five steps), the two VAE
encodes 0.42 s, the decode 0.38 s, the helper's PNG 0.12 s. Each close-up is about a second.
NOT CHANGED, and the largest thing left: every Cycles render ends the helper to free the card,
so the next Render AI loads the model again (about 3 s more). Keeping the helper where the card
has room for both is a policy for final renders' safety and was left for a decision.

### Strength is a dial: the schedule begun at the share itself

stable-diffusion.cpp cuts its schedule at a whole step (floor(steps x strength) + 1), so at 8
steps the dial made FOUR pictures: 0-24, 25-56, 57-87, 88-100. The helper now hands the runtime
the schedule itself for a model whose schedule it knows (`flux2Sigmas` in
`engines/enhance/enhancehelper.cpp`: FLUX.2's time shift by the picture's token count, as the
pinned runtime's `Flux2Scheduler` makes it), begun AT the share, through `sample.sigmas` with a
strength of 1: the first step is as long as it has to be. PROVEN before anything was looked at:
at a share that is a whole step (0.625, 0.75) the picture is the runtime's own to the pixel
(max difference 0 against `POSESTUDIO_ENHANCE_WHOLE_STEPS=1` at 0.60 and 0.66). The manifest's
ranges are re-based so that the default and the top are the pictures they were: the whole pass
0.375-0.875 (Strength 50 = 0.625 and 100 = 0.875, exactly the old 25-56 and 88-100 pictures; 0
is gentler than the old 0 was), the close-ups 0.59375-0.65625 (0.625 at 50, the value they ran
at). On a head render the series 0 / 25 / 50 / 65 / 75 / 100 differs from the render by
0.50 / 0.60 / 0.79 / 0.95 / 1.03 / 1.47 levels: monotone, each step visible. A stored Strength
of 57-87 gave the old 0.75 picture; that picture is at 75 now. Any other family is run by the
runtime's own cut, as before.

### The helper process, the models, the download

- A helper that is there and WILL NOT START (a file that is no program, one another program
  blocks) said so from inside `start()` on Windows, and a second time when the start timeout
  ran out: reported once, from the event loop (`enhance-protocol-check`: two checks fail on the
  direct connection).
- An event whose field is of the wrong kind made nlohmann's `value()` throw out of a slot,
  which ends the application: such an event is passed over. A line that never ends is cut off
  at a megabyte.
- `kill()` and `quit()` deleted the process object inside its own signal: left to the event
  loop now. An idle helper is asked to quit without the GUI thread waiting for it (0.2 s with a
  model on the card).
- A settings file's `textEncoder` / `vae` on another computer (a path beginning with two
  slashes) is not looked for: asking whether it is there is a connection made with the user's
  account each time the list is read.
- The models folder is walked only where a model can be (no dot folders, four levels): one
  iterator over the whole tree spent its 20,000 entries in another tool's installation.
- A reading the helper never finished (it died, or took over 60 s) is this run's word and is
  not written to the cache: it had marked a good model "no model" until the next version.
- The download: a 429 or a 408 is tried again like a dropped connection; a flush that fails
  (a full drive) says so, where the checksum then called the host's file wrong and deleted it.
- The helper checks a safetensors header's length against the file before making room for it,
  and a file it cannot read is no model instead of the helper's end.

### The Render window

- Render AI opened the download dialog for a model nobody had asked for, at every press until
  the next render, after a pass had once been refused for a missing model (the stage's word
  outlived another model being chosen): the chosen model as it stands is asked.
- A failed pass's message carries the helper's last log lines; shown whole they made the status
  bar eight lines tall. One line is shown, all of it is the tooltip.
- Compare's status text, "with your prompt" judged against the model the result was made with,
  two saved prompts of one text, and a run stopped among several close-ups (kept as "made
  without close-ups" with one laid in, and shown as that with no run).

### Left

- The enhanced picture of a render over a megapixel is a megapixel picture enlarged (a tiled
  or two-pass run is the way; not built).
- The helper is ended at every Cycles render (above).
- A 206 from a byte other than the one asked for still reads its whole body before starting
  over.

## The default instruction, re-tested (2026-12-13)

The user: "Take a look at the default prompt for the default AI model … Can this be improved at
all? Also, we now have a negative prompt, should we add anything there by default?" A sweep on
the real helper kept loaded (scratch `prompt_sweep3.py`; eight of Milestone 0's renders; denoise
0.625, the default, and 0.375 / 0.75 / 0.875; the exposure keep applied as the app applies it;
outputs `D:/PoseStudio/enhance-m3/prompts3`, local only), judged on enlarged crops and by a count
of the small dark spots a pass adds to the render's skin.

- **The instruction changed in ONE sentence**, the skin's: *"Realistic, healthy skin with subtle
  natural texture, realistic eyes and lips."* became *"Natural skin with a soft matte finish, a
  clear even complexion and subtle fine texture; natural eyes with real catchlights; natural
  lips."* The opening and the keep clause are as they were. With it the pass adds far fewer of
  the marks edit2 added (the red mole and the freckle patches on a face, a pimple on a cheek, a
  scar on a chest), less gloss on a nose, no forehead lines on the man's head and less abdominal
  definition — at every strength. Added dark spots, per mille of skin, old → new at the default:
  the face +4.1 → +2.5, the haired face +8.8 → +1.7, the full figure +12.3 → +5.1, the man
  +9.2 → +4.8, the torso +9.1 → +7.5; the dark-skinned figure the same (+10.5 → +10.2).
- **Tried and not taken**: "the same age" and "the body's shape and softness" in the keep clause
  (no gain); the keep clause FIRST ("Keep the person … Change only the surface look"): more
  spots, and stubble on a bald head; "Turn this 3D render into a real photograph … taken with a
  professional camera" (the same as the one taken, to the eye); and **"real hair" in the
  instruction GREW HAIR on a bald figure** — never name a thing the render may not have.
- **The default negative stays empty.** A negative costs every pass three quarters more (4.3 s →
  7.6 s here: the model runs twice a step). With the OLD instruction, "blemishes, spots,
  wrinkles" removed the marks but added an oily sheen and darker brows (the guidance of 1.5
  strengthens the whole edit), and by the spot count no negative beat the new instruction run
  alone. With the NEW instruction a long negative ("3D render, CGI, plastic skin, blemishes,
  spots, moles, freckles, wrinkles, veins, oily shiny skin, added muscle definition") takes the
  last mole off for a smooth, retouched look: an option, and the manual's example now.
- The hand and foot close-ups' instructions were not re-tested and are as they were.

## LoRAs (2026-12-13)

The user asked whether the AI Enhance tab should take a LoRA file, whether more than one, and
whether there is a CC0 LoRA to include by default. The answer given before the build: yes, two
slots; which model a LoRA fits is read from the file, not asked; a saved prompt remembers its
LoRAs; and **no default LoRA** — none for FLUX.2 klein 4B under CC0 was found, an Apache-2.0
one brings its author's terms into the package, and the clean default is one PoseStudio trains
itself, if ever.

- **Protocol version 2** (`src/render/enhance/enhanceprotocol.h`): `probed` carries `kind`
  (`model` / `lora`) and `shapes`, the (outputs, inputs) sizes of the layers a model holds or a
  LoRA changes; `run` takes `loras` [{path, weight}] (at most 8, |weight| at most 4); a LoRA file
  that is not there is the error `lora`.
- **The shapes** (`engines/enhance/modelfile`): a LoRA's up/down pairs under kohya's and the
  diffusers / PEFT names and its full differences, its text-encoder half left out; a model's
  2-D-and-up weights outside the VAE and the text encoder; GGUF's dimensions turned to
  safetensors' order.
- **The helper** hands a run's LoRAs to the runtime for that run (`sd_opt_set_loras`). The
  runtime builds a LoRA'd variant of the loaded model — per step for a quantized model, by a
  merged copy otherwise — so nothing is loaded again for a LoRA and a run without one is the
  model as it was.
- **The store**: LoRAs are listed (`loras()`), named by a settings file `<lora>.json` (`name`,
  `triggerWords`, `weight` 0-150) where there is one; `loraFit` is *fits* at 90 % of the LoRA's
  distinct layer sizes in the model, *another model's* under it, *not known* (usable) where the
  sizes are not known. The standard model's diffusion file is read for its sizes once it is
  downloaded. The probe cache is version 2.
- **The Render window**: a LoRAs group with two slots and a Weight (%) each; a LoRA for another
  model greyed; Add Trigger Words to Prompt (taken out the same day: below); the LoRAs saved with
  a prompt; the status line names a LoRA left out.

### Run for real

On the RTX 4090, over the user's models folder (read only): the standard model reads 11 kinds of
layer, their SDXL checkpoint 23. An Apache-2.0 klein-4B style LoRA fits the standard model and
not the SDXL one; an MIT klein-9B LoRA fits neither. In a pass the runtime applies all 160 of
the LoRA's tensors (forward mode). A fresh pass takes 7.3 s without it and 9.0 s with it. A pass
after a LoRA pass on the same helper is pixel-identical to a fresh pass without it. With the
standard edit instruction a style LoRA shows faintly at Strength 50; with an instruction asking
for the style, at a high Strength, the LoRA's trained look is plain beside the same pass without
it. The test pictures stay in `D:/PoseStudio/enhance-lora`, local only.

### Left

- An edit model asked to keep everything shows a style LoRA faintly: the instruction must ask.
- A LoRA for the klein *base* model reads as fitting the distilled standard model (the same
  layers) and may act differently on it.
- A LoRA whose layers cannot be read (a product kind) can be chosen and may change nothing; a
  LoRA for another model with the same layer sizes cannot be told apart.
- No LoRA ships with PoseStudio.

### The models folder laid out as ComfyUI's (2026-12-13)

The user, after the LoRAs were built: LoRAs in a folder of their own with a link of its own, no
Add Trigger Words entry in the lists — and then "we should follow what ComfyUI does as for the file
locations": `checkpoints`, `diffusion_models`, `loras`. Built so (enhancemodels.h's
`EnhanceFolder`, `enhanceRoleFolders`, `enhanceDownloadPath`):

- **The folders**: the user's models in `checkpoints` (whole checkpoints) and `diffusion_models`
  (diffusion models alone), the LoRAs in `loras`, the standard model's files in the folder of
  their role — `diffusion_models`, `text_encoders`, `vae` (ComfyUI's own names for them, so the
  user can name ComfyUI's `models` folder in Preferences and share it). `unet` and `clip`,
  ComfyUI's earlier names, are read too. Only those are walked: the rest of a ComfyUI folder
  (upscalers, controlnets, embeddings) is never probed. The application makes the five folders the
  first time AI Enhance is used.
- **The standard model's files**: looked for in the folders of their role, then at the folder's
  top (where PoseStudio downloaded them before), and downloaded into the first folder of their
  role. A file at the top, at its size, is moved into place by the service the first time it
  reads the folder (`moveStandardFilesIntoPlace`; never in an isolated run, never over a file
  already there).
- **Files left at the top**: any other model file there is in no folder that is read; the Model
  list counts them on a greyed line whose tooltip says where each kind goes (`strayFiles`, never
  probed). A LoRA among the models is refused "put it in the loras folder"; a model in `loras`
  "put it in the checkpoints or diffusion_models folder".
- **Trigger words** are shown in the LoRA's tooltip in the lists; the list has no entry that adds
  them (the user's word). **Open LoRAs Folder** opens `loras`.
- The user's own folder on the development machine was laid out by hand at their word: the
  standard model's three files into `diffusion_models`, `text_encoders` and `vae`, their SDXL
  checkpoint into `checkpoints`, their two LoRAs into `loras`; read back through the store with
  the real helper (`--list`): the standard model and the checkpoint ready, both LoRAs fitting the
  standard model.

### The seed (2026-12-14)

The user: "Does the AI Enhanced render have a seed value? Is it fixed? … Can we have a field for
this with the set value, but allow users to change it and have a button to generate a random
value?" It was fixed: 42 for every pass (`runSeed()`, with the lever `POSESTUDIO_ENHANCE_SEED`).
Built so:

- **A setting** (`EnhanceSettings::seed`, 0..4294967295 — 32 bits, what every random generator of
  the runtime reads; `kDefaultEnhanceSeed` 42, so a picture made before is made again). A result
  is kept with its seed (`enhancedSeed()`); another seed is another result, run at Render AI. The
  close-ups run at it too. The lever is gone.
- **The tab**: a Seed row under Strength — a box for a whole number (taken on Enter, when it is
  left, and by Render AI; cut to the range), **Random** (`QRandomGenerator`, 32 bits) and the
  arrow back to 42. `PREF_RENDER_ENHANCE_SEED`; part of `enhanceKey()`, so Render AI is live
  again for a seed the shown result was not made at. The status line names the seed.
- **Saved prompts do not carry a seed** (a seed is a take, not a prompt).
- **Tested**: the stand-in helper speckles a picture made at any seed but 42 by up to three
  levels (`enhance-stage-check` 127: another seed another picture, through the keep too, the seed
  back the first picture to the pixel; two of its checks fail with the seed held at 42);
  `render/enhance.txt` 194 (the box, Random, the arrow, Render AI's state; `seed=`,
  `render.enhanceseed`).
- **Run for real** (the base figure, head and shoulders, 768², Strength 50, no close-ups): seeds
  42, 7 and 123456789 give the same character and pose with different skin detail — 42 the
  glossiest, 7 a few more freckles and small marks, 123456789 matte and smooth; a mean of 1.0-1.3
  levels apart and up to 80 in places. 42 again is the first picture but for the Cycles render's
  own noise (0.3 levels on average). About 5.4 s a pass, the same at every seed.
