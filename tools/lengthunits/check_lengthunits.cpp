// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_lengthunits.cpp
 * @brief Checks of THE DIMENSIONS' UNITS (scene/lengthunits.h): a length shown in metric, in
 *        imperial and in PoseStudio units, and what a user types read back. std only.
 *
 * What the Properties tab's Dimensions group promises: a figure 1.798 m tall reads "179.8 cm",
 * "5' 10.8\"" and "1.798 PSU"; what it shows can be typed back and means the same; a size may be
 * typed in any unit whichever system is shown ("6 ft" with Metric chosen), as several terms added
 * up ("5' 10\"", "1 m 20 cm"), and a bare number is the chosen system's own unit — inches after a
 * feet term. A text that is no length is refused. Registered with CTest
 * (`ctest -R length-units-check`).
 *
 * Exit code = number of failed checks (0 = green).
 */

#include "lengthunits.h"

#include "checktool.h"

#include <cmath>
#include <string>

using pose::formatLength;
using pose::LengthUnits;
using pose::parseLength;

namespace {

using checktool::check;

void shows(double metres, LengthUnits units, const std::string& expected) {
    const std::string text = formatLength(metres, units);
    check(text == expected, ("shows " + std::to_string(metres) + " m as " + expected).c_str(), text);
}

void reads(const std::string& text, LengthUnits units, double expected) {
    double     metres = -12345.0;
    const bool ok = parseLength(text, units, metres);
    check(ok && std::fabs(metres - expected) < 1e-9,
          ("reads \"" + text + "\" (" + pose::lengthUnitsKey(units) + ") as " + std::to_string(expected) + " m").c_str(),
          ok ? std::to_string(metres) : std::string("refused"));
}

void refuses(const std::string& text) {
    double     metres = 7.0;
    const bool ok = parseLength(text, LengthUnits::Metric, metres);
    check(!ok && metres == 7.0, ("refuses \"" + text + "\"").c_str(), ok ? std::to_string(metres) : std::string());
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, "check_lengthunits: no arguments"); code >= 0) {
        return code;
    }

    checktool::section("Shown");
    shows(1.798, LengthUnits::Metric, "179.8 cm");
    shows(0.0, LengthUnits::Metric, "0.0 cm");
    shows(18.0, LengthUnits::Metric, "18.00 m");       // a cyclorama, in metres from 10 m
    shows(9.999, LengthUnits::Metric, "999.9 cm");
    shows(1.798, LengthUnits::Imperial, "5' 10.8\"");
    shows(1.810, LengthUnits::Imperial, "5' 11.3\"");
    shows(0.3036, LengthUnits::Imperial, "1' 0.0\"");   // 11.95" rounds up to a foot, never 0' 12.0"
    shows(0.1, LengthUnits::Imperial, "3.9\"");          // under a foot: inches alone
    shows(-0.0001, LengthUnits::Imperial, "0.0\"");      // no "-0.0"
    shows(1.798, LengthUnits::Psu, "1.798 PSU");
    shows(-0.0004, LengthUnits::Psu, "0.000 PSU");

    checktool::section("Read back as shown");
    for (const LengthUnits units : {LengthUnits::Metric, LengthUnits::Imperial, LengthUnits::Psu}) {
        for (const double metres : {0.05, 1.798, 1.810, 3.2, 18.0}) {
            double     back = 0.0;
            const bool ok = parseLength(formatLength(metres, units), units, back);
            // What is shown is rounded: a tenth of an inch, a tenth of a centimetre, a millimetre.
            const double tolerance = units == LengthUnits::Imperial ? 0.0026 : (metres >= 10.0 ? 0.0051 : 0.00051);
            check(ok && std::fabs(back - metres) <= tolerance,
                  (std::string(pose::lengthUnitsKey(units)) + ": " + formatLength(metres, units) + " reads back").c_str());
        }
    }

    checktool::section("Typed");
    reads("180", LengthUnits::Metric, 1.80);            // a bare number: centimetres
    reads("180 cm", LengthUnits::Metric, 1.80);
    reads("1.8 m", LengthUnits::Metric, 1.80);
    reads("1.8m", LengthUnits::Metric, 1.80);
    reads("1800mm", LengthUnits::Metric, 1.80);
    reads("1 m 20 cm", LengthUnits::Metric, 1.20);
    reads("6 ft", LengthUnits::Metric, 6 * 0.3048);     // any unit, whatever is shown
    reads("70", LengthUnits::Imperial, 70 * 0.0254);    // a bare number: inches
    reads("5' 10\"", LengthUnits::Imperial, 70 * 0.0254);
    reads("5'10\"", LengthUnits::Imperial, 70 * 0.0254);
    reads("5' 10", LengthUnits::Imperial, 70 * 0.0254); // inches after a feet term
    reads("5' 10", LengthUnits::Metric, 70 * 0.0254);   // ... whatever system is shown
    reads("5ft 10in", LengthUnits::Imperial, 70 * 0.0254);
    reads("5 feet 10.5 inches", LengthUnits::Imperial, 70.5 * 0.0254);
    reads("5.5'", LengthUnits::Imperial, 5.5 * 0.3048);
    reads("1.75", LengthUnits::Psu, 1.75);              // a bare number: units
    reads("1.75 PSU", LengthUnits::Psu, 1.75);
    reads("2u", LengthUnits::Psu, 2.0);
    reads("175 cm", LengthUnits::Psu, 1.75);
    reads(" 1,5 m ", LengthUnits::Metric, 1.5);         // a comma for the point; spaces round it
    reads("-20 cm", LengthUnits::Metric, -0.2);

    checktool::section("Refused");
    refuses("");
    refuses("   ");
    refuses("tall");
    refuses("5 parsecs");
    refuses("cm");
    refuses("1.2.3");
    refuses("5' 10\" x");

    checktool::section("The keys");
    check(pose::lengthUnitsFromKey("imperial") == LengthUnits::Imperial, "\"imperial\" is Imperial");
    check(pose::lengthUnitsFromKey("psu") == LengthUnits::Psu, "\"psu\" is PSU");
    check(pose::lengthUnitsFromKey("metric") == LengthUnits::Metric, "\"metric\" is Metric");
    check(pose::lengthUnitsFromKey("") == LengthUnits::Metric, "nothing stored is Metric");
    check(pose::lengthUnitsFromKey(pose::lengthUnitsKey(LengthUnits::Imperial)) == LengthUnits::Imperial, "a key reads back");

    return checktool::finish();
}
