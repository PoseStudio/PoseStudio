<a href="https://discord.gg/SaKvt9aYCM"><img src="https://discord.com/api/guilds/1509182819954458624/widget.png?style=shield" align="right"></a>
<!-- ALL-CONTRIBUTORS-BADGE:START - Do not remove or modify this section -->
[![All Contributors](https://img.shields.io/badge/all_contributors-8-orange.svg?style=flat-square)](#contributors-)
<!-- ALL-CONTRIBUTORS-BADGE:END -->
<img src="/docs/assets/images/logo_1.png" width="360" alt="PoseStudio">

**Welcome to the PoseStudio Open-Source Project**.

Our mission is to build a robust, community-driven platform for 3D character creation and scene production.

PoseStudio is an open-source project designed to support the full workflow of creating and customizing 3D characters, posing and animating them, and building complete scenes for rendering. It combines modern character creation tools, animation systems, and AI-assisted workflows into a unified environment. 

The goal is to reduce reliance on fragmented toolchains and provide a flexible, open ecosystem for 3D artists, content creators, and developers.

<img src="https://github.com/PoseStudio/PoseStudio/blob/main/resources/splash_screen_02.png">

## 📥 Download & Try It

[![Download for Windows](https://img.shields.io/github/v/release/PoseStudio/PoseStudio?style=for-the-badge&label=%E2%AC%87%20Download%20for%20Windows&color=314D7A)](https://github.com/PoseStudio/PoseStudio/releases/latest) [![Total Downloads](https://img.shields.io/github/downloads/PoseStudio/PoseStudio/total?style=for-the-badge&label=Downloads&color=2E7D4F)](https://github.com/PoseStudio/PoseStudio/releases)

PoseStudio is in early development, and we'd love for you to **try it and tell us what you think**. No build tools needed:

1. **[Download the latest release](https://github.com/PoseStudio/PoseStudio/releases/latest)** — grab `PoseStudio-<version>-Windows-Setup.exe` under *Assets*.
2. **Run the installer.** If Windows shows a *"Windows protected your PC"* warning, click **More info → Run anyway** — that's expected for a young open-source project without a paid code-signing certificate; every build is compiled in public by [GitHub Actions](https://github.com/PoseStudio/PoseStudio/actions) straight from this repository.
3. **Launch PoseStudio** from the Start Menu, import a figure, and start posing.

Needs 64-bit Windows 10/11 and a Vulkan-capable GPU (virtually any graphics card from 2016 onward). Photoreal renders with Cycles run on the graphics card with an NVIDIA GeForce GTX 16 or RTX 20 series card or newer, and on the processor of any computer. A portable no-install zip is also available on the release page. **Full instructions and troubleshooting: [Installation Guide](docs/INSTALL.md)**. macOS and Linux builds are planned.

**Privacy:** each time it starts, the app sends a small anonymous ping to posestudio.io — a random install ID, the version, your OS and CPU type, whether it was installed or runs portable, the Qt version it was built with, and the time of the ping — so we can count active installs and see which versions are in use. No names, no files, no usage data. You can switch it off in Edit → Preferences → General; details in the [Installation Guide](docs/INSTALL.md#privacy--the-install-ping). A few seconds after it starts, the app also asks GitHub whether a newer release exists (the request alone; a switch on the same page turns it off). And when something goes wrong — a crash, a file that will not import — the app can send an error report to posestudio.io, **only after you have said yes**: what failed, your versions, your hardware and the end of the app's log, with file names, your user name and your computer's name taken out and nothing of your content in it. The manual's *Privacy and Updates* page lists exactly what a report holds.

Tried it? **[Tell us what was confusing or delightful](https://github.com/PoseStudio/PoseStudio/issues/new?template=usability_feedback.yml)** — usability feedback is exactly what this early release is for — or join the conversation on [Discord](https://discord.gg/SaKvt9aYCM).

## <img src="/docs/assets/icons/sponsor.png" width="28" alt="get involved"> Get Involved

We are calling on anyone who can help with the project. Your support ensures that the future of character creation remains open, free, and constantly evolving. Let's build something extraordinary together! **<a href="https://discord.gg/SaKvt9aYCM">Join our Discord</a>**!

**Want to dive in right away?** Every task we need help with is an issue. Start with the **[👋 Start here](https://github.com/PoseStudio/PoseStudio/issues/44)** issue, or browse the **[🗺️ roadmap](https://github.com/PoseStudio/PoseStudio/issues/107)** of sixty-plus things to build — from no-code testing and good first issues to big projects like animation, scripting and the macOS port. **3D artists:** we're building PoseStudio's own base figures and need sculptors, riggers and texture artists — see **[the base figure issue](https://github.com/PoseStudio/PoseStudio/issues/108)**.

**Here are some of the important roles we need to fill.**

#### 1. Technical Roles
* **Lead Software Architect (Code Lead):** Oversees the overall codebase, reviews critical Pull Requests, establishes coding standards, and defines the technical roadmap.
* **Graphics / Engine Developer:** Focus entirely on the 3D viewport and its Vulkan rendering pipeline — shaders, real-time lighting, and viewport performance.
* **Animation Systems Engineer:** A highly specialized role focused on the mathematics and logic of 3D animation—specifically skeletal rigging, inverse kinematics (IK), forward kinematics (FK), blendshapes, and timeline interpolation.
* **I/O & Pipeline Specialist:** Dedicated to maintaining robust import and export pipelines for critical 3D file formats ensuring flawless handling of object and animation data.
* **UI/UX Developer:** This role focuses on making user friendly timeline, rigging, and posing controls that are intuitive, accessible, and responsive.
* **Integrations / Plugin Developer:** Develop, build and maintain bridge plugins for major software (like Blender, Unreal Engine, Unity, or Maya).
* **DevOps / CI-CD Engineer:** Manage repository automation, build release binaries for different operating systems (Windows, Mac, Linux), and configure automated testing suites in GitHub Actions.
* **Web, SEO & Infrastructure Lead:** Handle technical SEO, overall site architecture, and web security for the official PoseStudio Website **[https://posestudio.org/](https://posestudio.org/)**.
* **GitHub Administrator:** Manage the organization and repository settings, enforce security policies, and maintain smooth development workflows.

#### 2. Non-Technical Roles
* **GitHub Community Manager:** Manage our **[GitHub Discussions](https://github.com/PoseStudio/PoseStudio/discussions)**, issue triaging, and monitor overall community health.
* **Discord Administrator:** Manage our **[Discord Channel](https://discord.gg/SaKvt9aYCM)**.
* **Social Media Manager:** Engage with users on Reddit, Twitter, and other forums gathering community feedback.
* **Devlog & Content Coordinator:** Manages the public project logs and updates.
* **Documentation Lead:** Develop the user manual, tutorials API documentation, and onboarding guides.
* **Digital Artist/Designer:** Develop the aesthetic and visual communication of the project.
* **Financial Admin / Treasurer:** Manages the incoming funds from community sponsorships, updates the **[FINANCIAL_DISCLOSURE.md](FINANCIAL_DISCLOSURE.md)** ledger, and handles any platform fees or domain expenses transparently.
* **Legal Advisor / Open-Source Counsel:** Legal counsel specializing in open-source licensing, intellectual property, and copyright law.
* **Public Relations:** Manage and grow the PR footprint for the project.

#### 3. Becoming a Sponsor:
* **GitHub Sponsors:** Support the project by **[Becoming a Sponsor on GitHub](https://github.com/sponsors/PoseStudio)**
* **Patreon:** Contribute as a **[Sponsor on Patreon](https://www.patreon.com/c/PoseStudio)**

## What Works Today

PoseStudio is early in development, but the foundations are real and usable now:

* A **Vulkan-powered 3D viewport** with photoreal PBR shading, image-based lighting from HDR environments (`.hdr`/`.exr`), MSAA, HDR post-processing (bloom, ACES tonemapping, screen-space subsurface scattering), soft PCSS ground shadows, and nineteen selectable shade modes (PBR, a live path-traced **Rendered** mode, textured, cartoon, matcap, clay, lighting-only, silhouette, four wireframe variants including hidden-line, and data views for albedo, ambient occlusion, roughness, specular, normals, and UVs).
* **Rigged, morphable character figures** imported from their native scene format — per-surface physically-based materials, baked character-shape morphs, GPU dual-quaternion skinning, joint-driven pose correctives, Catmull-Clark subdivision, and follower addons (lashes, brows, replacement anatomy).
* **Rigged characters from FBX, glTF / GLB, VRM and USD files** — File → Import brings in a character with its meshes, materials and textures, standing on the floor at her true height. Its skeleton is read into PoseStudio's own **rig standard** (`docs/RIG_STANDARD.md`): every bone is given its role by the skeleton's structure (a VRM avatar's humanoid map is honoured), every joint the standard's rotation frame and anatomical range of motion (which these files do not carry), the rig's own helper bones are driven again, and the bones take the standard's names — so the whole posing system below works on it as on a native figure, and a pose saved on one conformed character loads on any other. Five rigging conventions have been worked through so far, each from FBX and from the Blender glTF/USD exports of the same characters.
* **Lights** — point, spot, area and sun lights of your own, beside the environment and the key light: Create → Light adds one, two metres from the figure and aimed at her; drag its marker in the viewport to carry it around her (it stays aimed), and set its temperature, gel, intensity, size, cone and direction on the **Properties** tab. The PBR viewport lights the scene with them at once; the Rendered mode and a render add their shadows.
* **Primitives** — the **Create** menu makes a cube, a wedge, a sphere, a cylinder, a cone, a torus, a capsule, a plane and two studio cycloramas (a floor that sweeps up into a wall, with or without a side wall) at the middle of the scene: objects like any imported model, with materials, a place, shadows and a row in the Scene panel. A null marks a spot with nothing to draw.
* **The Scene panel** — everything in the scene listed as a tree above the side tabs: figures, objects, splat scenes, lights and cameras, each with its icon, organized in collections you add and rename, arranged by drag and drop and listed in your order, by name or by kind. Every object and collection has an eye that hides it in the viewport, an arrow that keeps clicks in the viewport from selecting it, and a picture that leaves it out of renders; a figure's row opens to its bones, and a click on a bone selects that joint.
* **Cameras** — cameras of your own, each set like a real one: Create → Camera adds one where you were looking from, an entry of the viewport's View list; look through it and navigating moves it, set it on the **Properties** tab, keep it aimed at a figure or one of her joints, or switch on its headlamp. Sensor and focal length, a perspective, orthographic or fisheye projection, a shift lens, depth of field with aperture, focus distance and aperture blades (drawn in a Cycles render and the Rendered viewport mode), exposure by mode — automatic, manual by aperture, shutter and ISO, or aperture priority — and white balance by preset, temperature and tint. The viewport's own views — Perspective and six flat ones — each remember where you left them, the flat views pan and zoom and stay square, and the Home button resets the view you are in.
* **Post processing** — color adjustments (exposure, contrast, highlights and shadows, saturation, vibrance, hue), color grading with `.cube` LUTs and shadow / midtone / highlight tints, lens effects (distortion, chromatic aberration, a vignette, a soft-focus glow, flare), bloom and halation, sharpening, clarity, texture and dehaze, and film grain for the whole scene, on the Render window's **Post Processing** tab: part of every Cycles and Cartoon render (the viewport shows the scene without it), applied to a finished Cycles render as you move the sliders, without rendering again, with **Compare** to see the render without it.
* **A path-traced viewport** — the shading picker's **Rendered** mode runs the render engine in the viewport and keeps the picture up to date as you orbit, relight and pose: the render's own shadows, bounce light, skin and glass, while you work.
* **Final renders with Cycles** — Render → Render Image (**F12**) path-traces the scene exactly as the viewport frames it: the pose, the camera, the materials with their maps and overlays, the environment, the key light and your lights. Real shadows and bounce light, skin that scatters light beneath its surface, eyes behind clear refracting corneas, glass with depth. The picture appears as it renders in its own window while you go on posing; choose the size, the samples, the device (the processor, or an NVIDIA card through CUDA or OptiX) and denoising, then save a PNG, a JPEG or a linear OpenEXR — with a transparent background if you want one. The engine is a plugin beside the application, built on request (see [Building from Source](#building-from-source)).
* **Cartoon rendering** — any character or scene as a cartoon or a line drawing: flat colors, light cut into hard tones, ink lines found in the picture (outlines, creases, painted features), halftone or hatched shadows. The viewport's **Cartoon Shaded** mode is the live preview and the Render window's **Cartoon** engine draws the same picture at any size in a moment, with nothing to install. The Render window's **Cartoon** tab sets the look, from a Cartoon Level dial to eleven styles — Anime, Classic Cel, Comic Book, Ink Drawing, Manga, Pencil Sketch, Pencil Drawing and more. A project saved in the Cartoon Shaded mode opens in it.
* **AI Enhance** — a photorealistic version of a Cycles render, made on your own computer: the Render window's **AI Enhance** tab runs an image-editing model (FLUX.2 klein 4B, downloaded once on request, about 5 GB) over the render and gives back the same scene and character with true-to-life skin, eyes and light, keeping the render's framing, pose and exposure. A Strength dial and a seed, an editable prompt and a negative prompt with saved prompts, close-up passes for the hands, feet and face, large renders enhanced at their own size in tiles, a choice of graphics card or processor with the model fitted to the card's memory, four takes in a row to pick from (Make 4), up to two LoRAs (each told by its file which model it was made for), and image models of your own in one models folder laid out as ComfyUI's — so ComfyUI's own `models` folder can be shared. Nothing is sent anywhere.
* **Gaussian splat scenes** (`.ply`, `.splat`, `.spz`) — a photographed place or person reconstructed with 3D Gaussian Splatting imports as a static object and renders exactly as its trainers meant it: photoreal, with its own captured light, and a figure standing inside it is shaded and covered correctly. Place, turn and scale it from the Properties tab. In a render the figure is path traced *into* the capture, film-style: the capture is the plate, her edges are blended against it, her shadow falls on its floor, and whatever of it stands in front of her covers her.
* **VR Mode** (View → VR Mode) — see the scene in an OpenXR headset at true scale, standing on your real floor, and pose in it with the controllers: walk with the left stick, turn with the right, grab any joint with the trigger (the same full-body IK as the mouse), twist it with your wrist, pin / undo / redo / ground on the face buttons. Works with whatever OpenXR runtime is installed (Quest Link, SteamVR, Virtual Desktop); the desktop window mirrors the left eye.
* **Soft body physics** — breasts hang and settle with the pose (forward in a bow, spread lying on her back, toward the lower side on her side) and bounce with quick moves and the Ground button's landings, sized to the bust the figure actually has, and go on settling by themselves after you let go; an arm, a hand or a leg pressed against a breast moves it out of the way, squashes it and dents it where it lies, and a large breast held up from below rides up on the arm and flows over it; buttocks jiggle with the hips' movement and the thighs' flesh with the legs'; and where a knee or an elbow folds, calf and thigh (forearm and upper arm) press against each other and spread instead of passing through. It works on every rigged figure — native figures, and characters whose rigs have no breast bones at all (bipeds, game and avatar rigs), where the chest's own skin is moved. The **Soft Body Physics** tab switches and scales all of it.
* **Hair** — a character's long hair hangs from her head and moves with her: it falls straight down as she leans or bows, lies on her shoulders, back and chest and on the floor instead of passing through them, trails a quick move a little and settles, and keeps its curls; braids hang as ropes. A hair preset (`.duf`) imported with a figure in the scene is fitted onto her as an object of its own — shaped to her head, posed by her skeleton, selectable for the Materials tab, removable in one step and saved with the project. The Soft Body Physics tab's **Hair** group sets how firmly it keeps its style, how heavy it is and how freely it swings. It works for hair made of cards in native figures and in FBX, glTF, VRM and USD characters, and for a VRM avatar's spring bones.
* **Overlays: tattoos, marks and makeup** — layer images over a figure's skin in the Materials tab: a PNG painted on the figure's UV layout becomes a tattoo, freckles, a bruise or a scar, and a color with a mask a lipstick or an eye shadow, each with its own name, blend mode (Multiply by default, so the same image sits right on any skin tone), base color, opacity and opacity map (the mask), brightness, contrast, gamma, hue and saturation, a gloss, a metallic channel (gold leaf, metallic ink), and bump / normal / displacement images of its own, and a place of its own: move it across the skin, turn it, scale it. Any number of overlays per surface, reordered like an image editor's layers, live, undoable and saved with the project.
* **A Materials tab** — the selected object's materials (a figure's skin, eyes, lips; a prop's surfaces), in a list with a ball and an eye for each (click the eye to hide one; Ctrl- or Shift-click several to edit them together), as sliders, color swatches and texture-map slots on one physically based material model: metallic / roughness with the parameter set the industry's renderers share — base, specular (dual-lobe for skin), top coat, sheen, thin film, transmission, subsurface, emission, geometry, displacement, detail and tiling, each section with its own on/off switch. The viewport draws what it renders (anisotropy, coat, sheen, thin-film iridescence, glass-like transmission, emission); the rest is stored, renderer-ready, and saved with the project. Every change is one undo step, and files authored in the older specular/glossiness convention are converted at import.
* **A material library** — PoseStudio ships one: about a hundred physically based materials and seventy-two textured surfaces, beside thirty-five HDR lighting environments, in its *Built-In* library. The **Materials Library** tab browses those stock materials and your own library's `Materials` folder, and a double-click puts a material on the selected materials. **Save** on the Materials tab writes a material into your library as a `.psm` file with a path-traced ball for its icon. A saved material's textures are collected into a `.textures` folder beside it, and Rename, Duplicate, Move, Delete and Export Package keep the two together. MaterialX (`.mtlx`) materials and a content library's shader presets (one-surface `.duf` files) go on the selected materials the same way, through the tab's **Import**; its material presets (`.duf` files that set an object's named surfaces at once) put each surface on the material of its name; and a model that would come in faceted is smoothed by angle (**Smooth by Angle**, per material).
* **Interactive posing** — grab any part of the figure and drag; the part you grabbed lights up and the whole body follows (full-body IK, below). Ctrl+drag moves just the grabbed limb (or bends the torso alone; on the hips it moves the whole figure); **Shift**+click selects several joints and **Shift**+drag moves them together; press **B**, **S** or **T** and move the mouse to bend, tilt or twist the selected joint (click to keep, Esc to cancel), or set it by number on the Properties tab (where a figure is also placed, turned and scaled). Anatomical joint limits, pose correctives blending live, an optional skeleton overlay (View → Show Skeleton), several figures posable in one scene (the selected one wears a Blender-style blue outline; click an object to select it, empty space to clear), a Ground button that drops the figure to the floor in free fall, reset and mirror utilities, pose save/load with pins, and unified undo/redo.
* **Full-body IK that behaves like a body** — one whole-body solve in the figure's own joint space, every frame, inside the authored joint limits: the feet stay planted (the ball of the foot bears, the heel lifts when the ankle runs out), the weight stays balanced, and the figure **steps and walks** when you take it beyond its stance. Push the hips down and she **crouches**; down and forward and she **kneels**, knees landing on the floor; down and back and she **sits**; from a floor sit the chest lays her **down on her back** and sits her up; from a kneel the chest takes her **onto all fours**, and from there the hips onto her **belly** and up again; a foot slid back and the hips down make a **lunge**, a knee drawn up out of a kneel a **half kneel**. Hands, knees, the seat and the head become supports when they reach the floor. Body parts stop at each other's **skin**: a hand rests on a thigh, the small of the back, a cheek or the top of the head, a foot stops against the other foot, the thighs press together, joined wrists rest in the lap. The idle arms hang and the head stays up as the trunk moves. Pull a hand past its reach and she **lifts off** and hangs; lower her and she lands. **Pin** any joint (select it and press **P**) and it holds to microns through every other drag — pin the hips and she is **seated**, rocking on the seat like a person in a chair. **Pin Together** (**Shift**+**P**) pins joints to each other instead of to the scene — two hands kept together, a hand kept on a knee, both hands on a staff — and each end of the link can be moved to where on the body it is attached, such as the wrists rather than the base of the hand. A knee dragged swings over its planted foot; an elbow swivels about its hand; a foot dragged along the floor slides with the hips coming between the feet; the hips dragged sideways sway; a chest taken forward and down bows. All of it on every figure generation and on custom characters of any size, and every gesture is one undo step.
* **A user manual inside the app** — Help → User Manual (or **F1**): getting started, the interface, importing, navigating, every shading mode, materials, every lighting dial, your own lights and cameras, rendering, cartoon rendering, VR Mode, posing with step-by-step poses, pose and project files, the Asset Manager, preferences, a keyboard-and-mouse reference, privacy and updates, and troubleshooting — searchable, with the release notes as its What's New page. The first time a new version starts, a **What's New** window opens with that version's release notes (Help → What's New… reopens it).
  Help → Tutorials opens *Poses Step by Step*. Help → Support brings together the community, bug reporting, and troubleshooting links.
* **Wavefront OBJ import** with materials and textures, the MTL PBR extension included.
* An **Asset Manager** for browsing library folders, plus virtual Favorites with nested folders and drag-to-reorder, thumbnails, and search. A double-click opens an asset as what it is: a model, figure or capture is imported, a material goes on the selected materials, a pose onto the figure, a project opens, a panorama becomes the environment. Content-library scripts (`.dsa`) are **followed, never run**: a character's link opens her folder and imports her, a web link opens in the browser.
* A live **Environment panel** — HDRI selection with thumbnails, exposure/key-light/shadow/backdrop dials, a ground-projected dome mode, and a **picture backdrop**: a photograph behind the figure in every shading mode and in a render (Fill / Fit / Stretch, zoom, offset, brightness, contrast, saturation, blur), the figure's shadow falling on it.
* **File → New (`Ctrl+N`)** — resets the scene to a fresh launch: no models, lights or cameras, every view at its default, startup lighting and HDRI, default shade mode, skeleton off, cleared history.
* **Project files (`.pss`)** — File → Save / Save As / Open persist the whole scene as a small versioned document: every figure's source file, pose and transform, its material edits with their texture choices and overlays, the lights, the scene's cameras and where each view was left, the environment (HDRI, lighting dials and backdrop), the cartoon and post-processing settings, the hair fitted onto each figure, the shading mode and the camera framing. Opening re-imports the referenced files and restores everything; a figure, model or capture file that has moved can be located again, and unsaved changes are confirmed before New / Open / close (an import only adds to the scene, and asks nothing).

Not built yet: animation and a timeline, creating and morphing characters inside PoseStudio, clothing auto-fit, export to other applications, and a plugin API beyond the render engine's interface.

## <img src="/docs/assets/icons/features.png" width="28" alt="Key Features"> Key Features (the Plan)

PoseStudio is being designed as a complete end-to-end character creation and rendering platform. It will combine modern workflows, advanced animation systems, and open-source flexibility into a unified environment. This section is the whole plan, the built and the unbuilt alike: posing with full-body IK, pinning and balance, soft-body motion, collision handling, the real-time viewport, final renders inside PoseStudio, the asset library and the render-engine plugin interface are in the application today — [What Works Today](#what-works-today) is the list of what is — and the rest is where the project is going.

#### 1. Next-Gen Character Creation & Rigging
- Create and customize 3D characters with advanced morphing and rigging tools
- Intuitive morph blending for highly detailed characters and facial customization
- Smart joint-driven corrective morphs and tension mapping to preserve anatomical volume during extreme poses
- Superior auto-fitting systems that adapt clothing and accessories across a wide range of character shapes
- AI-assisted rigging and weight painting workflows for faster setup and iteration

#### 2. Complete Scene Building & Asset Management
- Import environments, props, and assets to build complete scenes
- Modern smart asset library with thumbnail previews, tagging, search, and metadata support
- Clean, non-destructive scene graph for organizing characters, props, lighting, and cameras
- Flexible packaging systems for creators, vendors, and downloadable content pipelines

#### 3. AI-Powered Posing & Animation
- Pose and animate characters with intuitive controls and modern IK systems
- Rock-solid IK/FK workflows with body pinning, center-of-gravity controls, and predictable posing behavior
- AI-assisted posing and motion generation for more natural animation results
- Native support for skeletal animation, blendshapes, cloth interaction, and soft-body dynamics
- Real-time collision handling and physics-based secondary motion systems

#### 4. Unified Lighting, Camera & Rendering Workspace
- Set up lighting, cameras, and composition inside a unified workspace
- Real-time viewport rendering with modern lighting and shader support
- Cinematic camera tools for framing, composition, and shot management
- Render final images without switching tools or using external applications
- Support for high-quality final-frame rendering directly inside PoseStudio

#### 5. Flawless Pipeline & Export Integration
- One-click export bridges for major DCC applications and game engines
- Reliable support for industry-standard formats including `.fbx`, `.obj`, `.gltf`, and related animation pipelines
- Maintain materials, rigs, morphs, and animation data across external workflows
- Cross-platform support for Windows, macOS, and Linux

#### 6. Fully Open Source & Extensible
- No vendor lock-in or restrictive licensing ecosystems
- Deep Python and C++ plugin extensibility
- Community-driven development and transparent project direction
- Support for custom render engines, tools, and third-party integrations

## <img src="/docs/assets/icons/contribute.png" width="28" alt="Contribute"> Contributor Skill Sets

We are at the very beginning of an incredible journey, and **we need your help to build it**. PoseStudio is a massive undertaking, and we are actively looking for passionate C++/Python developers, 3D technical artists, and AI engineers to join our growing community. If you want to be part of the open-source project that disrupts the 3D character industry, there is a place for you here.

Here are just some of the skills we need to make this happen:

#### 1. Core Development
* **Viewport & Graphics Rendering:** Help us build a smooth, real-time rendering viewport. Experience with Vulkan or other modern graphics APIs is highly desired.
* **Systems Architecture:** Work on the core scene graph, memory allocation, and undo/redo stacks.
* **Math & Physics:** Develop the algorithms required for inverse kinematics (IK), dynamic cloth simulation, and real-time collision detection.

#### 2. UI/UX & Frontend Design
* **Interface Design:** Wireframe and design logical layouts, toolbars, and property panels that handle dense amounts of functionality without overwhelming the artist.
* **Frontend Implementation:** Connect the UI designs to the backend engine (using frameworks like Qt), ensuring that sliders, menus, and node graphs are highly responsive.
* **Workflow Optimization:** Collaborate with 3D artists to map out common tasks (like weight-mapping a joint or dialing in a morph) and reduce the friction and clicks required to achieve them.

#### 3. Content Pipeline & Vendor Ecosystem
* **File I/O:** Extend the importers — `.obj`, `.fbx`, glTF / GLB, VRM, USD and the native figure format are read today — and build the exporters, which do not exist yet.
* **Vendor Tooling:** Develop the packaging and metadata systems that allow artists to bundle characters, clothing, and props into easily installable products.
* **Rigging Standards:** Collaborate with technical artists to define the universal base skeleton and morphing standards that all community clothing and poses will conform to.

#### 4. AI Integration
* **Automated Posing:** Integrate models that predict natural weight distribution, gravity, and muscle tension when a user moves a single limb.
* **Smart Rigging & Weight Painting:** Help develop AI-assisted tools that analyze a custom character mesh and automatically generate logical skeletal structures and weight maps.
* **Character Generation:** Work on the morphing engine that allows users to seamlessly blend AI-generated facial features and body types.

#### 5. Documentation & Testing
* **API & Plugin Documentation:** Help us write clear, comprehensive guides for the Python/C++ plugin API so other developers can build their own extensions.
* **Automated Testing (CI/CD):** Write unit tests and integration tests to ensure that new features don't break existing scenes or corrupt file exports.
* **Bug Squashing & Triage:** Dive into the issue tracker, replicate user-reported bugs, and submit pull requests with fixes.

For more information on how to contribute changes to this repo, see our **[CONTRIBUTING.md](.github/CONTRIBUTING.md)**

## <img src="/docs/assets/icons/community.png" width="28" alt="Community"> Community

Building a powerful tool requires a powerful community.

* **Discord:** Join the conversation on our **[Discord Channel](https://discord.gg/SaKvt9aYCM)**
* **Git Discussions:** Share feature requests and technical proposals in our **[GitHub Discussions](https://github.com/PoseStudio/PoseStudio/discussions/)**
* **Official Site:** Visit the Official **[PoseStudio Website](https://posestudio.org/)**
* **Support:** You can reach community support at **[community@posestudio.org](mailto:community@posestudio.org)**
* **GitHub Sponsors:** Support the project by **[Becoming a Sponsor on GitHub](https://github.com/sponsors/PoseStudio)**
* **Patreon:** Contribute as a **[Sponsor on Patreon](https://www.patreon.com/c/PoseStudio)**


## <img src="/docs/assets/icons/license.png" width="28" alt="License"> License

PoseStudio is free and open-source software under the **[GNU Affero General Public License v3.0](https://github.com/PoseStudio/PoseStudio/blob/main/LICENSE)** (AGPL v3). It comes with additional terms under section 7 of that license, which keep the project's attribution and name with every copy, keep its authors' names out of other people's advertising, and ask whoever gives customers a warranty for PoseStudio to cover its authors for it, and a permission to build and distribute it with NVIDIA's OptiX and CUDA software, which the render engine uses on NVIDIA graphics cards. Both are in **[LICENSE-ADDITIONAL-TERMS.txt](LICENSE-ADDITIONAL-TERMS.txt)**. Versions up to and including 0.4.4 were released under the GNU GPL v3 and remain available under it.

In short, you can use PoseStudio for anything, including commercial work, and sell what you make with it. If you distribute PoseStudio or a program built from any part of it, or let people use a modified version over a network, you must:

* publish the whole program's source under the same license,
* keep the attribution, and
* give your version a name of its own.

**[LICENSING.md](LICENSING.md)** explains this in plain terms.

* **Commercial licenses:** to build PoseStudio, or part of it, into a closed-source product or service, ask for a commercial license. See **[LICENSING.md](LICENSING.md#commercial-licenses)**.
* **Trademarks:** "PoseStudio" and its logo are trademarks of PoseFoundation LLC, and the open-source license doesn't cover them. See the **[trademark policy](TRADEMARKS.md)**.
* **Base figures:** PoseStudio's own base figures are under the **[PoseStudio Content License](CONTENT-LICENSE.md)**, not the AGPL. You can use them in your renders and sell what you make, and you can make and sell your own content for them. You can't redistribute the figures themselves, except as part of PoseStudio.

Copyright © 2026 PoseFoundation LLC and the PoseStudio contributors.

The binary releases also ship the [Qt framework](https://www.qt.io) under the LGPL v3, together with a few other open-source runtime components; their license texts and notices are in the `licenses\` folder next to the app (sources in [`packaging/licenses/`](packaging/licenses/)), and Help → About Qt shows Qt's own notice.

## Tech Stack & Resources

This project is built using the following core technologies and design resources:

* **Core Language:** C++ (C++17)
* **Application Framework:** [Qt 6](https://www.qt.io/)
* **3D Graphics API:** [Vulkan](https://www.vulkan.org/) (via the [LunarG Vulkan SDK](https://vulkan.lunarg.com))
* **Math & Memory:** [GLM](https://github.com/g-truc/glm) and the [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) (fetched automatically by CMake)
* **Model Import:** [tinyobjloader](https://github.com/tinyobjloader/tinyobjloader) — the Wavefront `.obj`/`.mtl` parser (also fetched automatically by CMake)
* **FBX Import:** [ufbx](https://github.com/ufbx/ufbx) — the single-file FBX reader behind the rigged-character import (MIT; also fetched automatically by CMake)
* **glTF / GLB / VRM Import:** [cgltf](https://github.com/jkuhlmann/cgltf) — the single-header glTF 2.0 reader (MIT; also fetched automatically by CMake)
* **USD Import:** [LightUSD](https://github.com/lighttransport/tinyusdz) (formerly TinyUSDZ) — reads `.usd`/`.usda`/`.usdc`/`.usdz` without the full OpenUSD stack (Apache 2.0; also fetched and built by CMake)
* **Final Rendering:** [Cycles](https://www.cycles-renderer.org/), Blender's path tracer, as a run-time plugin (Apache 2.0; fetched and built by CMake when asked for — see Building from Source)
* **AI Enhance:** [stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp) over [ggml](https://github.com/ggml-org/ggml)'s Vulkan backend, in a helper process of its own (MIT; fetched and built by CMake when asked for — see Building from Source)
* **VR Mode:** the [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK)'s loader, linked statically (Apache 2.0; also fetched and built by CMake)
* **Figure Import:** [nlohmann/json](https://github.com/nlohmann/json) (JSON parsing) and [miniz](https://github.com/richgel999/miniz) (gzip inflate), used by the native rigged-figure importer (also fetched automatically by CMake)
* **HDR Environments:** [stb_image](https://github.com/nothings/stb) (`.hdr`) and [tinyexr](https://github.com/syoyo/tinyexr) (`.exr`) — decode the panoramas used for the viewport's image-based lighting and backdrop (both fetched automatically by CMake)
* **Stock Content:** The stock lighting environments and textured surfaces are CC0 assets from **[Poly Haven](https://polyhaven.com/)** — a fantastic public-asset library; consider [supporting them](https://www.patreon.com/polyhaven). The stock physically based materials take their values from the CC0 **[Physically Based](https://physicallybased.info/)** database. The stock backdrop pictures are CC0 photographs from **[Wikimedia Commons](https://commons.wikimedia.org/)**. The Physically Based materials' preview pictures show the [ASWF USD Working Group](https://github.com/usd-wg/assets)'s shader ball (CC BY 4.0). The thirteen stock color LUTs (`.cube`) were made by PoseStudio and are CC0.
* Code generation and troubleshooting assistance provided by Anthropic's Claude.
* **UI Iconography:** [Lucide Icons](https://lucide.dev/) (see **[ATTRIBUTIONS.md](ATTRIBUTIONS.md)** for full design credits and every library's license)

## Building from Source

**Prerequisites**

1. **A C++17 compiler** — on Windows, Visual Studio 2022 or later with the *Desktop development with C++* workload.
2. **Qt 6** (developed against 6.12.1, MSVC 2022 64-bit): the base modules — Core, Gui, Widgets, Sql, Concurrent, Network. The optional *Qt Image Formats* add-on adds WebP, TIFF and TGA textures and thumbnails.
3. **CMake 3.21+** — 3.25+ with Qt 6.12 (3.22+ with Qt 6.11), whose CMake package stops the configuration under an older one.
4. **[LunarG Vulkan SDK](https://vulkan.lunarg.com)** — required for the 3D viewport. It provides the Vulkan headers, the loader, the validation layers, and `glslc` (the GLSL→SPIR-V shader compiler the build invokes). Without it, CMake configuration will stop with a clear message.

GLM, the Vulkan Memory Allocator, tinyobjloader, ufbx, cgltf, LightUSD, the OpenXR SDK, nlohmann/json, miniz, stb_image (with stb_image_resize2), and tinyexr are downloaded automatically by CMake (`FetchContent`) at configure time, each at the version `cmake/Dependencies.cmake` pins — no manual setup needed. That takes **Git** on the path and a network connection, and the first configure takes a few minutes. Python 3 is optional: with it, the checks include one of the manual.

**Build**

```bash
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.12.1/msvc2022_64"
cmake --build build
```

> Don't hardcode your personal Qt path into `CMakeLists.txt` — pass it via `-DCMAKE_PREFIX_PATH` as shown.

With the Visual Studio generator the plain command builds the Debug configuration: the program is `build/Debug/PoseStudio.exe`, and `cmake --build build --config Release` makes `build/Release/PoseStudio.exe`. Use Release for anything but debugging — a Debug build imports figures much more slowly, and says so in its window title. Nothing has to be copied or installed to run either: the compiled shaders are put beside the executable by the build, and the stock library is read straight from `resources/assets`.

The build also makes the automated tests: after a Release build, `ctest -C Release` in the build folder runs them and `ctest -N` lists them. [tools/README.md](tools/README.md) says what each one guards and how to run it by itself; [CONTRIBUTING.md](.github/CONTRIBUTING.md#pull-requests) says what a pull request has to pass.

**Finding your way in the code:** [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) is the map of the code — the source tree folder by folder, the rules of the code base, and where a new piece goes.

**The render engine (optional)**

The Cycles render engine is in every release download, but not part of the default build from source — PoseStudio builds and runs without it: the Render window then opens on its Cartoon tab (Render → Render Image makes a Cartoon render), and asking for the Rendered shading mode says that this copy has no Cycles render engine. To build it too:

```bash
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.12.1/msvc2022_64" -DPOSESTUDIO_WITH_CYCLES=ON
cmake --build build --config Release
```

This needs **[git-lfs](https://git-lfs.com)** and fetches Cycles, a sparse checkout of its precompiled libraries (about 0.6 GB) and — for NVIDIA cards — the CUDA compiler and the OptiX headers, all into the build folder; nothing is installed on your system. The first build compiles Cycles and its GPU kernels and takes a while. `-DPOSESTUDIO_CYCLES_CUDA=OFF -DPOSESTUDIO_CYCLES_OPTIX=OFF` builds the processor-only engine. The engine is a plugin: it lands in `engines/cycles` next to the executable and is loaded when a Cycles render, or the Rendered mode, is first asked for. `cmake/CyclesEngine.cmake` has the details. The OptiX headers are under NVIDIA's own license, not an open-source one; [LICENSE-ADDITIONAL-TERMS.txt](LICENSE-ADDITIONAL-TERMS.txt) carries PoseStudio's permission to be combined with them, and whoever distributes such a build must meet NVIDIA's terms themselves.

**The AI Enhance helper (optional)**

AI Enhance is in every release download, but not part of the default build from source either: without it the Render window's AI Enhance tab is greyed, and its tooltips say why. To build it too:

```bash
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.12.1/msvc2022_64" -DPOSESTUDIO_WITH_CYCLES=ON -DPOSESTUDIO_WITH_AI_ENHANCE=ON
cmake --build build --config Release
```

This fetches stable-diffusion.cpp at a pinned commit, with its ggml (about 140 MB), into the build folder and builds the helper program `PoseStudioEnhance` as a project of its own, with ggml's Vulkan backend; it lands in `engines/enhance` next to the executable. The first build compiles ggml's Vulkan shaders and takes a few minutes. No model is fetched at build time: the application offers the download the first time Render AI is clicked. AI Enhance works on Cycles renders, so build the render engine with it. `cmake/EnhanceEngine.cmake` has the details, and `docs/AI_ENHANCE_PLAN.md` the design.

## Contributors ✨

Thanks goes to these wonderful people ([emoji key](https://allcontributors.org/docs/en/emoji-key)):

<!-- ALL-CONTRIBUTORS-LIST:START - Do not remove or modify this section -->
<!-- prettier-ignore-start -->
<!-- markdownlint-disable -->
<table>
  <tbody>
    <tr>
      <td align="center" valign="top" width="14.28%"><a href="https://www.renderhub.com"><img src="https://avatars.githubusercontent.com/u/128636914?v=4?s=100" width="100px;" alt="Ion Hatzithomas"/><br /><sub><b>Ion Hatzithomas</b></sub></a><br /><a href="https://github.com/PoseStudio/PoseStudio/commits?author=Ihatzithomas" title="Code">💻</a> <a href="#design-Ihatzithomas" title="Design">🎨</a> <a href="https://github.com/PoseStudio/PoseStudio/commits?author=Ihatzithomas" title="Documentation">📖</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/jbond-007"><img src="https://avatars.githubusercontent.com/u/65986244?v=4?s=100" width="100px;" alt="JBond-007"/><br /><sub><b>JBond-007</b></sub></a><br /><a href="#ideas-jbond-007" title="Ideas, Planning, & Feedback">🤔</a> <a href="#design-jbond-007" title="Design">🎨</a> <a href="https://github.com/PoseStudio/PoseStudio/commits?author=jbond-007" title="Documentation">📖</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/eladarling"><img src="https://avatars.githubusercontent.com/u/26311802?v=4?s=100" width="100px;" alt="Ela Darling"/><br /><sub><b>Ela Darling</b></sub></a><br /><a href="#ideas-eladarling" title="Ideas, Planning, & Feedback">🤔</a> <a href="https://github.com/PoseStudio/PoseStudio/commits?author=eladarling" title="Documentation">📖</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/FIRA94"><img src="https://avatars.githubusercontent.com/u/57450621?v=4?s=100" width="100px;" alt="Fira94"/><br /><sub><b>Fira94</b></sub></a><br /><a href="#ideas-Fira94" title="Ideas, Planning, & Feedback">🤔</a> <a href="#design-Fira94" title="Design">🎨</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://yash-jain221.github.io/"><img src="https://avatars.githubusercontent.com/u/67899878?v=4?s=100" width="100px;" alt="Yash Jain"/><br /><sub><b>Yash Jain</b></sub></a><br /><a href="https://github.com/PoseStudio/PoseStudio/commits?author=yash-jain221" title="Code">💻</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/DmitryAkDev"><img src="https://avatars.githubusercontent.com/u/25522773?v=4?s=100" width="100px;" alt="DmitryAkDev"/><br /><sub><b>DmitryAkDev</b></sub></a><br /><a href="https://github.com/PoseStudio/PoseStudio/commits?author=DmitryAkDev" title="Code">💻</a> <a href="#platform-DmitryAkDev" title="Packaging/porting to new platform">📦</a></td>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/RiyanshJaiswal"><img src="https://avatars.githubusercontent.com/u/157954803?v=4?s=100" width="100px;" alt="Riyansh Jaiswal"/><br /><sub><b>Riyansh Jaiswal</b></sub></a><br /><a href="https://github.com/PoseStudio/PoseStudio/commits?author=RiyanshJaiswal" title="Code">💻</a></td>
    </tr>
    <tr>
      <td align="center" valign="top" width="14.28%"><a href="https://github.com/Cap-Rehan"><img src="https://avatars.githubusercontent.com/u/210681391?v=4?s=100" width="100px;" alt="Rehan Ansari"/><br /><sub><b>Rehan Ansari</b></sub></a><br /><a href="https://github.com/PoseStudio/PoseStudio/commits?author=Cap-Rehan" title="Code">💻</a></td>
    </tr>
  </tbody>
</table>

<!-- markdownlint-restore -->
<!-- prettier-ignore-end -->

<!-- ALL-CONTRIBUTORS-LIST:END -->

This project follows the [all-contributors](https://github.com/all-contributors/all-contributors) specification. Contributions of any kind welcome!
