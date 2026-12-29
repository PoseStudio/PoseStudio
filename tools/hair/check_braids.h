// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_braids.h
 * @brief PoseStudioHairCheck's checks of BRAIDS (check_braids.cpp): hair bound into ropes — read
 *        from a hairstyle's own chains of bones (hair/hairropes.h) or from its own shape
 *        (hair/hairbraids.cpp) — and what rides hair that hangs.
 */
#ifndef CHECK_BRAIDS_H
#define CHECK_BRAIDS_H

/// Runs the braid checks (they count in the tool's one tally: checktool.h).
void checkBraids();

#endif // CHECK_BRAIDS_H
