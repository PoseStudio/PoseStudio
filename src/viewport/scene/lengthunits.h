// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lengthunits.h
 * @brief A LENGTH as the Properties tab's Dimensions group shows it and reads it back — in metric,
 *        in imperial or in PoseStudio units — std only, no Qt.
 *
 * Every length in the scene is in METRES (world units: a figure 1.80 m tall is 1.80 units of
 * the scene). The Dimensions group shows a size in one of three unit systems, the user's choice
 * (Preferences key PREF_DIMENSION_UNITS):
 *
 *   Metric    centimetres to a tenth ("179.8 cm"), metres to the hundredth from 10 m ("18.00 m")
 *   Imperial  feet and inches to a tenth of an inch ("5' 10.8\""), inches alone under a foot
 *   PSU       PoseStudio units: one unit is one metre, as in Blender ("1.798 PSU")
 *
 * and READS BACK what is typed in any of them, whichever is chosen: a number with a unit —
 * mm, cm, m, km, in / inch / inches / ", ft / foot / feet / ', psu / u — or several such terms
 * added up ("5' 10\"", "5ft 10in", "1 m 20 cm"); a bare number is in the chosen system's own
 * unit (centimetres, inches — or inches after a feet term: "5' 10" — or units). A text that is
 * none of these is refused (the box keeps its value).
 */

#ifndef LENGTHUNITS_H
#define LENGTHUNITS_H

#include <string>

namespace pose {

enum class LengthUnits { Metric, Imperial, Psu };

/// How the Preferences key names each system, and back ("metric", "imperial", "psu"; anything
/// else reads Metric).
const char* lengthUnitsKey(LengthUnits units);
LengthUnits lengthUnitsFromKey(const std::string& key);

/// @p metres shown in @p units (the formats above). A negative length keeps its sign.
std::string formatLength(double metres, LengthUnits units);

/// @p text read as a length (the rules above), in metres. False, @p metres untouched, when the
/// text is no length.
bool parseLength(const std::string& text, LengthUnits units, double& metres);

} // namespace pose

#endif // LENGTHUNITS_H
