// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file environmentpanel.h
 * @brief The "Environment" properties tab: live controls for the viewport's image-based lighting.
 *
 * A self-contained docker panel (its own module, like AssetManagerWidget and the Preferences
 * panels) that drives the viewport's lighting: the HDRI environment (through HdriSelector), the
 * backdrop drawn behind the figure (mode / blur / brightness / dome radius — in the IMAGE mode, a
 * picture with its fit, zoom, offset, brightness, contrast, saturation and blur, and in the COLOR
 * mode one color or two in a linear or radial gradient with its stops, angle and centre:
 * scene/backdropimage.h), exposure and the
 * tonemap toggle, the IBL diffuse/specular levels, an ambient fill, the key light (intensity +
 * aim) and its shadows (enable / intensity / softness / reach), the skin and rim accents, and the
 * environment rotation. Every control except the HDRI selector is a live shader dial (no IBL
 * re-bake), so tweaking is instant — the point being to dial in the values that will become the
 * defaults. It talks to the viewport through the ViewportWidget facade; it owns no Vulkan state.
 *
 * Undo: every completed edit gesture (a scrub or type-in, a per-row restore button, a toggle, the
 * backdrop-mode pick, a backdrop picture's pick, a color picked in the dialog, a gradient stop
 * or the angle dragged, restore-all) is ONE entry on the viewport's
 * unified undo stack. The panel brackets each gesture with beginSettingsEdit/commitSettingsEdit —
 * depth-counted, so composite gestures fold into one entry — and registers the pre-edit
 * LightingSettings with the backdrop's picture as it was (EnvironmentEdit); an undo/redo that
 * lands renderer-side comes back through ViewportWidget::lightingRestored and is mirrored into
 * the widgets with their signals blocked. HDRI switches are deliberately NOT on the stack (a
 * switch is a re-bake, not a cheap state re-apply).
 *
 * The dials are TABLE-DRIVEN: addValueRow / addToggleRow bind a widget to one LightingSettings
 * member and record the pair, and the live push, the per-row restore, restore-all and the
 * restored-state sync all iterate those records — adding a dial is one addValueRow line.
 */

#ifndef ENVIRONMENTPANEL_H
#define ENVIRONMENTPANEL_H

#include "colorswatch.h"
#include "editbracket.h"
#include "lightingsettings.h"
#include "propertyrows.h"

#include <QWidget>

#include <vector>

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;

namespace pose {

class AngleDial;
class DragNumberBox;
class GradientBar;
class HdriSelector;
class MenuPickerButton;
class SegmentedButtons;
class ViewportWidget;

class EnvironmentPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport this panel controls (its lighting/environment). Not owned.
    explicit EnvironmentPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

    /// Makes the panorama at @p path the scene's environment, as a pick in the HDRI menu does
    /// (one bake in the viewport, the key light re-aimed), and shows it in the HDRI row. What a
    /// library tab asks for a panorama opened in it (AssetManagerWidget::environmentRequested),
    /// and a panorama named on the command line.
    void setEnvironmentFile(const QString& path);

    /// Makes the picture at @p path the IMAGE BACKDROP, as Browse… does — the
    /// picture and the Image mode, one undo step. What a library tab asks for a picture opened
    /// in a Backdrops folder (AssetManagerWidget::backdropRequested).
    void setBackdropImageFile(const QString& path);

public slots:
    /// What an accepted pick of the Color mode's color 1 (2) runs: that color, as the screen shows
    /// it (0xRRGGBB), one undo step — the scripted test's door, as the color dialog is modal
    /// (`ui call environment.panel 0 setBackdropColor1Rgb <0xRRGGBB as a decimal number>`).
    void setBackdropColor1Rgb(int rgb);
    void setBackdropColor2Rgb(int rgb);

protected:
    /// The first show: one label column over the tab's groups (propertyrows::LabelColumn).
    void showEvent(QShowEvent* event) override;

private:
    void buildUi();
    void buildEnvironmentRow(QFormLayout* form); // the HDRI selector + its restore button
    void pushSettings();                         // sends m_settings to the viewport
    void resetToDefaults();

