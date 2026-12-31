# Security Policy

## Supported Versions

Since PoseStudio is currently in active development, the supported versions table below will be updated as we approach our first stable release.

| Version | Supported          |
| ------- | ------------------ |
| The latest release (0.x) and the `main` branch | :white_check_mark: |
| Older 0.x releases | :x: — update to the latest |

## Reporting a Vulnerability

We take the security of PoseStudio seriously. As an application that parses complex, untrusted 3D content files, we deeply appreciate the community's help in identifying and responsibly disclosing security issues.

**Please do not report security vulnerabilities through public GitHub issues.**

Instead, please report them privately by emailing **community@posestudio.org**. 

When reporting a vulnerability, please include as much information as possible to help us triage the issue quickly:
* The type of issue (e.g., buffer overflow in a file parser, path traversal, denial of service).
* The location of the affected source code or feature (e.g., the `.obj` importer, the native figure importer, the HDR environment decoders).
* The operating system and environment where the issue was reproduced.
* Step-by-step instructions to reproduce the issue.
* A proof-of-concept or exploit code/file (if possible).
* Your assessment of the potential impact.

### Response and Remediation

* We will acknowledge receipt of your vulnerability report within 48 hours.
* We will provide an estimated timeline for confirming and addressing the vulnerability.
* We will notify you when the vulnerability has been patched.
* We will publicly disclose the vulnerability (and credit you as the researcher, if desired) once a fix has been widely released, coordinating the disclosure timeline with you.

## Scope

The scope of this security policy covers all core software developed by the PoseStudio project, particularly:
* The core application, its Vulkan rendering engine, and the bridge to the optional Cycles render-engine plugin (`engines/cycles/`).
* File I/O parsers handling potentially malicious content — the Wavefront `.obj` importer, the native figure importer (`.duf`/`.dsf`: gzip + JSON + geometry/morph/skin data), the rigged-character importers (FBX, glTF / GLB / VRM, USD / USDA / USDC / USDZ), the Gaussian splat readers (`.ply` / `.splat` / `.spz`), the MaterialX (`.mtlx`), shader-preset and material-preset (`.duf`) readers, the color LUT (`.cube`) reader, PoseStudio's own project, material and pose files (`.pss`, `.psm`, `.pose`), image/texture decoding, and the `.hdr`/`.exr` environment loaders; and the AI Enhance helper's reader of model-file headers (GGUF and safetensors, `engines/enhance/modelfile.cpp`).
* The library browsers' file handling: the content-library scripts (`.dsa`) they read to follow a link (never to run one), and the `.zip` packages they export and install.
* The local SQLite database and preferences handling.

* The anonymous install ping: the client (`src/core/installping.*` — a signed, fire-and-forget HTTPS POST sent once per launch, never by a build without a signing key) and the server-side handler in `server/ping/` (request validation, rate limiting, storage).
* The AI Enhance model download (`src/render/enhance/enhancedownloader.*` — HTTPS downloads from the sites a model's description names, started only by the user, each file checked against its SHA-256 before it is used).
* The update check (`src/core/updatecheck.*` — an unauthenticated HTTPS GET of the repository's latest-release record from GitHub's API, at startup and from Help → Check for Updates).

* Error reports: the client (`src/diagnostics/errorreporter.*` — a signed HTTPS POST for a crash, an error or a failure, sent only after the user has agreed and never by a build without a signing key; `src/diagnostics/reportscrub.*`, which takes paths, account and computer names and e-mail addresses out of every text first) and the server side in `server/errors/` (`report.php`: request validation, rate limiting, a second scrub, storage; `errors.php`: the developers' view, behind a token).

The ping, the error reports, the AI Enhance model download and the update check are the application's only networking components. As future areas ship (plugin APIs, marketplace/network integrations), they will be added to this scope. Third-party plugins or scripts developed by the community will remain outside the scope of this policy and should be reported to their respective authors.
