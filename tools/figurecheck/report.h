// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file report.h
 * @brief The figure check tool's two printing modes (PoseStudioFigureCheck --report / --dump):
 *        what a REAL preset imports as, through the real importer.
 *
 * Not checks: they print, for a person or for `diff`. A change to the native figure importer is
 * proven against a whole content library by running one of them on every preset with the build
 * before and the build after and comparing the two outputs (check_figure.cpp's file comment).
 */

#ifndef FIGURECHECK_REPORT_H
#define FIGURECHECK_REPORT_H

#include <string>
#include <vector>

namespace figurecheck {

/// --report: imports @p preset (content roots @p roots; none = the folder above the preset that
/// holds "data") and prints what a person reads of it — the shape morphs applied and the ones
/// that could not be, the skeleton, each material zone with its vertices and maps. Returns the
/// process's exit code (non-zero when the preset did not import).
int report(const std::string& preset, std::vector<std::string> roots);

/// --dump: the same import printed WHOLE — every material field, every bone's frame and limits,
/// every corrective's formulas, a hash of each zone's vertices and indices. Two dumps that
/// compare equal are two imports a caller cannot tell apart.
int dump(const std::string& preset, std::vector<std::string> roots);

/// --wearable: imports the figure @p figurePreset and fits the wearable @p wearablePreset onto her
/// (FigureImporter::loadWearable, as the application does), then prints, zone by zone of the
/// wearable, where its surface and her skin cross: its vertices inside her skin, and HER skin's
/// vertices standing outside its surface where it lies over them (wearable.cpp).
int wearable(const std::string& figurePreset, const std::string& wearablePreset, std::vector<std::string> roots);

} // namespace figurecheck

#endif // FIGURECHECK_REPORT_H
