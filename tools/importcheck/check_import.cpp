// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_import.cpp
 * @brief The guard of the model readers (src/viewport/import/, less the native figure importer):
 *        the OBJ, glTF / GLB / VRM, FBX, USD and Gaussian splat readers and what they share (the
 *        texture finder, the rigged readers' skeleton helpers and their last step, the mesh
 *        repairs, the occlusion bake). CTest: import-check.
 *
 * With no arguments it writes small files into a folder of its own under the OS temp folder — a
 * textured OBJ with its MTL, a glTF with a skin, a sparse accessor and an embedded image, a
 * skinned leg as a USD text stage and as an FBX text file, a splat scene in each of its three
 * formats — reads each through the REAL reader and checks what comes out: counts, positions,
 * weights, materials. And it writes DAMAGED and HOSTILE variants
 * of the same files (an accessor past its buffer, an element count that overflows, a truncated
 * header, a compressed stream that inflates without end) and checks that each is REFUSED with a
 * message, never read out of bounds. No vendor content: every file is made here (checks.h).
 *
 *     PoseStudioImportCheck --digest <file> [<file> ...]
 *
 * prints what a real file imports as, in full, for a diff between two builds (importdigest.h).
 *
 * No Qt, no device (the Vulkan HEADERS only: the vertex layout names them).
 */

#include "checks.h"
#include "importdigest.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioImportCheck                     the checks of the model readers (CTest import-check)\n"
    "       PoseStudioImportCheck --digest <file>...  what a real file imports as, in full: two builds are\n"
    "                                                 compared by it\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--digest", 1}}, kUsage); code >= 0) {
        return code;
    }
    if (argc >= 3 && std::strcmp(argv[1], "--digest") == 0) {
        int refused = 0;
        for (int a = 2; a < argc; ++a) {
            refused += importcheck::digest(argv[a]) ? 0 : 1;
        }
        return refused;
    }
    // One folder a run (checktool::TempDir): two runs at once (CTest in parallel, a developer's
    // own beside it) must not read each other's half-written files.
    checktool::TempDir work("import-check");
    if (!work.valid()) {
        return checktool::exitCode();
    }
    importcheck::setWorkFolder(work.path());
    importcheck::checkMeshes();
    importcheck::checkObj();
    importcheck::checkGltf();
    importcheck::checkSplats();
    importcheck::checkRigged();
    if (std::getenv("POSESTUDIO_IMPORTCHECK_KEEP") != nullptr) {
        work.keep();
        std::printf("(the generated files are kept in %s)\n", work.path().string().c_str());
    }
    return checktool::finish();
}
