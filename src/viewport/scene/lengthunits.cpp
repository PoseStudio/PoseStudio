// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lengthunits.cpp
 * @brief Implementation of the length formats and their reader. See lengthunits.h.
 */

#include "lengthunits.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

namespace {

constexpr double kMetresPerInch = 0.0254;
constexpr double kMetresPerFoot = 0.3048;

/// A plain number printed with @p decimals digits, a "-0.0" read as "0.0".
std::string fixed(double value, int decimals) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    std::string text(buffer);
    bool allZero = true;
    for (const char c : text) {
        if (c != '-' && c != '0' && c != '.') {
            allZero = false;
            break;
        }
    }
    if (allZero && !text.empty() && text[0] == '-') {
        text.erase(0, 1);
    }
    return text;
}

std::string lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

/// What a unit word is worth in metres; 0 for no unit known. @p feet says it is a feet term (a
/// bare number after one is inches).
double unitMetres(const std::string& word, bool& feet) {
    feet = false;
    const std::string w = lower(word);
    if (w == "mm") {
        return 0.001;
    }
    if (w == "cm") {
        return 0.01;
    }
    if (w == "m") {
        return 1.0;
    }
    if (w == "km") {
        return 1000.0;
    }
    if (w == "in" || w == "inch" || w == "inches" || w == "\"") {
        return kMetresPerInch;
    }
    if (w == "ft" || w == "foot" || w == "feet" || w == "'") {
        feet = true;
        return kMetresPerFoot;
    }
    if (w == "psu" || w == "u") {
        return 1.0;
    }
    return 0.0;
}

/// The chosen system's own unit: what a bare number means.
double bareMetres(LengthUnits units) {
    switch (units) {
    case LengthUnits::Imperial:
        return kMetresPerInch;
    case LengthUnits::Psu:
        return 1.0;
    case LengthUnits::Metric:
    default:
        return 0.01;
    }
}

} // namespace

const char* lengthUnitsKey(LengthUnits units) {
    switch (units) {
    case LengthUnits::Imperial:
        return "imperial";
    case LengthUnits::Psu:
        return "psu";
    case LengthUnits::Metric:
    default:
        return "metric";
    }
}

LengthUnits lengthUnitsFromKey(const std::string& key) {
    const std::string k = lower(key);
    if (k == "imperial") {
        return LengthUnits::Imperial;
    }
    if (k == "psu") {
        return LengthUnits::Psu;
    }
    return LengthUnits::Metric;
}

std::string formatLength(double metres, LengthUnits units) {
    if (!std::isfinite(metres)) {
        return "-";
    }
    switch (units) {
    case LengthUnits::Imperial: {
        const bool        negative = metres < 0.0;
        const double      inches = std::fabs(metres) / kMetresPerInch;
        // Rounded to a tenth of an inch FIRST, so that 11.96" reads 1' 0.0" and never 0' 12.0".
        const long long   tenths = std::llround(inches * 10.0);
        const long long   feet = tenths / 120;
        const double      rest = static_cast<double>(tenths % 120) / 10.0;
        const std::string sign = (negative && tenths > 0) ? "-" : "";
        if (feet == 0) {
            return sign + fixed(rest, 1) + "\"";
        }
        return sign + std::to_string(feet) + "' " + fixed(rest, 1) + "\"";
    }
    case LengthUnits::Psu:
        return fixed(metres, 3) + " PSU";
    case LengthUnits::Metric:
    default:
        if (std::fabs(metres) >= 10.0) {
            return fixed(metres, 2) + " m";
        }
        return fixed(metres * 100.0, 1) + " cm";
    }
}

bool parseLength(const std::string& text, LengthUnits units, double& metres) {
    std::size_t i = 0;
    const std::size_t n = text.size();
    double            total = 0.0;
    int               terms = 0;
    bool              afterFeet = false;
    const auto skipSpace = [&]() {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
    };
    skipSpace();
    // An overall sign, before the first term: "-5' 2\"" is minus five feet two.
    double sign = 1.0;
    if (i < n && (text[i] == '-' || text[i] == '+')) {
        sign = text[i] == '-' ? -1.0 : 1.0;
        ++i;
        skipSpace();
    }
    while (i < n) {
        // The number: digits with one decimal point (a comma read as the point).
        const std::size_t start = i;
        std::string       number;
        bool              point = false;
        while (i < n) {
            const char c = text[i];
            if (std::isdigit(static_cast<unsigned char>(c))) {
                number += c;
            } else if ((c == '.' || c == ',') && !point) {
                number += '.';
                point = true;
            } else {
                break;
            }
            ++i;
        }
        if (i == start || number == ".") {
            return false; // (a term with no number: "cm", "5 cm cm")
        }
        const double      value = std::strtod(number.c_str(), nullptr);
        const std::size_t beforeSpace = i;
        skipSpace();
        // The unit: a run of letters, or one of the two marks.
        std::string word;
        if (i < n && (text[i] == '\'' || text[i] == '"')) {
            word = std::string(1, text[i]);
            ++i;
        } else {
            while (i < n && std::isalpha(static_cast<unsigned char>(text[i]))) {
                word += text[i];
                ++i;
            }
        }
        double factor = 0.0;
        if (word.empty()) {
            if (i < n && i == beforeSpace) {
                return false; // (a bare number runs straight into something that is no unit: "1.2.3")
            }
            factor = afterFeet ? kMetresPerInch : bareMetres(units);
            afterFeet = false;
        } else {
            bool feet = false;
            factor = unitMetres(word, feet);
            if (factor == 0.0) {
                return false;
            }
            afterFeet = feet;
        }
        total += value * factor;
        ++terms;
        skipSpace();
    }
    if (terms == 0 || !std::isfinite(total)) {
        return false;
    }
    metres = sign * total;
    return true;
}

} // namespace pose
