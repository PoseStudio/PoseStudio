## 📥 Download & Install

**Most people want this file → [`PoseStudio-{{VERSION}}-Windows-Setup.exe`](https://github.com/PoseStudio/PoseStudio/releases/download/v{{VERSION}}/PoseStudio-{{VERSION}}-Windows-Setup.exe)**

### 🛡️ Heads-up: Windows will warn you. Nothing is wrong with the download.

> [!IMPORTANT]
> When you run the installer, Windows shows a blue **“Windows protected your PC”** screen.
>
> ### 👉 Click **More info** → **Run anyway**. That's it.
>
> **This is not a virus warning.** Windows SmartScreen shows that screen for *every* installer it hasn't seen from a paid, certificate-signed publisher — PoseStudio is a free open-source project and hasn't bought a code-signing certificate yet. The warning is about our paperwork, not about the file.
>
> **What you can check instead, which a certificate would never give you:**
> - Every file below is compiled **in public** by [GitHub Actions](https://github.com/PoseStudio/PoseStudio/actions) straight from this repository — the build log and every line of source are open.
> - `SHA256SUMS.txt` (in the Assets list) lets you verify your download matches that build, byte for byte.
> - The installer needs **no administrator rights** and installs only into your own user account.
>
> 📖 [What the warning says and exactly what to click →](https://github.com/PoseStudio/PoseStudio/blob/main/docs/INSTALL.md#windows-protected-your-pc)

1. **Download** `PoseStudio-{{VERSION}}-Windows-Setup.exe` (from the **Assets** list below).
2. **Run it** and click through the blue warning as above (**More info → Run anyway**).
3. **Click through the installer** (no administrator password needed) and launch PoseStudio from the Start Menu.

Full step-by-step instructions, including what the SmartScreen warning says and troubleshooting help: **[Installation Guide](https://github.com/PoseStudio/PoseStudio/blob/main/docs/INSTALL.md)**.

| You want… | Download |
|---|---|
| **The app, installed normally** (recommended) | `PoseStudio-{{VERSION}}-Windows-Setup.exe` |
| A no-install folder you can put anywhere | `PoseStudio-{{VERSION}}-Windows-Portable.zip` |
| To verify your download | `SHA256SUMS.txt` |

**System requirements:** 64-bit Windows 10 or 11, and a Vulkan-capable GPU (virtually any graphics card from 2016 onward) with reasonably current drivers. Photoreal renders with Cycles use an NVIDIA GeForce GTX 16 or RTX 20 series card or newer when there is one (RTX cards fastest), and the processor otherwise. AI Enhance (optional) needs a graphics card with about 5 GB of memory free while it works, and about 5 GB of disk space for its model.

**Privacy:** each time it starts, the app sends a small anonymous ping (a random install ID, the version, your OS/CPU type, installed-vs-portable, the Qt version, and the time — nothing else) so we can count active installs. A few seconds after it starts it also asks GitHub whether a newer release exists (the request alone). Switch either off any time in Edit → Preferences → General. When something goes wrong (a crash, a failed import) the app can send an error report — only after you have said yes, with file names and your name taken out and nothing of your content in it; the same page has the switch and an example. The only other download is one you ask for: AI Enhance's model, fetched from Hugging Face when you click **Download**. AI Enhance itself runs on your own computer — nothing of your scene or your pictures is sent anywhere.

## 💡 Quick Tips — the stuff that isn't obvious

- 🖱️ **Camera** — left-drag empty space to orbit, scroll to zoom, middle-drag to pan. Blender-style view keys: **1** / **3** / **7** for the front / right / top view (**Ctrl** for the opposite side; these flat views zoom and pan but never turn), **5** back to the Perspective View, **9** flips the view, **.** frames the selected object. Every view remembers where you left it; the 🏠 button (top-right of the viewport) resets the view you are in.
- 🗂️ **Scene, Create, Properties** — the **Scene** panel at the top right lists everything in the scene; click a row to select it, and the **Properties** tab under it shows that thing's settings: place, turn, scale and size, a joint's dials, a light, a camera. The **Create** menu adds primitives, lights and cameras.
- 🎥 **Cameras** — **Create → Camera** places a camera where you are looking from. It joins the View list, and the Properties tab sets its lens, depth of field, exposure and white balance as on a real camera; a render is made through the camera you are looking through.
- 🔵 **Selection** — the selected object wears a blue outline. Click an object (or one of a figure's joints) to select it; click empty space to clear the selection. Orbiting never changes it. **Delete** removes the selected object, and **Ctrl+Z** brings it back.
- 🦴 **Posing — the magic one:** just grab the figure's joints directly (hand, elbow, knee, head…) and drag. There's no visible skeleton by default, but every joint is grabbable — the part you grab lights up blue — and the whole body follows naturally: feet stay planted, balance is automatic. Keep dragging sideways and the figure *steps and walks* to follow. Pull a hand beyond reach and the figure lifts off and hangs. Drag the hips downward for a crouch, down and forward for a kneel, down and back for a sit. **Ctrl+drag** moves just that limb (on the torso it bends the torso alone; on the hips it moves the whole figure); **Shift+click** selects several joints and **Shift+drag** moves them together; press **B**, **S** or **T** and move the mouse to bend, tilt or twist the selected joint (click to keep, Esc to cancel), or set it by number on the Properties tab.
- 📌 **Pin joints** — select a joint and press **P** (or right-click → Pin Joint). Pinned joints stay exactly put while you drag everything else — plant a hand on a table and crouch under it. Pins save with poses.
- 🎯 **Depth while posing** — roll the mouse wheel *while dragging* a joint to push it away from the camera or pull it toward you; it stays under the pointer, and the body follows.
- 🪞 **Mirror & reset** — Edit → **Mirror Pose** swaps the left and right sides; **Mirror Limb to Other Side** copies the selected arm or leg across; **Reset Selected Joint / Reset Limb / Reset Pose** put things back at rest. Right-click a joint for the per-joint ones. All undoable.
- 🎭 **Importing figures** — File → Import → .DUF for a native figure, or .FBX, .GLB, .USD or .VRM for a rigged character from another tool (it is read into PoseStudio's rig standard and poses the same way); or double-click one in the Asset Manager. If a native figure asks, point it at your content folder once — it's remembered.
- 💇 **Hair** — long hair hangs and moves as you pose her (Soft Body Physics tab → **Hair** for how stiff, heavy and swingy it is). To give a figure a hairstyle, import a hair preset (.duf) with her in the scene: it is fitted onto her as an object of its own, and a click on it selects it for the Materials tab.
- 🎨 **Materials** — the Materials tab lists the selected object's materials: **Ctrl**- or **Shift**-click several to edit them at once, and click a material's eye to hide it.
- ⬇️ **Ground button** — drops a floating figure onto the floor. In actual free fall.
- 💾 **Poses** — File → Save Pose / Load Pose. **Ctrl+Z / Ctrl+Y** undo and redo — poses, lighting, material and light edits alike.
- 🌅 **Lighting** — Environment tab (right side) → click the environment name for the thumbnail picker: the stock environments come with the app. Drop your own `.hdr`/`.exr` files into `Documents\My PoseStudio Library\HDRIs` — subfolders become categories. And any number field: drag left/right to scrub, click to type.
- 🖼️ **A picture or a color behind the figure** — Environment tab → Backdrop → Mode **Image**, then **Browse…**: a photograph stands behind her in every shading mode and in a render, with her floor shadow on it. Stock room photographs come with the app. Mode **Color** puts one color there, or a linear or radial gradient of two.
- 📸 **Photoreal renders** — press **F12** (or the Render button at the left of the viewport's strip) and Cycles path-traces the scene as the viewport frames it, on an NVIDIA card if there is one. Pick *Rendered* in the shading picker to watch the path-traced picture live while you work. In the Render window the mouse wheel zooms into the picture and a double-click shows it at actual size.
- 🎞️ **Post processing** — the Render window's **Post Processing** tab finishes the render: exposure and color, color LUTs, a vignette and lens effects, bloom, sharpening and film grain. A finished Cycles render follows the sliders at once, and holding **Compare** shows it without them. The viewport always shows the scene without post processing.
- ✨ **AI Enhance** — in the Render window, the **AI Enhance** tab and **Render AI** turn a Cycles render into a picture that looks photographed. It runs on your own graphics card; the model (about 5 GB) downloads the first time you use it.
- 🖍️ **Cartoon** — the Render window's **Cartoon** tab sets the style and **Render Cartoon** makes the picture: a cartoon or a line drawing, at any size, in a moment. Pick *Cartoon Shaded* in the shading picker to preview it in the viewport.
- 🎨 **Shade modes** — the picker at the viewport's top-right: photoreal PBR, textured, cartoon, matcap, clay, lighting-only, silhouette, wireframes (including a hidden-line one), and data views for albedo, ambient occlusion, roughness, specular, normals, and UVs. View → Show Skeleton overlays the bone cage.

## 💬 We want your feedback!

This release exists so you can try PoseStudio and tell us what's confusing, broken, or missing:

- 🗣️ [Leave usability feedback](https://github.com/PoseStudio/PoseStudio/issues/new?template=usability_feedback.yml) — even "I couldn't figure out how to X" is gold
- 💬 [Join our Discord](https://discord.gg/SaKvt9aYCM) or [GitHub Discussions](https://github.com/PoseStudio/PoseStudio/discussions)
- 🐛 [Report a bug](https://github.com/PoseStudio/PoseStudio/issues)

See the [CHANGELOG](https://github.com/PoseStudio/PoseStudio/blob/main/CHANGELOG.md) for the detailed list of what's new in this version.

---
