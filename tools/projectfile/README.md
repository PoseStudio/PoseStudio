# Project and pose file check

A standalone guard for the two scene files the application writes itself: the `.pss` project
(`src/viewport/scene/projectfile.cpp`) and the `.pose` file (`src/viewport/scene/posefile.cpp`),
with how both are saved (`src/viewport/scene/textfile.h`).

## PoseStudioProjectFileCheck (`roundtrip.cpp`)

Round-trip and rejection checks for the file-format contracts. The tool prints one line a check
and, last, how many ran and how many failed.

**The project**

- **The round trip.** A fully-populated `ProjectDocument` — a posed figure with a pin, a root
  translation, a transform and a material override (every value, a chosen and a cleared texture
  slot, three overlays, the smoothing, Flip Normal), a second figure at its defaults, an
  environment with every lighting dial off its default, four lights, the cartoon renderer's
  settings and a camera — is written, read back and compared value for value, bit for bit. It
  also carries joined pins, a figure's fitted hair with its material edits, a hidden material and
  the backdrops; the scene cameras with every view's place, and the post processing, have checks
  of their own (below).
- **Rejections.** Bad JSON, a wrong format marker, a higher version and a missing file are
  refused; a file with no sections reads as the defaults.
- **Errors that say where.** A malformed value is refused with the entry's number and name and
  the value's key in the message.
- **Forward compatibility.** Unknown fields at every level are ignored, an unknown texture slot,
  overlay blend or light kind is read past, absent values keep their defaults; a malformed
  overlay or light, or lights that are no list, reject the file.
- **A name that is not valid UTF-8** (a zone or a bone named in another encoding) is written with
  the replacement character, and the file still reads.
- **The keys a zone names.** The reader records them, and a project from an older build, which
  names fewer values, leaves the ones it does not name at the re-imported zone's own.
- **Value ranges.** A number past its type's range (1e39 for a float) rejects the file; one
  outside the range its value can take is held to that range, and one inside it that the tab's
  rows do not reach (a default, an importer's value) is kept.
- **The view.** The shade mode a scene was saved in, by its picker row's NAME (`"view": {
  "shadeMode": "Cartoon Shaded" }`), for every row through a round trip; a document that names
  none writes no `view`, and a file without one — every project saved before the key — reads as
  naming none: the application then opens the scene in the DEFAULT mode (PBR Shaded), never in
  the mode the viewport happened to be in. A name this build has no row for is kept as written
  and is no row (the application shows the default mode and says so in its log); a mode that is
  no text, or a `view` that is no object, rejects the file.
- **The cartoon settings.** Every value through a round trip, absent = the defaults, a value out
  of its range brought into it; every style found as itself, inside the settings' ranges, and
  kept through a file; the ink and the paper grey at Saturation 0.
- **The cameras and the views.** Every camera's fields through a round trip, values brought within
  their limits, the view that was being looked through and every view's place; a project from
  before the views opens by its one camera framing.
- **The post processing.** Every value, the five tint colors, the colored grain and the LUT's path
  through a round trip, absent = the defaults, a value out of range brought into it, an unknown
  key passed over; a malformed value rejects the file, naming it.
- **Every value of a material.** A zone with every field, color, layer switch and texture slot
  off its default (the material's own tables are walked: `tools/common/materialvalues.h`, shared
  with the material file's check) comes back value for value, every key it wrote is recorded as
  named, and a zone that names one key changes that one value — for every key there is. A value
  added to the material and forgotten in the codec, or in the reader's list of names, fails here.

**The pose file**

- A round trip that comes back bit for bit — rotations, a root translation, pins, a bone's name
  with spaces in it — and the reader's line rules: a line cut short, a value that is no number
  or no finite one, and a missing file are each no pose at all.

**Saving, for both**

- A save over an existing file leaves exactly the new text and no temporary file beside it; a
  save that cannot be made (a folder that is not there, a target that is a folder) returns false
  and leaves what was there.
- A document or a pose with a number that is not finite is not written, and the file that was
  there keeps its bytes.
- A path with characters outside the system's code page is written and read.

## Running it

```
PoseStudioProjectFileCheck                  run the checks
PoseStudioProjectFileCheck --keep <folder>  ... and leave every file they write in <folder>
```

Every file a run writes goes to a folder of that run's own under the OS temp directory, removed
when the run ends — or, with `--keep`, to the folder named, which is left as it is: the way to
look at what the writers write, or to compare two builds' files byte for byte. No document holds
a path of the machine it runs on.

It compiles only the codecs — `scene/projectfile.cpp` and `scene/posefile.cpp` with what a
project's document is made of: the material's own codec and name tables (`materialjson.cpp`,
`materialparams.cpp`, `materialoverlay.cpp`) and the cartoon settings (`toonsettings.cpp`), over the header-only GLM and
nlohmann/json — no Qt, no Vulkan — so it runs anywhere the app builds. It is declared in
`cmake/Tools.cmake` and registered with CTest:

```
ctest -C Release -R project-file-check
```

Exit code = number of failed checks (0 = green; never 0 for a run in which no check ran).

## The window's side is checked in the application

What the codecs alone cannot show — a scene saved by the window, emptied with File → New and
opened again: the figure re-imported, its pose and pins restored, the document's
unsaved-changes flag, a bad file refused with the scene left intact, the shade mode a project
was saved in put up again (and the default mode for a file that names none) — is driven in the real
application by the scripted check `tools/ikscripts/check_project.txt` (see
`tools/ikscripts/README.md` for how the scripts are run). A figure that comes back wrong from a
`.pss` file is isolated with the two together: this check says whether the file holds what was
saved, the script whether the window restores what the file holds.
