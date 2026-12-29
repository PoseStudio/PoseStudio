# Contributing to The PoseStudio Open-Source Project

First off, thank you for considering contributing to PoseStudio! It's people like you that make open-source platforms great. 

## Table of Contents
- [Contributor License Agreement (CLA)](#contributor-license-agreement-cla)
- [How Can I Contribute?](#how-can-i-contribute)
  - [Finding Something to Work On](#finding-something-to-work-on)
  - [Reporting Bugs](#reporting-bugs)
  - [Suggesting Enhancements](#suggesting-enhancements)
  - [Pull Requests](#pull-requests)
- [Local Development Setup](#local-development-setup)
- [Styleguides](#styleguides)
  - [Git Commit Messages](#git-commit-messages)
  - [Code](#code)
- [Code of Conduct](#code-of-conduct)

## Contributor License Agreement (CLA)

Before we can merge your contribution, you need to sign the [PoseStudio Individual CLA](https://cla-assistant.io/PoseStudio/PoseStudio). You only sign once, and it takes about a minute with your GitHub account. You can read its text first in [CLA.md](CLA.md).

**Why we ask:** PoseStudio is and will remain free and open-source software. Since the release after 0.4.4 its license is the GNU AGPL v3, the GPL v3's network-aware sibling; earlier versions remain under the GPL v3. We also offer commercial licenses, for example to companies that want to build PoseStudio into closed products (see [LICENSING.md](../LICENSING.md)). That income helps fund development. The CLA lets the project offer both.

**What it means for you:**

- You keep the copyright to your work.
- You give the project a permanent right to use and relicense your contributions, including under commercial terms.
- You let the project change and publish your work without naming you each time: contributors are credited together, as "the PoseStudio contributors".
- The CLA also covers contributions you made before signing.

**How it works:** When you open a pull request, a bot checks whether you've signed. If you haven't, it posts a link. A pull request can't be merged until the check passes.

**Contributing on behalf of your employer?** Your employer may own the code you write. If so, your employer signs the [Corporate CLA](CORPORATE-CLA.md) and lists you in it, and you sign the Individual CLA as well. Email the signed Corporate CLA to community@posestudio.org before you submit.

**Contributing artwork?** The CLA covers artwork and other assets too. PoseStudio's base figures are licensed under the [PoseStudio Content License](../CONTENT-LICENSE.md), not the AGPL. A contribution to them is licensed the same way.

**Code shared outside pull requests:** We can only use code from patches, issues, Discord or the forum if the author has signed the CLA.

Questions? Email community@posestudio.org.

## How Can I Contribute?

### Finding Something to Work On
Every task we need help with is an issue. Start with the pinned
**[👋 Start here](https://github.com/PoseStudio/PoseStudio/issues/44)** issue; the
**[🗺️ roadmap](https://github.com/PoseStudio/PoseStudio/issues/107)** lists them all by area.
The labels help you choose:

* [`no code needed`](https://github.com/PoseStudio/PoseStudio/labels/no%20code%20needed) — testing, feedback, screenshots, tutorials.
* [`good first issue`](https://github.com/PoseStudio/PoseStudio/labels/good%20first%20issue) — small, well-pointed first contributions.
* [`difficulty: medium`](https://github.com/PoseStudio/PoseStudio/labels/difficulty%3A%20medium) and [`difficulty: advanced`](https://github.com/PoseStudio/PoseStudio/labels/difficulty%3A%20advanced) — bigger pieces.
* [`epic`](https://github.com/PoseStudio/PoseStudio/labels/epic) — whole new parts of PoseStudio that start with a design discussion.
* `area: …` — the part of the application an issue is about.

Comment on an issue to say you're taking it, so nobody duplicates your work, and ask anything there.

### Reporting Bugs
Before creating bug reports, please check the existing issues list to see if the problem has already been reported. When you create a bug report, please include as many details as possible:
* **Use a clear and descriptive title** for the issue to identify the problem.
* **Describe the exact steps** to reproduce the problem in detail.
* **Describe the behavior you observed** after following the steps and point out what exactly is the problem.
* **Explain which behavior you expected to see** instead and why.

### Suggesting Enhancements
* **Use a clear and descriptive title** for the issue to identify the suggestion.
* **Provide a step-by-step description** of the suggested enhancement.
* **Explain why this enhancement would be useful** to most users.

### Pull Requests
1. Fork the repo and create your branch from `main`.
2. Build the project and verify your change works in the running application.
   - **The build must be clean.** The project's own code is compiled at warning level 4
     (`/W4` with MSVC, `-Wall -Wextra` elsewhere) and builds without a warning; a pull request
     keeps it so. Fix a warning where it is — read it first: a shadowed name can hide a real
     mistake — and do not silence it. (Third-party code keeps its own level:
     `cmake/CompilerSettings.cmake` has the rule.)
   - **Run the automated tests**: `ctest -C Release` from the build folder; `ctest -N` lists
     them. (On Windows with a CMake older than 3.22, put Qt's `bin` folder on your `PATH`
     first: some of the tests link Qt, and only CMake 3.22 and later lets them find it by
     themselves.) [`tools/README.md`](../tools/README.md) says what each test guards, how to
     run one by itself, and what the two tests that may read *Skipped* need (a skeleton dump
     for the full-body-IK harness, a build with the render engine for its check).
   - **A change to posing needs the harness run for real.** Make a skeleton dump by starting
     the application once with `POSESTUDIO_DUMP_SKELETON=<file>` set and a figure on its
     command line (it writes `<file>` and `<file>.mesh`), then run the tests with
     `POSESTUDIO_IK_SKELETON=<file>` set. The harness's gates are calibrated on one reference
     base figure's rig, so a dump of another character can fail gates on unchanged code: compare
     a run before your change with one after. A dump is rig data of a figure's vendor — never
     commit one. [`tools/ikharness/README.md`](../tools/ikharness/README.md) has the rest.
   - **What no test covers — how posing feels, the viewport's picture, the panels — is looked
     at in the running application.** [`tools/ikscripts/`](../tools/ikscripts/README.md) holds
     scripted in-app runs for that: they drive the real application and save pictures to look
     at. The posing galleries want a rigged figure (`POSESTUDIO_TEST_FIGURE`); the stock
     *Reflex* figures are placeholders and will not do, but any rigged character you have the
     right to use will, in the native figure format or as FBX, glTF / GLB, VRM or USD
     (`check_rigged.txt` is the import-and-pose check for any such file). The galleries'
     numeric gates are sized for the reference figure, so on another body read the pictures
     and compare before with after. `run_extra.sh` runs the material, library, soft-body, splat,
     render and hair scripts, and makes the stand-in assets they load with the repository's own
     generators — no outside content but the figure.
3. If you've changed APIs or user-facing features, update the documentation: the user manual
   in `docs/manual/` (a user-visible change is not finished until the manual says so; the
   folder's `README.md` is the writing guide), README.md, and CHANGELOG.md under an
   "Unreleased" heading if appropriate.
4. Issue that pull request! If you haven't signed the [CLA](#contributor-license-agreement-cla) yet,
   the CLA Assistant bot will post a link on your pull request.

## Local Development Setup

See **[Building from Source](../README.md#building-from-source)** in the README for
prerequisites (Qt 6, CMake 3.21+ — 3.25+ with Qt 6.12 — the LunarG Vulkan SDK) and build
commands. All other dependencies are fetched automatically by CMake at configure time
(`cmake/Dependencies.cmake`).

**[docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md) is the map of the code**: what each folder
of the source tree holds, the rules of the code base, and where a new piece goes. Read it
before your first change. (`CLAUDE.md` at the repository root is the long design record — over
a megabyte: search it for a name, do not read it through.)

Windows with MSVC is the build the maintainer develops and releases on. A Linux build with GCC
has been made to work by contributors; it is not built automatically, so expect to fix the odd
compile error. macOS is unbuilt. Build reports and fixes for both are very welcome.

## Styleguides
### Git Commit Messages
* Use the present tense ("Add feature" not "Added feature")
* Use the imperative mood ("Move cursor to..." not "Moves cursor to...")
* Limit the first line to 72 characters or less

### Code
The rules a pull request is held to. [docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md) explains
each and says where things go.

* **The engine core is Qt-free.** Nothing under `src/viewport/rendering`, `scene`, `import` or
  `util` includes a Qt header (the test tools link that code without Qt), and `rendering/`
  does not include `scene/`.
* **A new code file starts with the three-line license notice** the other files carry (the
  SPDX identifier, the copyright line, the pointer to `LICENSE-ADDITIONAL-TERMS.txt`), in the
  comment style of its language.
* **Every text a user reads goes through `tr()`, one call for one message** — a long sentence
  is adjacent string literals inside one call, never two calls joined.
* **No names of third-party content**: no product, figure-line, shader or company name of
  content made for other applications — in code, comments, documents, test data or commit
  messages. The native figure format is "`.duf` / `.dsf`"; a figure is "a base figure", "an
  older generation".
* **Content that is not ours stays out of the repository**: figures, skeleton dumps, reference
  renders, test characters.
* **The viewport draws only when asked.** A change of anything it shows ends with
  `requestUpdate()`, or the picture does not follow.
* **A number that tunes behaviour has a name and a reason**, beside the others of its kind (a
  subsystem's tuning header, `src/constants.h` for what the interface shares), not inline.
* **Comments say why**, and what a function promises; the code says how.
* **A user-visible change updates the manual and the changelog** in the same pull request
  (step 3 above).

## Code of Conduct
This project and everyone participating in it is governed by the [PoseStudio OSP Code of Conduct](CODE_OF_CONDUCT.md). By participating, you are expected to uphold this code.
