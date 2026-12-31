# Installing PoseStudio

Welcome! This guide walks you through downloading, installing, and running PoseStudio on Windows — and what to do if something doesn't work. No technical knowledge is needed.

> **In a hurry?** Download [`PoseStudio-…-Windows-Setup.exe` from the latest release](https://github.com/PoseStudio/PoseStudio/releases/latest), run it (click **More info → Run anyway** if Windows warns you), and launch PoseStudio from the Start Menu. That's it.

---

## What you need

| | Requirement |
|---|---|
| **Operating system** | 64-bit Windows 10 or 11 |
| **Graphics card** | Any Vulkan-capable GPU — virtually every graphics card from 2016 onward (NVIDIA GTX 600+, AMD GCN+, Intel Skylake+) — with reasonably current drivers. Without one, PoseStudio still opens, but the 3D viewport shows an error instead of the scene |
| **Rendering on the graphics card** (optional) | An NVIDIA GeForce GTX 16 or RTX 20 series card or newer, with a current driver — RTX cards render fastest. Without one, Cycles renders on the processor, which works on any computer |
| **AI Enhance** (optional) | A graphics card with a Vulkan driver and room for the model, which takes about 5 GB of the card's memory while it works; and about 5 GB of disk space for the model, downloaded the first time you use it |
| **Disk space** | About 700 MB, and about 5 GB more for AI Enhance's model if you use it |
| **Administrator rights** | **Not needed** — PoseStudio installs into your own user account |

macOS and Linux versions are planned but not available yet — the code is built to be portable, and packaged builds will follow. [Watch the repository](https://github.com/PoseStudio/PoseStudio) to be notified.

---

## Step 1 — Download

Go to the **[latest release page](https://github.com/PoseStudio/PoseStudio/releases/latest)** and, under **Assets**, download:

| You want… | Download this file |
|---|---|
| **The app, installed normally** (recommended) | `PoseStudio-<version>-Windows-Setup.exe` |
| A no-install folder you can put anywhere (USB stick, etc.) | `PoseStudio-<version>-Windows-Portable.zip` |
| To verify your download's integrity | `SHA256SUMS.txt` |

Your browser may warn that the file "isn't commonly downloaded." That's expected for a small project — choose **Keep** (in Chrome/Edge you may need to click the download, then **⋯ → Keep → Keep anyway**).

## Step 2 — Run the installer

Double-click the downloaded `PoseStudio-<version>-Windows-Setup.exe`.

### "Windows protected your PC"?

The first time you run it, Windows SmartScreen will likely show a blue screen saying **"Windows protected your PC"**. This is normal and expected:

1. Click **More info**
2. Click **Run anyway**

**Why does this happen?** Windows shows this warning for any program whose publisher hasn't bought a code-signing certificate (they cost hundreds of dollars a year). PoseStudio is a young open-source project and doesn't have one yet. You don't have to take our word for what's in the installer, though — it is built automatically and in public by [GitHub Actions](https://github.com/PoseStudio/PoseStudio/actions) directly from [the source code in this repository](https://github.com/PoseStudio/PoseStudio), and every release ships a `SHA256SUMS.txt` so you can verify your download matches what CI produced.

### The installer itself

Click through the wizard — accept the license (PoseStudio is free software under the GNU AGPL v3), optionally add a desktop icon, and click **Install**. There's no administrator password prompt: PoseStudio installs into your own user account.

At the end, leave **Launch PoseStudio** checked and click **Finish**.

## Step 3 — First launch

PoseStudio opens under its splash screen — click anywhere to dismiss it (the first time a version starts, a **What's New** window with that version's release notes opens next). You should then see the PoseStudio window: a 3D viewport with a floor grid on the left and a side panel on the right with its tabs — **Asset Manager**, **Transform**, **Materials**, **Materials Library**, **Soft Body Physics**, **Environment**, **Lights** and **Camera** (the render settings, the cartoon style and the post processing are tabs of the **Render** window, **F12**). Some things to try (the built-in manual — **Help → User Manual**, or **F1** — has the rest):

- **Orbit the camera** — left-drag in the viewport; scroll to zoom; middle-drag to pan. Blender-style view keys: **1** / **3** / **7** for the front / right / top view (**Ctrl** for the opposite side; these flat views zoom and pan but never turn), **9** flips the view, **5** goes back to the Perspective View where you left it, **Ctrl+5** resets the view you are in, **.** frames the selected object.
- **Import a figure or model** — File → Import, or double-click an asset in the Asset Manager. The selected object wears a blue outline; click another object to select it, or empty space to clear the selection.
- **Pose a figure** — grab any part of the figure (a hand, a foot, the hips, the head…) and drag: the whole body follows with full-body IK — the feet stay planted, she balances and steps, and the hips taken down and forward kneel her, down and back sit her. **Ctrl+drag** moves just the limb you grabbed (on the torso it bends the torso alone; on the hips it moves the whole figure as she is posed). To turn one joint, select it and press **B**, **S** or **T**, then move the mouse to bend, tilt or twist it (click to keep, **Esc** to cancel) — or set it by number on the **Transform** tab. **P** pins the selected joint. The manual's *Poses Step by Step* page shows how to make every pose.
- **Change the lighting** — open the **Environment** tab (right side) and pick a different HDRI environment from the thumbnail picker. The stock lighting environments come with the application, and so does a library of materials (the **Materials Library** tab).

### Where things end up

| What | Where | Safe to delete? |
|---|---|---|
| The application | `C:\Users\<you>\AppData\Local\Programs\PoseStudio` | Use the uninstaller instead |
| The stock content that comes with it (base figures, materials, lighting environments, backdrop pictures, color LUTs) | The `Built-In` folder inside the application's folder | No — it is part of the application; an update replaces it |
| **Your content library** (the HDRIs you add, the materials you save) | `Documents\My PoseStudio Library` | It's yours — but deleting it removes your content |
| Settings + asset database | `C:\Users\<you>\AppData\Roaming\PoseStudio` | Yes — resets the app to defaults |

### Privacy — the install ping

Each time it starts, PoseStudio sends one small request to `posestudio.io` saying that this installation exists. It carries a random install ID (generated on first launch, not tied to you), the app version, your operating system and CPU type, whether the app was installed or runs portable, the Qt library version it was built with, and the time of the ping — nothing else. No names, no file names, no usage data, and it never slows the app down or blocks anything. It's how we count active installs and see which versions people are on.

To switch it off: **Edit → Preferences → General** and untick *Send an anonymous install ping*. The same page shows your install ID and exactly what is sent.

A few seconds after it starts, PoseStudio also asks GitHub whether a newer release exists, and shows a message with a link to the download page when one does. Nothing but the request itself is sent. *Check for updates at startup*, on the same Preferences page, switches it off.

When something goes wrong — a crash, a file that will not import, a render that fails — PoseStudio can send an **error report** to its developers. It asks first, once, and sends nothing until you have said yes; *Send error reports* on the same Preferences page changes the answer at any time and shows an example. A report says what failed, which versions of PoseStudio and of your operating system you use, what your processor, memory, screens and graphics card are, and the last lines of PoseStudio's log; file and folder names, your user name and your computer's name are taken out, and nothing of your content is sent. PoseStudio also keeps a log of each session on your computer (**Help → Open Log Folder**), which stays there. The manual's *Privacy and Updates* page has the details.

---

## The portable version

If you chose the `…-Portable.zip` instead:

1. Unzip it anywhere (e.g. `C:\Apps\PoseStudio` or a USB drive) and run `PoseStudio.exe` from the unzipped folder (same **More info → Run anyway** note as above).
2. That is all. The stock content — the lighting environments, the materials, the backdrop pictures, the color LUTs, the base figures — is in the `Built-In` folder of the unzipped folder, and the app reads it from there. (Versions up to 0.4.4 asked you to copy a `stock-content\hdri` folder into your Documents; that step is gone.)

## Updating

Just download and run the new version's installer — it upgrades your existing install in place. Your content library, preferences, collections, and favorites are all kept. (Portable users: unzip the new version over — or next to — the old folder; your library and settings live outside it and are untouched.)

## Uninstalling

**Settings → Apps → Installed apps → PoseStudio → Uninstall** (or Start Menu → right-click PoseStudio → Uninstall).

The uninstaller deliberately does **not** delete your personal content or settings. For a complete removal, also delete:

- `Documents\My PoseStudio Library` (your content; a version up to 0.4.4 also put its stock HDRIs there)
- `C:\Users\<you>\AppData\Roaming\PoseStudio` (settings + asset database)

---

## Troubleshooting

**The viewport shows an error message instead of a 3D grid.**
Your GPU driver's Vulkan support couldn't be initialized. Update your graphics drivers ([NVIDIA](https://www.nvidia.com/drivers) / [AMD](https://www.amd.com/en/support) / [Intel](https://www.intel.com/content/www/us/en/download-center/home.html)) and restart. This can also happen on virtual machines and on very old GPUs (pre-2016) without Vulkan support.

**The Environment panel's HDRI picker is empty.**
The stock environments come with the application, in `Built-In\HDRIs` inside its folder (the panoramas are from Poly Haven, and stand in its `Poly Haven` folder); if that folder is missing, install PoseStudio again (or unzip the portable version again). Your own go into `Documents\My PoseStudio Library\HDRIs` (`hdri` in a library made by a version up to 0.4.4): any `.hdr` or `.exr` panorama you drop there (subfolders become categories) appears in the picker immediately — free ones are at [Poly Haven](https://polyhaven.com/hdris).

**My antivirus flagged the download.**
Unsigned new executables sometimes trip heuristic scanners (the same root cause as the SmartScreen warning). Verify your download against `SHA256SUMS.txt` from the release page — in PowerShell: `Get-FileHash .\PoseStudio-<version>-Windows-Setup.exe` — and compare the hash. If it matches and your scanner still objects, you can [check the file on VirusTotal](https://www.virustotal.com) and report the false positive to your AV vendor.

**Something else?**
Ask in [GitHub Discussions](https://github.com/PoseStudio/PoseStudio/discussions) or on [Discord](https://discord.gg/SaKvt9aYCM) — we're friendly, and "this didn't work on my machine" reports are exactly what this release is for.

---

## 💬 Tell us what you think

PoseStudio is in early development, and this build exists **so you can try it and tell us about it**. Nothing is too small to mention — especially the moments where you got stuck or something surprised you:

- **[Leave usability feedback](https://github.com/PoseStudio/PoseStudio/issues/new?template=usability_feedback.yml)** — a short guided form
- **[Report a bug](https://github.com/PoseStudio/PoseStudio/issues)**
- **[GitHub Discussions](https://github.com/PoseStudio/PoseStudio/discussions)** for ideas and questions
- **[Discord](https://discord.gg/SaKvt9aYCM)** to chat with the community

Thank you for trying PoseStudio! 🎉
