# Attributions

PoseStudio's user interface and content build on the work of these projects. Thank you!

## UI Iconography — Lucide Icons

The application's UI icons are based on [Lucide](https://lucide.dev/), used under the ISC License:

> ISC License
>
> Copyright (c) for portions of Lucide are held by Cole Bemis 2013-2022 as part of Feather
> (MIT). All other copyright (c) for Lucide are held by Lucide Contributors 2022.
>
> Permission to use, copy, modify, and/or distribute this software for any purpose with or
> without fee is hereby granted, provided that the above copyright notice and this permission
> notice appear in all copies.
>
> THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS
> SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL
> THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY
> DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF
> CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE
> OR PERFORMANCE OF THIS SOFTWARE.

The license as the Lucide project publishes it today — the ISC text under its current copyright
line, and the MIT license of the icons Lucide inherited from the Feather project — is
[packaging/licenses/Lucide-LICENSE.txt](packaging/licenses/Lucide-LICENSE.txt), and ships with
every release in the package's `licenses/` folder: the icons are built into the executable.

## Stock Content — Poly Haven, Physically Based and Wikimedia Commons

The stock content ships in the application's built-in asset library (`resources/assets` in this
repository, installed as the application's `Built-In` folder).

The stock lighting environments (equirectangular HDR panoramas and their preview images, in
`HDRIs/Poly Haven`) and the stock textured surfaces (`Materials/Poly Haven`: the texture maps of each
material) are **CC0** (public domain) assets from [Poly Haven](https://polyhaven.com/). No
attribution is legally required by CC0 — this credit is given with gratitude. Consider
[supporting Poly Haven](https://www.patreon.com/polyhaven).

The values of the stock materials in `Materials/Physically Based` are taken from the
[Physically Based](https://physicallybased.info/) database of material reference values,
which its authors publish under **CC0** — likewise credited with thanks. Their preview pictures
are the database's own renders, which show the shader ball of the
[ASWF USD Working Group](https://github.com/usd-wg/assets) (Academy Software Foundation), licensed
under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); the renders were scaled down to
255 × 255 pixels for PoseStudio.

The stock backdrop pictures (`Backdrops/Wikimedia Commons`: photographs of apartments, bathrooms,
bedrooms, run-down rooms, industrial spaces and photo studios, each cropped to a landscape `01` and
a portrait `02` picture)
are photographs from [Wikimedia Commons](https://commons.wikimedia.org/) that their authors
dedicated to the public domain under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).
Thanks to the photographers.

The stock color LUTs (`LUTs/PoseStudio`: the `.cube` tables the Post Processing tab's Color LUT
list offers) are PoseStudio's own: `tools/luts/make_stock_luts.py` writes each from a formula in
that file, and they are dedicated to the public domain under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/). No table of anybody else's is
among them.

Each source's folder carries its license as `license.txt`. The `.psm` material files themselves,
and the icons of the Base Material and the Poly Haven materials, were made with PoseStudio for
PoseStudio and are CC0.

## Third-Party Libraries

PoseStudio is built on the libraries below. None of their code is vendored into this
repository: Qt and the Vulkan SDK are installed on the build machine and linked dynamically,
and CMake fetches every other one at a pinned version at configure time
(`cmake/Dependencies.cmake`) and compiles the parts the app uses into the executable. Each is
used under its own license, summarized here; the authoritative text is the license file in the
library's own repository.

| Library | Used for | License |
| --- | --- | --- |
| [Qt 6](https://www.qt.io/) | Application framework, UI, SQLite access, networking | LGPL v3 (linked dynamically) |
| [Vulkan SDK](https://vulkan.lunarg.com/) (Khronos Vulkan loader) | The 3D viewport's graphics API | Apache 2.0 |
| [GLM](https://github.com/g-truc/glm) | Vector and matrix math | MIT (or the Happy Bunny License) |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | GPU memory management | MIT |
| [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) | The OpenXR loader behind VR Mode | Apache 2.0; the [JsonCpp](https://github.com/open-source-parsers/jsoncpp) code in the loader MIT or public domain |
| [tinyobjloader](https://github.com/tinyobjloader/tinyobjloader) | Wavefront `.obj` / `.mtl` import | MIT |
| [ufbx](https://github.com/ufbx/ufbx) | FBX rigged-character import | MIT or Unlicense (public domain) |
| [cgltf](https://github.com/jkuhlmann/cgltf) | glTF / GLB / VRM import | MIT |
| [LightUSD](https://github.com/lighttransport/tinyusdz) (formerly TinyUSDZ) | USD / USDA / USDC / USDZ import | Apache 2.0 |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON parsing (figure import, project and material files, VRM metadata) | MIT |
| [miniz](https://github.com/richgel999/miniz) | gzip / zlib inflate (figure files, `.spz` splats, `.exr`) and the material library's `.zip` packages | MIT |
| [stb_image](https://github.com/nothings/stb) | Radiance `.hdr` panorama decoding | MIT or public domain |
| [tinyexr](https://github.com/syoyo/tinyexr) | OpenEXR `.exr` panorama decoding | BSD 3-Clause |

The **render engine** is a separate part of the application — a plugin in the `engines\cycles`
folder beside it, not linked into PoseStudio itself. The installer and the portable zip include
it; a build from source has it when configured with `-DPOSESTUDIO_WITH_CYCLES=ON`:

| Library | Used for | License |
| --- | --- | --- |
| [Cycles](https://www.cycles-renderer.org/) (Blender Foundation) | The path tracer behind Render → Render Image | Apache 2.0 |
| Cycles's precompiled libraries, as Blender builds them: OpenImageIO, OpenEXR / Imath, OpenJPH, OpenColorIO (with yaml-cpp, Expat, pystring and minizip-ng), Embree, Open Image Denoise, oneTBB, the SYCL runtime Embree loads (with the Unified Memory Framework, oneAPI Level Zero and the SPIR-V headers), pugixml, {fmt}, robin-map, zlib, Zstandard, libdeflate, libpng, libjpeg-turbo, libwebp, OpenJPEG, libaom, pthreads4w | Image input and output, color management, ray acceleration, denoising, threading | Each under its own permissive license — Apache 2.0 (some with the LLVM exception), BSD, MIT, zlib and libpng; the package's `licenses\Cycles-third-party.txt` lists every one with its copyright notice and license text |

The engine's GPU kernels are compiled with NVIDIA's CUDA compiler, and its OptiX device against
NVIDIA's OptiX headers; neither is redistributed as such, but both come under NVIDIA's own license
terms rather than an open-source license. The OptiX device ships in binary form under NVIDIA's
Software Developer Kits, Samples and Tools License Agreement, whose text is in the package's
`licenses\NVIDIA-OptiX-SDK-LICENSE.txt`. PoseStudio's license carries an additional permission
for exactly this combination ([LICENSE-ADDITIONAL-TERMS.txt](LICENSE-ADDITIONAL-TERMS.txt), part A); what NVIDIA's terms
ask of a release is in [docs/RELEASING.md](docs/RELEASING.md).

The **AI Enhance helper** is another separate part — a program of its own in the
`engines\enhance` folder, which the Render window's AI Enhance pass runs in. The installer and the
portable zip include it; a build from source has it when configured with
`-DPOSESTUDIO_WITH_AI_ENHANCE=ON`:

| Library | Used for | License |
| --- | --- | --- |
| [stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp) | Running the image model of the AI Enhance pass | MIT |
| [ggml](https://github.com/ggml-org/ggml) | The tensor library under it, with its Vulkan backend (compiled against the Khronos Vulkan headers, Apache 2.0) | MIT |
| [Darts-clone](https://github.com/s-yata/darts-clone), [Oniguruma](https://github.com/kkos/oniguruma), [utf8proc](https://github.com/JuliaStrings/utf8proc), [zip](https://github.com/kuba--/zip) | Text tokenizing and model file reading, as stable-diffusion.cpp carries them | BSD 2-Clause, BSD 2-Clause, MIT (with the Unicode data license), MIT |
| [stb_image_resize2](https://github.com/nothings/stb_image_resize) | Scaling pictures to and from the model's size | MIT or public domain |
| nlohmann/json, miniz, stb (stb_image, stb_image_write) | The helper's messages, and reading and writing its pictures | As listed above |

No model ships with PoseStudio. The standard model (FLUX.2 klein 4B, its text encoder and its
image decoder, all three under the Apache License 2.0) is downloaded only when the user asks for
it, from the sites the download window names.

LightUSD carries third-party code of its own (among them LZ4, Zstandard, pugixml, fast_float,
Dragonbox, xxHash, MikkTSpace and a C port of Disney's Ptex), each under its own permissive
license; its
[LICENSE.3rdparty](https://github.com/lighttransport/tinyusdz/blob/main/LICENSE.3rdparty)
lists them. PoseStudio builds it with every optional feature off, so the parts that come with
those features (OpenSubdiv, MaterialX, the texture tools) are not in the build.

The release package also ships the Qt runtime (with the ICU and Mesa software-OpenGL
libraries Qt's deployment tool puts beside it), the Microsoft Visual C++ runtime
and the Khronos Vulkan loader next to the executable. Their license texts, those of every library
compiled into the executable (LightUSD's bundled code and the OpenXR loader's JsonCpp included)
and the icons' are in the package's `licenses/` folder, indexed by `NOTICES.txt`; in the
repository they live in [packaging/licenses/](packaging/licenses/), with those of the render
engine and the AI Enhance helper.
