// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file civitailinks.cpp
 * @brief The Civitai pages of the AI Enhance tab (civitailinks.h).
 */
#include "civitailinks.h"

#include <QRegularExpression>

namespace civitai {

namespace {

constexpr const char* kSite = "https://civitai.com/models?sort=Most+Downloaded";
/// The two kinds of file the models folder reads (enhancemodelstore.h).
constexpr const char* kFormats = "&fileFormats=SafeTensor&fileFormats=GGUF";

} // namespace

QUrl modelsPage() {
    // WHAT IS IN (2026-12-14), each a WHOLE checkpoint — the text encoders and the VAE inside the
    // file — which a models folder runs as it is: SD 1.5 and SDXL 1.0 (each run for real: a pass
    // of 18 s and 10 s on the development machine), Pony and Illustrious (SDXL's architecture, the
    // same 6.5 GB files; reasoned, not run); and FLUX.2 klein 4B, fine-tunes of the standard model
    // that borrow its text encoder and VAE (reasoned, not run). Civitai's API, asked for each base
    // model's 40 most downloaded checkpoints, gave whole files for all of them (klein 4B's are the
    // diffusion model alone, which borrows).
    // WHAT IS LEFT OUT: Flux.1 (D, S, Krea) — a whole Flux.1 checkpoint runs (measured), but most
    // of Civitai's are the diffusion model alone (11 or 22 GB), which needs two text encoders the
    // helper does not hand over (it gives one, as "llm_path"); klein 9B, and klein 4B-base, which
    // a recipe for the distilled model runs badly; NoobAI (anime by design; a third of its models
    // predict by v-prediction, which the runtime detects but nobody has run here); Pony V7 (another
    // architecture); SD 2.x and the distilled variants (LCM, Lightning, Hyper, Turbo), which want
    // other steps and guidance than their family's recipe.
    return QUrl(QLatin1String(kSite) + QStringLiteral("&types=Checkpoint"
                                                      "&baseModels=SD+1.5&baseModels=SDXL+1.0&baseModels=Pony"
                                                      "&baseModels=Illustrious&baseModels=Flux.2+Klein+4B")
                + QLatin1String(kFormats));
}

QStringList loraBaseModelsFor(const QString& family, const QStringList& names) {
    // (The family is what the runtime knows of a model; the names are what a model's maker calls
    // it, and Civitai's files are named by their base model often enough to tell an SDXL
    // checkpoint for Pony or Illustrious from one for SDXL itself: their LoRAs fit all three by
    // the sizes of their layers — the LoRA lists' own test, enhancemodelstore.h — but each is
    // made for one.)
    const QString said = names.join(QLatin1Char(' ')).toLower();
    auto says = [&](const char* word) { return said.contains(QLatin1String(word)); };

    if (family == QLatin1String("SD 1.x") || family == QLatin1String("SD 1.x Inpaint"))
        return {QStringLiteral("SD 1.5")};
    if (family == QLatin1String("SD 2.x") || family == QLatin1String("SD 2.x Inpaint"))
        return {QStringLiteral("SD 2.1"), QStringLiteral("SD 2.1 768"), QStringLiteral("SD 2.0"),
                QStringLiteral("SD 2.0 768")};
    if (family == QLatin1String("SDXL") || family == QLatin1String("SDXL Inpaint")) {
        if (says("pony"))
            return {QStringLiteral("Pony")};
        if (says("illustrious") || says("noob"))
            return {QStringLiteral("Illustrious"), QStringLiteral("NoobAI")};
        return {QStringLiteral("SDXL 1.0")};
    }
    if (family == QLatin1String("SD3.x")) {
        if (says("medium"))
            return {QStringLiteral("SD 3.5 Medium")};
        if (says("large"))
            return {QStringLiteral("SD 3.5 Large")};
        return {QStringLiteral("SD 3.5"), QStringLiteral("SD 3.5 Large"), QStringLiteral("SD 3.5 Medium"),
                QStringLiteral("SD 3")};
    }
    if (family == QLatin1String("Flux")) {
        if (says("schnell"))
            return {QStringLiteral("Flux.1 S")};
        if (says("krea"))
            return {QStringLiteral("Flux.1 Krea"), QStringLiteral("Flux.1 D")};
        return {QStringLiteral("Flux.1 D")};
    }
    if (family == QLatin1String("Flux.2 klein")) {
        // (A LoRA trained on the undistilled "base" model is listed too: the two have the same
        // layers, the LoRA lists read it as fitting, and most of klein's LoRAs are trained so.)
        static const QRegularExpression nineB(QStringLiteral("(^|[^0-9])9b"));
        if (nineB.match(said).hasMatch())
            return {QStringLiteral("Flux.2 Klein 9B"), QStringLiteral("Flux.2 Klein 9B-base")};
        return {QStringLiteral("Flux.2 Klein 4B"), QStringLiteral("Flux.2 Klein 4B-base")};
    }
    if (family == QLatin1String("Flux.2"))
        return {QStringLiteral("Flux.2 D")};
    if (family == QLatin1String("Chroma"))
        return {QStringLiteral("Chroma")};
    if (family == QLatin1String("Z-Image"))
        return {QStringLiteral("ZImageTurbo"), QStringLiteral("ZImageBase")};
    if (family == QLatin1String("Qwen Image"))
        return {QStringLiteral("Qwen")};
    if (family == QLatin1String("Qwen Image 2.1"))
        return {QStringLiteral("Qwen 2.1")};
    return {};
}

QUrl lorasPage(const QStringList& baseModels) {
    if (baseModels.isEmpty())
        return QUrl();
    // CIVITAI'S SEARCH PAGE (the user's find, 2026-12-14), not the model list: it is what the
    // site's own search shows, and it sorts LoRAs by downloads where asked. Its address is read by
    // src/components/Search/parsers/model.parser.ts: `baseModel` and `modelType` are arrays (the
    // key repeated, query-string's default), `sortBy` one of the index's sorts — the index's name
    // is in the value (`models_v9`), and a value the site no longer knows is dropped by its parser
    // ("retries without the params that failed"), which leaves the page on its default order
    // rather than empty. A space is written "%20", as the site writes it.
    // (DoRA, Civitai's third kind of LoRA, is left out: the runtime applies a DoRA's low-rank part
    // and not its magnitude — "TODO: .dora_scale" in the pinned stable-diffusion.cpp's lora.hpp.)
    QString url = QStringLiteral("https://civitai.com/search/models?");
    for (const QString& base : baseModels)
        url += QStringLiteral("baseModel=") + QString::fromLatin1(QUrl::toPercentEncoding(base)) + QLatin1Char('&');
    url += QStringLiteral("modelType=LORA&modelType=LoCon&sortBy=models_v9%3Ametrics.downloadCount%3Adesc");
    return QUrl(url);
}

} // namespace civitai
