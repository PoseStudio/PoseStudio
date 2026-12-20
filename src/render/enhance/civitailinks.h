// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file civitailinks.h
 * @brief The two web pages the Render window's AI Enhance tab opens on civitai.com: the models
 *        AI Enhance can run, and the LoRAs made for the model chosen (QtCore only).
 *
 * Both are civitai.com pages with filters in the address, written as the site writes them in a
 * browser's address bar, a filter of several values as the key repeated: the models on its model
 * list (`/models`, `sort` first and a space as "+"), the LoRAs on its search page
 * (`/search/models`, a space as "%20"; lorasPage says why). The filters' names and values are
 * the site's own — the names from its open-source code (the model list's `modelQueryParamSchema` in
 * src/components/Model/model.utils.ts: `types`, `baseModels`, `fileFormats`, `sort`, a link that
 * carries filters overriding the ones the visitor has stored; the search page's parser in
 * src/components/Search/parsers/model.parser.ts: `baseModel`, `modelType`, `sortBy`), the values
 * from its public API's enums (`/api/v1/enums`), read on 2026-12-14.
 * civitai.com answers an automated page request with 403, so the pages themselves were seen only
 * in the user's browser.
 *
 * Nothing here goes on the network: the pages are opened by the caller, in the user's browser.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

namespace civitai {

/// The checkpoints AI Enhance can run, most downloaded first (the AI Enhance tab's "Find Models
/// on Civitai"): SD 1.5, SDXL 1.0, Pony and Illustrious checkpoints and FLUX.2 klein 4B
/// fine-tunes, as .safetensors or .gguf (the two kinds of file the models folder reads). What is
/// in and what is left out, and why, is said at the definition.
QUrl modelsPage();

/// Civitai's base models whose LoRAs are made for a model of the family @p family — the
/// runtime's own name of what a model is (stable-diffusion.cpp's, as the helper reports it at a
/// probe or the standard model's manifest gives it: "SDXL", "SD 1.x", "Flux", "Flux.2 klein", …)
/// — with @p names (the model's file name and the name it is shown under) telling apart what the
/// family alone does not: Pony or Illustrious among SDXL checkpoints, FLUX.1 schnell or Krea
/// among FLUX.1 ones, klein 9B among klein ones. Empty for a family Civitai has no LoRAs of that
/// AI Enhance can use (a video model, an upscaler, a family this does not know).
QStringList loraBaseModelsFor(const QString& family, const QStringList& names);

/// The LoRAs made for @p baseModels, most downloaded first (the AI Enhance tab's "Find LoRAs on
/// Civitai"): LoRAs and LoCons (a LoRA that changes convolutions too, which the runtime applies),
/// on Civitai's SEARCH page (`/search/models`, which has no file-format filter: a LoRA is a
/// .safetensors file). An empty URL for no base model.
QUrl lorasPage(const QStringList& baseModels);

} // namespace civitai
