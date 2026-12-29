// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_grade.h
 * @brief The second half of PoseStudioCameraLookCheck (check_grade.cpp): the post processing's
 *        Color Adjustments, Color Grading (the tints and the .cube LUT), Image Enhancement, the
 *        bloom's softness and tint, halation, and the grain's roughness and color.
 */

#ifndef CHECK_GRADE_H
#define CHECK_GRADE_H

/// Runs those checks (through tools/common/checktool.h, as the first half's are).
void checkGradeAndFinish();

#endif // CHECK_GRADE_H
