# Releasing PoseStudio (maintainer guide)

This describes how downloadable Windows builds are produced and published. The short version: **push a `vX.Y.Z` tag and CI does everything else** — it builds, runs the automated tests, packages, and publishes.

## Cutting a release

1. **Bump the version** in `CMakeLists.txt` (`project(PoseStudio VERSION x.y.z …)`) and add the `## [x.y.z]` section to `CHANGELOG.md`. Merge to `main`. (The title bar, the About overlay and the install ping all read `Constants::APP_VERSION`, which CMake stamps from that `project()` line — there is no second copy of the number to edit. The What's New window reads the CHANGELOG's sections and their dates by itself: nothing in the code names a version either.)
2. **Tag and push:**

   ```bash
   git tag v0.3.9
   git push origin v0.3.9
   ```

3. **Watch the [Actions tab](https://github.com/PoseStudio/PoseStudio/actions)** — the *Build Release* workflow takes about 25-50 minutes when both caches — the render engine's and the AI Enhance helper's — are restored, and over an hour when they are not (0.5.0: 66 minutes for the manual run that filled the cache, 36 for the tag's run; 0.5.1, whose tag's run restored that cache: 28.5; 0.6.1's tag run, both caches restored: 47) (see *The render engine* below: run the workflow by hand on `main` before tagging, and the tag's run finds the engine built). When it finishes, the release is live on the [releases page](https://github.com/PoseStudio/PoseStudio/releases) with:
   - `PoseStudio-x.y.z-Windows-Setup.exe` — the Inno Setup installer (per-user, no admin needed)
   - `PoseStudio-x.y.z-Windows-Portable.zip` — the same build as a no-install folder
   - `SHA256SUMS.txt` — checksums for both
   - Release notes: a fixed "how to install" header (from `packaging/release-notes-template.md`) plus an auto-generated commit/PR list. **Edit the release afterward** to add human highlights for the version — the CHANGELOG section is a good source.

**The tag must be exactly `vX.Y.Z` and must match the CMake version** (tag `v0.3.9` ↔ CMake `0.3.9`), and `CHANGELOG.md` must have that version's `## [x.y.z]` section — the installer takes its version from the tag, and the What's New window shows that section. The workflow checks all three before it builds and stops with a message saying which is wrong. A tag of any other form — `v0.4.5-rc1`, `vulkan-test` — starts no run at all: to try a build without releasing, run the workflow by hand (below).

### Testing the pipeline without releasing

Run the workflow manually: **Actions → Build Release → Run workflow**. A manual run does everything a tag's run does — the build, the tests, the installer and the zip — and uploads the packages as a *workflow artifact* named `PoseStudio-windows-<version>` (downloadable from the run page), but publishes nothing: publishing is a job of its own that runs for a tag only. Do this after any change to the workflow, the Inno script, or a Qt/Vulkan version bump — and before every release: a manual run on `main` builds the render engine and saves it in the workflow's cache, which the tag's run then restores (a tag's run may read the default branch's caches), so the release itself compiles only the engine's bridge.

## What the workflow does

`.github/workflows/release.yml`, on a `windows-latest` runner, in two jobs. **`build-windows`** runs on a tag and on a manual run and may only read the repository; it does steps 1 to 4 below and uploads the packages as an artifact. **`publish`** runs for a tag only, is the one job allowed to write, and makes the GitHub Release from that artifact.

1. Installs Qt (version pinned in the workflow's `QT_VERSION` env — includes the `qtimageformats` module for webp/tiff thumbnail support; `install-qt-action` runs aqtinstall from the pinned commit in `AQTINSTALL_SOURCE`, since no aqtinstall release yet reads the download layout of Qt 6.11 and later — drop that pin once one does) and the LunarG Vulkan SDK at the version pinned in the workflow's `VULKAN_SDK_VERSION` (silent install; CMake finds it through the `C:/VulkanSDK/*` fallback glob in `cmake/Dependencies.cmake`). Bump that version together with the SDK on the development machines, so a release is compiled with the shader compiler it was tested with.
2. Builds Release with CMake/MSVC — **with the Cycles render engine** (`-DPOSESTUDIO_WITH_CYCLES=ON`; see *The render engine* below) — passing the install-ping signing key from the `POSESTUDIO_PING_KEY` repository secret (see below). The build puts the compiled `shaders/` next to the exe. (The built-in library is NOT mirrored: a build only writes `Built-In.location` beside the exe, which points a developer's build at the source tree's `resources/assets` — see *The stock content* below.) Then the workflow **runs the automated tests** (`ctest`, with a 15-minute limit a test): a failed test stops the run and nothing is packaged. The test that needs what the runner does not have — a skeleton dump for the IK harness's figure phases — is reported as Skipped there, so run it on a development machine before tagging (`tools/README.md`); `render-engine-check` renders with the engine just built, on the processor (the runner has no graphics card).
3. Stages a deployable folder: exe + shaders + the built-in asset library — the source tree's `resources\assets`, copied as the folder `Built-In` (the name is read from `src/constants.h`) with its `Reflex`, `Materials`, `HDRIs`, `Backdrops` and `LUTs` folders (the step fails if one is missing, if a source folder, the base figures' `Reflex` folder or the `Materials` folder has no `license.txt`, or if the copy holds fewer than a hundred materials, twenty panoramas, twenty backdrop pictures or eight color LUTs — a checkout that brought the folders without their content; the location file is never copied) — and the **render engine**, `engines\cycles` as the build mirrored it beside the exe, less what a package does not need (two debug libraries nothing loads, Cycles's standalone `cycles.exe`, its copies of the Visual C++ runtime — the copy beside the exe serves the whole process — and the Universal CRT, which is part of Windows) — then `windeployqt --release --no-translations --no-compiler-runtime` adds the Qt runtime and plugins (platforms, sqldrivers, imageformats, styles, and `tls` — the Schannel backend the install ping's and the update check's HTTPS requests need). The step fails unless the four plugins the application cannot do without are there — the platform plugin, the SQLite driver, the Schannel backend and the JPEG decoder — and warns when windeployqt has made a plugin folder the installer's `[InstallDelete]` list does not name (see *The installer*). Then the **Visual C++ runtime**, app-local: every staged binary — the engine's included — is scanned with `dumpbin /dependents` and exactly the `msvcp140*`/`vcruntime140*` DLLs they import are copied from the same Visual Studio's `VC\Redist\MSVC\<ver>\x64\Microsoft.VC14x.CRT` — windeployqt's `--compiler-runtime` was a no-op on the runner (no `VCINSTALLDIR`) and would only have yielded `vc_redist.x64.exe`, an admin-rights installer the per-user setup can't run; the UCRT is part of Windows 10/11 and isn't shipped. Then the **Vulkan loader**: `vulkan-1.dll` is copied from the runner's `System32` — the SDK installer's VulkanRT helper installs it there, version-matched to the SDK the app was built against — together with its license as `licenses\VulkanRT-License.txt` (`packaging/licenses/`). The exe imports the loader, and a machine whose display driver has no Vulkan support has none; without a bundled copy Windows refused to start the app before `main()`, so such users never saw the viewport's "no Vulkan" fallback and never sent an install ping. The step fails if the DLL is missing or isn't the Khronos loader; should a future SDK stop installing the runtime, take `x64\vulkan-1.dll` from LunarG's `https://sdk.lunarg.com/sdk/download/latest/windows/vulkan-runtime-components.zip` instead (it carries the same license file). After that, every DLL the engine's binaries import must resolve — beside it, beside the exe, in System32 or as a Windows API set; the GPU drivers' own runtimes (`nvcuda.dll`, `amdhip64_*.dll`, `ze_loader.dll`), which only the optional GPU device modules import, are the exception — and a step of its own renders with the staged engine (`PoseStudioRenderCheck --engine dist\app\engines\cycles`), so a library loaded at run time that the staging dropped fails the run. Last, the **license texts**: the repo's `LICENSE` (AGPL v3) goes next to the exe as `LICENSE.txt`, with `LICENSE-ADDITIONAL-TERMS.txt` (the additional permission and terms, part of PoseStudio's license), `TRADEMARKS.md`, `LICENSING.md` and `CONTENT-LICENSE.md` (the license of the base figures in `Built-In\Reflex`, which are not under the AGPL) beside it, and `packaging/licenses/*.txt` into `licenses\` — the GPL v3 (`GPL-3.0.txt`, which the LGPL supplements) and LGPL v3 for Qt, the ICU and Mesa notices for the runtimes windeployqt ships beside it, the Vulkan loader's, the licenses of the open-source libraries compiled into the exe (GLM, VMA, the OpenXR loader with its JsonCpp, tinyobjloader, ufbx, cgltf, LightUSD with `LightUSD-third-party.txt` for the code it carries, nlohmann/json, miniz, stb, tinyexr), the render engine's — Cycles and the libraries it carries (`Cycles-third-party.txt`) and NVIDIA's OptiX SDK agreement (`NVIDIA-OptiX-SDK-LICENSE.txt`), see below — the license of the Lucide icon set the UI icons built into the exe are based on (`Lucide-LICENSE.txt`, the file as the Lucide project publishes it), and `NOTICES.txt`, the index, rendered with `QT_VERSION` (and its major.minor) so it names the exact Qt shipped and its source archive. LGPL v3 §4 asks for that prominent notice, the LGPL and GPL texts, and a way to relink against a modified Qt — the separate Qt DLLs are that mechanism — and Help → About Qt (`QApplication::aboutQt()`) is the runtime notice §4(c) asks for. Add a file to `packaging/licenses/` (and a line to `NOTICES.txt`) whenever a new redistributable joins the package, a new library is compiled into the exe, or third-party artwork is built into it. Two checks close the step: `PoseStudio.exe` must be a Windows GUI program (a console program would open a console window beside the application), and the staged application is **started once** as a smoke test (it is asked for a picture of its License window and should exit by itself). The smoke test only *warns* for now: once a manual run has shown the picture arriving on a runner, turn its two `Write-Warning` lines into `throw`.
4. Compiles `packaging/PoseStudio.iss` with Inno Setup (preinstalled on the GitHub runner image; the workflow falls back to `choco install innosetup` if it is missing), zips the portable variant, generates `SHA256SUMS.txt`, and uploads all three as the run's artifact; for a tag, the `publish` job then makes the GitHub Release from them. Only a tag build carries the install-ping signing key — a manual pipeline-test build ships keyless, so downloading and running its artifacts never counts as an install.

## The render engine

The Cycles render engine (`cmake/CyclesEngine.cmake`, `engines/cycles/`) is an opt-in part of a
build — `-DPOSESTUDIO_WITH_CYCLES=ON` — and **the release workflow builds it** (since 0.5.0):
a released PoseStudio renders with Cycles on the processor, on NVIDIA cards through CUDA, and on
RTX cards through OptiX, beside its built-in Cartoon engine. What that takes, in the workflow and
in `packaging/`:

- **Building it.** The configure fetches Cycles at `POSESTUDIO_CYCLES_TAG`, a sparse git-lfs
  checkout of Blender's precompiled libraries for it (about 0.55 GB; the runner has git-lfs),
  NVIDIA's CUDA compiler as its redistributable archives and the OptiX headers, all into
  `build/_deps`; the build compiles Cycles, a CUDA kernel for every NVIDIA generation in
  `POSESTUDIO_CYCLES_CUDA_ARCH` (by default Turing and later: the generations CUDA 13 supports;
  older cards need kernels from an older CUDA release, which wants an older MSVC) and the OptiX
  kernels, then mirrors the engine beside the exe as `engines\cycles`. The fetched folders each
  carry a completion stamp, `.posestudio-fetched`: a fetch that was interrupted is made again at
  the next configure (the CUDA archives are unpacked into `<folder>.partial` and renamed when
  whole), while a folder fetched for ANOTHER Cycles tag or CUDA version stops the configure with
  the name of the folder to delete — nothing is deleted for you. The downloads verify the
  server's certificate. The build step fails unless the engine's library, four CUDA kernels and
  the OptiX kernels are there.
- **Its cache.** Most of the job's time is the engine's first build, so `build/_deps/cycles-*`,
  the CUDA compiler and the OptiX headers are kept in the workflow's cache, keyed on the C++
  toolset's version and on `cmake/CyclesEngine.cmake` (which names the Cycles, CUDA and OptiX
  versions). It is saved right after the build — a later step that fails does not cost the next
  run the engine — and restored at the next run, which then compiles only the engine's bridge. A
  manual run on `main` fills it; a tag's run reads the default branch's caches. Bumping the Cycles
  tag (or a new toolset on the runner image) is a fresh fetch and a full build. There is no
  fallback key on purpose: a tree fetched for another Cycles release would stop the configure.
- **Staging it**: `engines\cycles` goes into the package as the build mirrored it (the
  application finds it next to the executable), about 150 MB, less what Cycles's install rules
  add that a package does not need (the debug-suffixed DLLs, `cycles.exe`, the VC runtime and
  the UCRT forwarders); the VC-runtime scan reads the engine's binaries too; every DLL the engine
  imports is checked to resolve; and the staged engine renders once (`PoseStudioRenderCheck
  --engine`). The installer's `[InstallDelete]` empties `{app}\engines` before an upgrade
  writes it, so a kernel or a library an older engine had does not stay.
- **Licenses**: Cycles itself is Apache 2.0 (`Apache-2.0.txt`, and the license texts of
  Cycles's own code travel inside the engine folder, `engines\cycles\license`).
  `packaging/licenses/Cycles-third-party.txt` lists the libraries the engine carries — the
  DLLs in its folder and what is compiled into them and into `PoseStudioCycles.dll` — with their
  versions, copyright notices and license texts, as Blender's own third-party license document
  for the same release states them (`release/license/license.md` of the Blender source at the
  Cycles tag; Blender's GitHub mirror serves it). **When the Cycles tag changes, regenerate it
  from that file at the new tag**, and check the engine folder for a library that is new or gone.
  `NOTICES.txt` has the engine's section.
- **NVIDIA's terms — releases ship the OptiX device (decided 2026-11-12).** The CUDA compiler
  is used at build time only (its redistributable archives; nothing of it is shipped but what a
  compiled kernel contains). The OptiX device is compiled against the OptiX SDK's headers, which
  are under NVIDIA's own license (the LICENSE file of `NVIDIA/optix-dev`, "Software Developer
  Kits, Samples and Tools License Agreement (with distribution rights)") — not an open-source
  one. Two sides to it:
  - *PoseStudio's side (AGPL v3)* is settled by **`LICENSE-ADDITIONAL-TERMS.txt`**: an
    additional permission under section 7 to combine PoseStudio with NVIDIA's OptiX and CUDA
    software (part A), beside the project's additional terms (part B). It is the copyright
    holders' to grant: contributions come in under the CLA, which gives the project the right to
    relicense them — **every contributor whose code is in the tree must have signed it** (checked
    2026-11-23: the one unsigned contributor's CMake lines, PR #22, were rewritten from scratch as
    `cmake/MirrorDirectory.cmake`; check again before each release, `git shortlog -sne`). The file
    ships next to `LICENSE.txt` in the package (the stage step copies it; the installer's license
    page is the AGPL's).
  - *NVIDIA's side* is the distributor's to meet, release by release:
    **(1) notify NVIDIA before the first release — DONE, filed 2026-11-12** (section 1.5
    requires notification before use in a commercial application; PoseStudio is free, but the
    project reserves commercial licensing). The web form at `developer.nvidia.com/sw-notification`
    was submitted for PoseStudio with "NVIDIA OptiX SDK 9.0.0 (used through the OptiX device of
    the Cycles 5.3.0 renderer); CUDA Toolkit 13.5.0 (build-time compiler for the GPU kernels)"
    and a planned release date of December 1, 2026; the confirmation is kept with the project's
    records. File it again if the engine moves to another OptiX major version.
    **(2) Ship NVIDIA's license text — DONE since 0.5.0**: `NVIDIA-OptiX-SDK-LICENSE.txt` in
    `packaging/licenses/` (the LICENSE file of `NVIDIA/optix-dev` at the OptiX tag the engine is
    built against: replace it when that tag changes) goes into the package's `licenses/` with a
    `NOTICES.txt` section saying that the engine's OptiX device incorporates
    NVIDIA software, in binary form, for use on NVIDIA hardware, under that agreement — section
    1.1(ii) allows distribution in binary form only and asks that recipients be bound to terms
    consistent with it. **(3) Never ship the OptiX headers or SDK themselves** (the build fetches
    them; they are not in the repository and not in the package). Section 2.1(xii) forbids use
    that would make the SDK "subject to an Open Source License": the additional permission above
    exists so that PoseStudio's license makes no such claim on it. Blender ships the same OptiX
    device in its GPL builds.
  **The license.** PoseStudio is AGPL v3 from the release after 0.4.4 (GPL v3 before). The
  package carries `LICENSE.txt` (the AGPL), `LICENSE-ADDITIONAL-TERMS.txt`, and in `licenses/`
  the GPL v3 text (`GPL-3.0.txt`), which the LGPL v3 that Qt is used under supplements.
  `-DPOSESTUDIO_CYCLES_OPTIX=OFF` remains the way to build without the OptiX device (CUDA and the
  processor remain); such a build needs none of the above. This is a maintainer's reading, not
  legal advice — have counsel look at it once.

A copy built WITHOUT the engine (a build from source with the option off) still works: its Render
window opens on the Cartoon tab and Render → Render Image makes a Cartoon render there, the
Cycles tab's Render button is greyed (its tooltip says why), and choosing the Rendered shading
mode says that this copy has no Cycles render engine.

## The AI Enhance helper

The Render window's AI Enhance pass runs in a program of its own, `engines\enhance\PoseStudioEnhance.exe`
(`cmake/EnhanceEngine.cmake`, `engines/enhance/`; `docs/AI_ENHANCE_PLAN.md` is its design record).
Like the render engine it is an opt-in part of a build from source and is in every download from
the first release that has AI Enhance:

- **The build**: the workflow configures with `-DPOSESTUDIO_WITH_AI_ENHANCE=ON`, which fetches
  stable-diffusion.cpp at the pinned commit with its ggml submodule (about 140 MB into
  `build/_deps/sdcpp-src`) and builds the helper as a CMake project of its own in
  `build/_deps/enhance-build` — ggml's Vulkan backend, its shaders compiled by the SDK's `glslc`,
  no OpenMP, no tuning to the build machine's processor — then mirrors it beside the exe as
  `engines\enhance`, with the models' descriptions in `engines\enhance\models`. The build step
  fails unless the helper and the standard model's manifest and the families' recipes are there.
- **Its cache**: `build/_deps/sdcpp-src` and `build/_deps/enhance-build` are cached like the render
  engine's folders, keyed on the C++ toolset and on `cmake/EnhanceEngine.cmake` with
  `engines/enhance/CMakeLists.txt` (what is fetched and how it is built). The helper's own sources
  are compiled again on every run. A manual run on `main` fills the cache; bumping the
  stable-diffusion.cpp commit is a fresh fetch and build.
- **Staging it**: the helper is a PROCESS, started with its own folder as its working directory,
  so the DLLs beside `PoseStudio.exe` are not on its search path: the Visual C++ runtime DLLs it
  imports (`dumpbin /dependents`, among them `msvcp140_codecvt_ids.dll`) and the Vulkan loader are
  copied beside it, and the import check requires them there (for an `.exe` under `engines`, a copy
  in System32 or beside the application does not count). A step of its own then starts the staged
  helper from its folder with only Windows's folders on `PATH` and requires its `ready` line; the
  runner has no graphics card, so the helper lists the processor alone, which is no failure. The
  installer's `[InstallDelete]` already empties `{app}\engines`.
- **No model is packaged.** The standard model (FLUX.2 klein 4B, its text encoder and its image
  decoder — Apache 2.0, about 4.8 GiB) is downloaded by the user from the Render window's first-use
  dialog, from the URLs pinned in `engines/enhance/models/flux2-klein-4b.json`, each checked
  against its SHA-256. A new model or a new revision of one is a change to that file, its sizes and
  checksums measured from the files themselves.
- **Its licenses**: stable-diffusion.cpp and ggml (MIT), and what stable-diffusion.cpp compiles in —
  Darts-clone and Oniguruma (BSD 2-Clause), utf8proc (MIT with the Unicode data license), the
  kuba--/zip library (MIT) — each have a file in `packaging/licenses/` and a line in the
  `NOTICES.txt` section *The AI Enhance helper*; nlohmann/json, miniz and stb are the application's
  own entries. When the pinned commit moves, read the helper build's objects
  (`build/_deps/enhance-build/**/*.lib`) and stable-diffusion.cpp's `thirdparty/README.md` for a
  library that is new or gone.

A copy built WITHOUT the helper still works: the AI Enhance tab is greyed, the Render AI button's
tooltip says *This copy of PoseStudio was built without the AI Enhance engine.*, and everything else is
as it was.

## The install-ping signing key

The app sends an anonymous install ping on every launch (`src/core/installping.h`), signed with an HMAC key that must never be committed. It reaches the build as the repository secret **`POSESTUDIO_PING_KEY`** (Settings → Secrets and variables → Actions), which the workflow passes to CMake as `-DPOSESTUDIO_PING_KEY=…`. Generate it once with `openssl rand -hex 32` (keep it to hex — it travels through a CMake compile definition) and use the same value as the server's verification key. If the secret is missing the workflow warns and the build ships with the ping disabled (an empty key never sends), so forks never ping. Rotating the key means updating the secret and the server together, then cutting a release — older builds keep signing with the old key and are rejected, which is the intended way to retire them from the count.

## Error reports: the key, the symbol map and the server

The app's error reports (`src/diagnostics/errorreporter.h`) are signed with **the same key as the install ping**: `POSESTUDIO_PING_KEY` reaches `errorreporter.cpp` as `POSESTUDIO_REPORT_KEY`, so there is no second secret, a build without the key sends no report, and rotating the key retires old builds from both. The endpoint is the CMake cache variable `POSESTUDIO_REPORT_URL` (`https://www.posestudio.io/report`).

**Keep the symbol map.** A crash report names places as `PoseStudio.exe+0x…`. The release build links with `/MAP`, and the workflow uploads `build/Release/PoseStudio.map` as the artifact **`PoseStudio-symbols-<version>`** (the map is not packaged). GitHub deletes a run's artifacts after 90 days: **download the map of every tagged release and keep it** with the release's other records — without it a crash from that version cannot be read. `python tools/errors/errors.py show <fingerprint> --map <that file>` resolves the frames.

**The server** (`server/errors/README.md` has the steps): create the four tables from `schema.sql`, define `POSESTUDIO_ERRORS_TOKEN` in the site's include (a long random string for the developers' view — NOT the ping key, which is in every release executable), and serve `report.php` at `/report` and `errors.php` at `/errors`, over HTTPS only. Change what a report holds in `systeminfo.cpp` / `errorreporter.cpp`, the `$rules` of `report.php`, the Preferences page's text and the manual's Privacy and Updates page together.