    // Backdrop mode row (Off / Environment / Dome — a MenuPickerButton, the app's picker pattern)
    // and its state plumbing. setBackdropMode is the one mutation path (undo-bracketed);
    // syncBackdropModeUi mirrors m_settings into the picker's caption + check mark.
    void buildBackdropModeRow(QFormLayout* form);
    void setBackdropMode(int mode);
    void syncBackdropModeUi();
    // The Image mode's own rows: the picture (a file field with a Browse… button: the system's
    // open dialog, since 2026-12-13 — a thumbnail menu until then) and the fit (Fill / Fit /
    // Stretch: a MenuPickerButton). chooseBackdropImage is the picture's one mutation path
    // (undo-bracketed, the Image mode with it; an empty path removes the picture, the mode
    // kept: the row's x); setBackdropFit the fit's. browseBackdropImage asks for a file and
    // hands it to chooseBackdropImage; showBackdropImage mirrors a path in the field (the file's
    // name, the whole path as its tooltip, the x greyed with no picture) and emits nothing. The
    // backdrop starts with no picture, and the Image mode chosen with none shows the plain grey.
    void buildBackdropImageRows(QFormLayout* form);
    void chooseBackdropImage(const QString& path);
    void browseBackdropImage();
    void showBackdropImage(const QString& path);
    void setBackdropFit(int fit);
    // The Color mode's own rows (2026-12-14): the Fill (Solid / Linear / Radial: a segmented
    // choice), the two colors as swatches (color 2 a gradient's alone), and the Gradient — a bar
    // showing it, a handle for each color's stop (drag: move the stop; click: the color's
    // dialog) and the two stops' number boxes under it. The Angle (with its dial) and the Centre
    // are ordinary dials (m_dials). setBackdropFill is the fill's one mutation path, pickBackdrop-
    // Color a color's (the dialog: live, one undo step, Cancel puts back), setGradientStops the
    // stops' (live, in the caller's bracket); syncBackdropColorUi mirrors m_settings into those
    // widgets, signals blocked.
    void buildBackdropColorRows(QFormLayout* form);
    void setBackdropFill(int fill);
    void pickBackdropColor(int which);
    void setGradientStops(double start, double end);
    void syncBackdropColorUi();
    /// GREYS THE ROWS THAT DO NOTHING in the state shown, their values kept and shown: the
    /// backdrop's Blur and Brightness with the backdrop Off, the Dome radius in any mode but Dome,
    /// the shadow's Intensity, Softness and Reach with the shadows off. Called wherever a mode or
    /// a switch may have changed. The backdrop's rows of the OTHER kinds are hidden, not greyed:
    /// the environment's Blur, Brightness and Dome radius in the Image and Color modes, the
    /// picture's rows but in the Image mode, the color's but in the Color mode (and of those the
    /// gradient's with a Solid fill, the Angle with a Radial one).
    void syncRowStates();

    // Undo bracketing: every committed edit gesture (a dial scrub or type-in, a restore button,
    // a toggle, restore-all) is wrapped begin → mutate/push → commit. begin snapshots
    // m_settings once per outermost gesture; commit registers that snapshot on the viewport's
    // undo stack if anything actually changed. Depth-counted so composite edits (restore-all
    // fires the checkbox's own wrapped handler) register as ONE entry. The counting and the
    // snapshot are EditBracket's (editbracket.h), shared with the Cartoon tab.
    void beginSettingsEdit();
    void commitSettingsEdit();
    // Undo/redo landed a lighting state (already applied renderer-side): mirror it into
    // m_settings + the widgets, signals blocked so nothing re-pushes or re-registers.
    void applyRestoredSettings(const LightingSettings& settings);
    // ... and the backdrop's picture (the viewport's backdropImageRestored).
    void applyRestoredBackdrop(const QString& path);

    // Builds a labelled DragNumberBox row (the app-standard scrub field — drag to change, click to
    // type) into @p form, bound to @p member: its valueChanged writes the member and pushes live,
    // and a small restore button on its right snaps just that dial back to the member's
    // LightingSettings default. The row is recorded in m_dials for restore-all / restored-state
    // sync. Rows are built while m_settings is still default-constructed, so the initial value
    // IS the default. @p tip is the row's tooltip: what the manual's Lighting and Environment
    // page says the setting does (docs/manual/environment.md — change the two together).
    DragNumberBox* addValueRow(QFormLayout* form, const QString& label, const QString& tip, double min, double max,
                               double step, float LightingSettings::*member);
    // The checkbox analogue for a bool member (no restore button; a toggle is its own gesture).
    QCheckBox* addToggleRow(QFormLayout* form, const QString& label, const QString& tip,
                            bool LightingSettings::*member);

    ViewportWidget*  m_viewport = nullptr;
    LightingSettings m_settings;   // current values; the source of truth pushed to the viewport
    QString          m_backdropImage; // the image backdrop's picture ("" = none), pushed with them

    /// What one gesture edits: the dials and the backdrop's picture (a pick is a lighting edit).
    struct EnvironmentEdit {
        LightingSettings lighting;
        QString          backdropImage;
        bool operator!=(const EnvironmentEdit& o) const { return lighting != o.lighting || backdropImage != o.backdropImage; }
    };
    EnvironmentEdit current() const { return {m_settings, m_backdropImage}; }
    EditBracket<EnvironmentEdit> m_edit; // the open gesture: its depth and the state it began from

    HdriSelector*     m_hdri = nullptr;         // the HDRI row's picker (see hdriselector.h)
    MenuPickerButton* m_backdropMode = nullptr; // Off / Environment / Dome / Image
    QLineEdit*        m_backdropPicture = nullptr; // the Image mode's picture: its file name, read only
    QToolButton*      m_backdropClear = nullptr;   // the Picture row's x: removes the picture
    MenuPickerButton* m_backdropFit = nullptr;     // Fill / Fit / Stretch
    QFormLayout*      m_backdropForm = nullptr;    // the Backdrop group's form (its rows shown by mode)
    // The Color mode's (buildBackdropColorRows). [0] color 1, [1] color 2.
    SegmentedButtons*      m_backdropFill = nullptr;   // Solid / Linear / Radial
    QWidget*               m_fillField = nullptr;      // its row's field
    QLabel*                m_colorLabel[2] = {};       // "Color" (Solid) / "Color 1", and "Color 2"
    QPushButton*           m_colorSwatch[2] = {};
    QWidget*               m_colorField[2] = {};
    GradientBar*           m_gradientBar = nullptr;
    DragNumberBox*         m_stopBox[2] = {};          // the stops, under the bar's two ends
    QLabel*                m_gradientLabel = nullptr;
    QWidget*               m_gradientField = nullptr;
    AngleDial*             m_angleDial = nullptr;      // beside the Angle row's box
    colorswatch::ColorPick m_colorPick;                // the one color dialog of the tab

    /// A dial bound to one float member of LightingSettings: its row's widgets (propertyrows.h)
    /// and the member.
    struct DialRow {
        propertyrows::ScrubRow   ui;
        float LightingSettings::*member;
    };
    /// A checkbox bound to one bool member.
    struct ToggleRow {
        QCheckBox*              box;
        bool LightingSettings::*member;
    };
    std::vector<DialRow>   m_dials;   // in build (= panel) order
    std::vector<ToggleRow> m_toggles;
    propertyrows::LabelColumn m_labelColumn; // every row label: one column over the tab's seven groups
    propertyrows::FoldMemory  m_folds;       // the groups fold, and are remembered (PREF_ENVIRONMENT_GROUPS_OPEN)
};

} // namespace pose

#endif // ENVIRONMENTPANEL_H