**Before the first release that carries it**: the manual's Privacy and Updates page is the user-facing statement of what is collected; if the website has a privacy policy, bring it in line (what a report holds, that it is sent only with consent, 180 days, deletion on request by install ID).

## The stock content

**Where it is.** Everything PoseStudio ships for its users to work with is ONE folder of the source tree: **`resources/assets`**, with a folder for each kind of asset. It is **committed to the repository like any other source** — a clone or a pull has all of it, and a release is built from exactly what the tagged commit holds.

| In `resources/assets` | What |
| --- | --- |
| `Reflex/` | the base figures (Reflex is PoseStudio's base character), with `About Reflex.txt` |
| `Materials/…` | the stock materials: `.psm` files with their `.png` icons, and their texture maps in each folder's `.textures` (the Physically Based set, and CC0 surfaces from [Poly Haven](https://polyhaven.com/)) |
| `HDRIs/<Source>/<Category>/` | the stock lighting environments: `.hdr` panoramas with `.jpg` previews, filed under where they come from — today `HDRIs/Poly Haven/` (CC0), which also holds the `Poly Haven.html` link and its picture, as `Materials/Poly Haven` does. The first level shows in the HDRI menu's headings (*Poly Haven / Studios*) |
| `Backdrops/<Source>/<Category>/` | the stock backdrop pictures for the Environment tab's Image mode: photographs of rooms, each in a landscape (`01`) and a portrait (`02`) crop, 3840 × 2560 — today `Backdrops/Wikimedia Commons/` (CC0), with its link and picture |
| `LUTs/<Source>/` | the stock color LUTs for the Render window's Post Processing tab: `.cube` tables — today `LUTs/PoseStudio/`, thirteen looks written by `tools/luts/make_stock_luts.py` from the formulas in that file (CC0; run the script again to change one, and commit what it writes) |

`assets` is the folder's name **for development only**. To the application it is the built-in library, which a user knows as ***Built-In*** — the name it has in the Asset Manager, and the folder it is installed as.

**To add or change stock content, work in that folder and commit.** A developer's build browses it directly — the build writes `Built-In.location` beside the executable, and the application reads the built-in library from the folder it names (`src/core/builtinlibrary.h`) — so what you put there is in the running application at once, with nothing to copy and no build needed. In such a build the built-in library is also *editable*: the Materials Library's **Rename**, **Move To Folder** and **Delete** work in it and keep a material's icon and textures together, and a material saved into a folder under `resources/assets/Materials` is a stock material. (In a packaged copy the same library is read-only to the application.) Never put content into a folder under `build/`: nothing reads it there.

**Where it goes on install.** With the application: `{app}\Built-In` (`%LOCALAPPDATA%\Programs\PoseStudio\Built-In` for the per-user installer), and the `Built-In` folder of the portable zip — the same five folders inside, `Reflex`, `Materials`, `HDRIs`, `Backdrops`, `LUTs`. Not into the user's Documents — `My PoseStudio Library` is the user's own and starts empty; the application lists the stock content and the user's together.

**Mind the size.** The content is binary — pictures — and git keeps every version of a binary file whole: replacing a picture adds its full size to the repository for good. Keep stock pictures optimized before they are committed (the set is about 260 MB), and prefer adding to it over re-saving what is there. GitHub rejects a single file over 100 MB and recommends keeping a repository under about 1 GB; if the stock content ever outgrows that — whole figures with their textures — move the big folders to Git LFS or to a repository of their own at that point. Keep it to content whose license allows redistribution with no strings (CC0, but for the Physically Based materials' preview pictures, CC BY 4.0 and credited), put the source's license beside it as `license.txt`, and note a new source in `ATTRIBUTIONS.md`, `packaging/licenses/NOTICES.txt` and the README's credits. Trace every picture to its source page and read the license there, not the file's embedded notes; and keep a picture's colors when stripping its metadata (convert a non-sRGB picture to sRGB first: the application reads every picture as sRGB).

(Up to 0.4.4 the stock content was the HDRIs alone, kept out of the repository as a zip on the `stock-content-v1` pre-release, which the workflow downloaded and the installer copied into the user's Documents. That release stays where it is so old tags still build; nothing reads it any more.)

## The installer

`packaging/PoseStudio.iss` (Inno Setup 6.3+). Key decisions, so they aren't accidentally undone:

- **Per-user install** (`PrivilegesRequired=lowest` → `%LOCALAPPDATA%\Programs\PoseStudio`): no UAC prompt, friendliest for testers.
- **`AppId` is a fixed GUID — never change it**, or upgrades will stop replacing existing installs.
- **The stock content installs with the application** — `{app}\Built-In`, with its `Reflex`, `Materials`, `HDRIs`, `Backdrops` and `LUTs` folders, part of the one `[Files]` entry for the staged folder — so an update replaces it and an uninstall removes it. **Nothing is written into the user's Documents**: `My PoseStudio Library` is the user's, and Windows may be syncing that folder to the cloud. (Up to 0.4.4 the stock panoramas were installed into `{userdocs}\My PoseStudio Library\hdri` with `onlyifdoesntexist uninsneveruninstall`. Those copies are the user's now: the installer neither updates nor removes them, and the HDRI menu lists a panorama that is in both places once.)
- **An upgrade adds and replaces; it does not remove — except what `[InstallDelete]` names.** That section empties the folders that are the application's alone before the new files go in: `{app}\shaders`, `{app}\engines` (the render engine) and the Qt plugin folders windeployqt makes (`generic`, `iconengines`, `imageformats`, `networkinformation`, `platforms`, `sqldrivers`, `styles`, `tls`), so a shader the build dropped, or a plugin a newer Qt renamed, does not stay beside the new ones — the new Qt would load a stale plugin it found there. When a Qt version makes another plugin folder, add a line for it (the workflow warns when it sees one the list does not name). The stock content is NOT emptied: a stock file that a later version renames or drops stays in `{app}\Built-In` on a machine that had the earlier version, beside the new one. If stock content is ever renamed or withdrawn, add the old names to `[InstallDelete]`, as was done for `Maquettes` (never a wildcard over the folder: a file a user put there is theirs).
- **The built-in library's old folder is cleared on upgrade** (`[InstallDelete]`): the library was a folder `Maquettes` up to 0.4.4 and is `Built-In` since (with the base figures in its `Reflex` folder), and an installer only adds and replaces files — so the five files PoseStudio shipped in `{app}\Maquettes` are deleted, and the folder if that leaves it empty. Anything a user put there stays. The installed folder's name is said once, in `Constants::BUILTIN_LIBRARY_DIRNAME` (`src/constants.h`): CMake and the workflow's staging step read it from that line, and both stop with a message if they cannot find it. A portable zip unpacked over an older copy keeps the old folder, unused.
- No file associations are registered — `.duf`/`.obj` belong to other tools too; hijacking them would be hostile.

## Building the installer locally (optional)

CI is the source of truth, but for debugging: build Release, run `windeployqt --release --no-translations --no-compiler-runtime` on a staged copy of the exe (+ `shaders/`, a copy of `resources/assets` as `Built-In/` — the imported `Microsoft.VC14x.CRT` DLLs, `vulkan-1.dll` from `System32`, `LICENSE.txt`, `LICENSE-ADDITIONAL-TERMS.txt`, `TRADEMARKS.md`, `LICENSING.md`, and `licenses\` from `packaging/licenses/`; NOT `Built-In.location`), then:

```powershell
& "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" `
  /DAppVersion=0.0.0-local /DAppDir=<staged app dir> /DOutDir=<out dir> `
  packaging\PoseStudio.iss
```

## Code signing (future)

Builds are unsigned, so users see the SmartScreen "Windows protected your PC" warning (the docs walk them through it). When download friction matters more than it does today, the cheapest legitimate path is **Azure Trusted Signing** (~$10/month); signing would slot into the workflow between the Inno step and publishing (sign both the exe inside the staging dir and the final Setup.exe). Until then, `SHA256SUMS.txt` + public CI builds are the integrity story.
