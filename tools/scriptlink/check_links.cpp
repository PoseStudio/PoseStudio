// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_links.cpp
 * @brief The script-link reader's guard (CTest `script-link-check`): AssetScriptLink::follow()
 *        and loneFigureIn() on synthetic content-library scripts in a temporary library.
 *
 * Each form a vendor's script takes is written out and followed: the content library's folder
 * link in its two-level and one-level forms, a web link, a loader by a content-relative path in
 * a variable, a loader by "%1".arg(the script's folder), a literal the reader finds with no call
 * around it, an absolute Windows path with escaped backslashes, single quotes, comments that
 * hold calls, a chain of links, a circle, a dead link, a program, an encrypted script and a
 * binary one — and which folders open their character: one figure (plain and gzip), two, none,
 * a wearable alone, a prop alone, and wearables and props beside the character. And what a link
 * must NOT lead to: a file PoseStudio does not open itself (a program or a document beside the
 * script), and a network share. And that reading stays quick on what was never written to be a
 * link: a script of very many tokens, one whose variables multiply, one of many dead ends.
 *
 * Usage: PoseStudioScriptLinkCheck                       — the checks; exit code = failures
 *        PoseStudioScriptLinkCheck --follow <script> [<content root>...]
 *                                                        — where a real script leads
 */

#include "assetscriptlink.h"

#include "checktool_gzip.h"
#include "checktool_qt.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdint>
#include <cstdio>

namespace {

using checktool::check;

bool samePath(const QString& a, const QString& b) {
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}

const char* kindName(AssetScriptLink::Link::Kind k) {
    using K = AssetScriptLink::Link::Kind;
    switch (k) {
    case K::None: return "none";
    case K::Folder: return "folder";
    case K::File: return "file";
    case K::Url: return "url";
    }
    return "?";
}

const char* problemName(AssetScriptLink::Link::Problem p) {
    using P = AssetScriptLink::Link::Problem;
    switch (p) {
    case P::None: return "none";
    case P::Unreadable: return "unreadable";
    case P::NotALink: return "not a link";
    case P::Missing: return "missing";
    case P::Unsupported: return "not a file PoseStudio opens";
    }
    return "?";
}

/// A file of the test's own. One that cannot be written is a FAILED CHECK that names it
/// (checktool_qt.h): it said "cannot write" before, and the run could still pass.
void write(const QString& path, const QByteArray& bytes) {
    checktool::writeFile(path, bytes);
}

/// A gzip stream around @p data (checktool_gzip.h).
QByteArray gzip(const QByteArray& data) {
    const std::vector<std::uint8_t> packed = checktool::gzip(data.constData(), static_cast<std::size_t>(data.size()));
    return QByteArray(reinterpret_cast<const char*>(packed.data()), static_cast<qsizetype>(packed.size()));
}

/// A character preset: the figure node and its skeleton, a chain of 30 bones parented in the file.
QByteArray characterPreset() {
    QByteArray nodes =
        R"({"id":"Figure","url":"/data/x/Figure.dsf#Figure","geometries":[{"url":"/data/x/Figure.dsf#geometry"}]})";
    QByteArray parent = "Figure";
    for (int i = 0; i < 30; ++i) {
        const QByteArray bone = "bone" + QByteArray::number(i);
        nodes += R"(,{"id":")" + bone + R"(","url":"/data/x/Figure.dsf#)" + bone + R"(","parent":"#)" + parent + "\"}";
        parent = bone;
    }
    return R"({"file_version":"0.6.0.0","asset_info":{"type":"scene_subset"},"scene":{"nodes":[)" + nodes + "]}}";
}
const QByteArray kFigurePreset = characterPreset();
const QByteArray kStandaloneProp =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"scene_subset"},"scene":{"nodes":[)"
    R"({"id":"Wand","url":"/data/x/Wand.dsf#Wand","geometries":[{"url":"/data/x/Wand.dsf#geometry"}]}]}})";
const QByteArray kWearablePreset =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"wearable"},"scene":{"nodes":[)"
    R"({"id":"Boots","url":"/data/x/Boots.dsf#Boots","conform_target":"name://@selection:",)"
    R"("geometries":[{"url":"/data/x/Boots.dsf#geometry"}]}]}})";
const QByteArray kPropOnBone =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"wearable"},"scene":{"nodes":[)"
    R"({"id":"Prop","url":"/data/x/Prop.dsf#Prop","parent":"name://@selection/hip:",)"
    R"("geometries":[{"url":"/data/x/Prop.dsf#geometry"}]}]}})";
const QByteArray kShapePreset =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"preset_shape"},"scene":{"modifiers":[{"url":"#Body"}]}})";
const QByteArray kMaterialPreset =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"preset_material"},"scene":{"materials":[{"url":"#Skin","geometry":"#geometry"}]}})";
const QByteArray kBaseFigure =
    R"({"file_version":"0.6.0.0","asset_info":{"type":"figure"},"geometry_library":[{"id":"geometry","vertices":{"count":0,"values":[]}}]})";

QByteArray folderLink(const QString& relative) {
    return QStringLiteral(
               "var oPane = MainWindow.getPaneMgr().findPane(\"ContentLibraryPane\");\r\n"
               "var sPath = MainWindow.getPaneMgr().findPane(\"ContentLibraryPane\").getSelectedContainer().getFullPath();\r\n"
               "oPane.browseToNativeFolder(sPath + \"%1\");\r\n")
        .arg(relative)
        .toUtf8();
}

int followOne(const QStringList& args) {
    const QString script = args.at(2);
    const QStringList roots = args.mid(3);
    const AssetScriptLink::Link link = AssetScriptLink::follow(script, roots);
    std::printf("kind:    %s\ntarget:  %s\nproblem: %s\nmissing: %s\n", kindName(link.kind),
                qPrintable(link.kind == AssetScriptLink::Link::Kind::Url ? link.target
                                                                       : QDir::toNativeSeparators(link.target)),
                problemName(link.problem),
                qPrintable(link.missing));
    if (link.kind == AssetScriptLink::Link::Kind::Folder) {
        std::printf("figure:  %s\n",
                    qPrintable(QDir::toNativeSeparators(AssetScriptLink::loneFigureIn(link.target))));
    }
    return 0;
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioScriptLinkCheck                                     the checks of the script-link reader\n"
    "                                                                     (CTest script-link-check)\n"
    "       PoseStudioScriptLinkCheck --follow <script> [content root...]  where a real script leads\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--follow", 1}}, kUsage); code >= 0) {
        return code;
    }
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() >= 3 && args.at(1) == QLatin1String("--follow")) {
        return followOne(args);
    }

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::printf("no temporary folder\n");
        return 1;
    }
    using Link = AssetScriptLink::Link;
    const QString lib = tmp.path() + QStringLiteral("/My Library");
    const QString chars = lib + QStringLiteral("/People/Gen Female/Characters");
    const QString product = chars + QStringLiteral("/Vendor Char");
    const QString charFolder = product + QStringLiteral("/Char for Gen");
    const QString charDuf = charFolder + QStringLiteral("/Char.duf");

    write(charDuf, kFigurePreset);
    write(charDuf + QStringLiteral(".png"), "png");
    write(charFolder + QStringLiteral("/Shape Apply.duf"), kShapePreset);
    write(charFolder + QStringLiteral("/Shape Remove.duf"), kShapePreset);
    QDir().mkpath(charFolder + QStringLiteral("/Materials"));
    write(charFolder + QStringLiteral("/Materials/Skin.duf"), kMaterialPreset);

    // The content library's folder link, both levels a vendor ships.
    write(chars + QStringLiteral("/Vendor Char.dsa"), folderLink(QStringLiteral("/Vendor Char/Char for Gen")));
    write(product + QStringLiteral("/Vendor Char.dsa"), folderLink(QStringLiteral("/Char for Gen")));
    // A web link.
    write(product + QStringLiteral("/Vendor-Site.com.dsa"), "App.showURL(\"https://vendor.example.com\");");
    // A loader by a content-relative path held in a variable.
    write(chars + QStringLiteral("/Loader Content.dsa"),
          "// Loads the character\r\nvar sFile = \"/People/Gen Female/Characters/Vendor Char/Char for Gen/Char.duf\";\r\n"
          "var oContentMgr = App.getContentMgr();\r\noContentMgr.openFile( sFile, true );\r\n");
    // A loader by "%1".arg(the script's own folder).
    write(chars + QStringLiteral("/Loader Arg.dsa"),
          "var oFile = new FileInfo( getScriptFileName() );\nvar sDir = oFile.path();\n"
          "App.getContentMgr().openNativeFile( String(\"%1/Vendor Char/Char for Gen/Char.duf\").arg( sDir ), false );\n");
    // A literal with no recognised call around it.
    write(chars + QStringLiteral("/Loader Literal.dsa"),
          "var aFiles = [ 'Vendor Char/Char for Gen/Char.duf' ];\nfor (var i = 0; i < aFiles.length; i++) { doLoad(aFiles[i]); }\n");
    // An absolute Windows path with escaped backslashes.
    write(chars + QStringLiteral("/Absolute.dsa"),
          QStringLiteral("App.getContentMgr().openFile(\"%1\");").arg(QDir::toNativeSeparators(charDuf).replace(QLatin1String("\\"), QLatin1String("\\\\"))).toUtf8());
    // Single quotes, and calls in comments that must not be followed.
    write(chars + QStringLiteral("/Commented.dsa"),
          "// App.showURL('https://wrong.example');\n/* oPane.browseToNativeFolder(sPath + '/Nope'); */\n"
          "var sPath = oPane.getSelectedContainer().getFullPath();\noPane.browseToNativeFolder(sPath + '/Vendor Char');\n");
    // A chain: a loader of another script.
    write(chars + QStringLiteral("/Chain.dsa"), "App.getContentMgr().openFile(sPath + \"/Vendor Char/Vendor Char.dsa\");");
    // A circle.
    write(chars + QStringLiteral("/Circle A.dsa"), "openFile(sPath + \"/Circle B.dsa\");");
    write(chars + QStringLiteral("/Circle B.dsa"), "openFile(sPath + \"/Circle A.dsa\");");
    // A dead link, a program, an encrypted script, a binary one.
    write(chars + QStringLiteral("/Dead.dsa"), folderLink(QStringLiteral("/Gone")));
    write(chars + QStringLiteral("/Program.dsa"),
          "this.oProcess = new Process(findAbsContentFilePath( \"Scripts/Tool/Tool.exe\" ));\n"
          "if( !this.oProcess.start() ){ MessageBox.critical( qsTr(\"Could not start the process.\"), qsTr(\"Fatal Error\"), qsTr(\"&OK\") ); }\n");
    write(chars + QStringLiteral("/Encrypted.dse"), "\x01\x02\x03 not text");
    write(chars + QStringLiteral("/Binary.dsa"), QByteArray("\x00\x01\x02 binary", 10));
    // What a link must not lead to: a program, a document, a machine of the script's choosing.
    write(chars + QStringLiteral("/setup.exe"), "MZ");
    write(chars + QStringLiteral("/Manual.pdf"), "%PDF");
    write(chars + QStringLiteral("/Setup.dsa"), "App.getContentMgr().openFile(\"setup.exe\");");
    write(chars + QStringLiteral("/Manual.dsa"), "App.getContentMgr().openNativeFile(sPath + \"/Manual.pdf\");");
    write(chars + QStringLiteral("/Share.dsa"), "App.getContentMgr().openFile(\"//server.invalid/share/Char.duf\");");
    // ... and a later call that does lead somewhere still wins.
    write(chars + QStringLiteral("/Setup Then Folder.dsa"),
          "App.getContentMgr().openFile(\"setup.exe\");\noPane.browseToNativeFolder(sPath + \"/Vendor Char\");\n");
    // What was not written to be a link, read in bounded time: a script of very many tokens with
    // its link at the very end, one whose variables multiply (each the sum of forty of the one
    // before, seven deep), and one with more dead ends than the reader follows.
    write(chars + QStringLiteral("/Huge.dsa"), QByteArray("x=").repeated(200000) + "0;\n" + folderLink(QStringLiteral("/Vendor Char")));
    QByteArray multiplying = "var a0 = \"x\";\n";
    for (int i = 1; i <= 7; ++i) {
        const QByteArray before = "a" + QByteArray::number(i - 1);
        multiplying += "var a" + QByteArray::number(i) + " = " + before + (" + " + before).repeated(39) + ";\n";
    }
    write(chars + QStringLiteral("/Multiplying.dsa"), multiplying + "App.getContentMgr().openFile(a7);\n");
    QByteArray deadEnds;
    for (int i = 0; i < 70; ++i) deadEnds += "App.getContentMgr().openFile(sPath + \"/gone " + QByteArray::number(i) + ".duf\");\n";
    write(chars + QStringLiteral("/Dead Ends.dsa"), deadEnds + folderLink(QStringLiteral("/Vendor Char")));
    // A chain as long as the reader follows, and one script longer: "Hop 1" leads through three
    // more scripts to the folder the fourth names; "Hop 0" is a fifth in front of them.
    write(chars + QStringLiteral("/Hop 4.dsa"), folderLink(QStringLiteral("/Vendor Char")));
    for (int hop = 3; hop >= 0; --hop) {
        write(chars + QStringLiteral("/Hop %1.dsa").arg(hop), QStringLiteral("openFile(sPath + \"/Hop %1.dsa\");").arg(hop + 1).toUtf8());
    }
    // A script as a Windows editor may save it: UTF-8 behind a byte-order mark, and UTF-16.
    write(chars + QStringLiteral("/Marked.dsa"), QByteArray("\xEF\xBB\xBF") + folderLink(QStringLiteral("/Vendor Char")));
    {
        const QString text = QString::fromUtf8(folderLink(QStringLiteral("/Vendor Char")));
        QByteArray    wide("\xFF\xFE", 2);
        wide.append(reinterpret_cast<const char*>(text.utf16()), text.size() * 2);
        write(chars + QStringLiteral("/Wide.dsa"), wide);
    }
    // A path spelled like a share is a CONTENT path (the reader never asks a machine of the
    // script's choosing): where the library has that folder, the file in it is what is found ...
    const QString inLibrary = lib + QStringLiteral("/server.invalid/found/Char.duf");
    write(inLibrary, kFigurePreset);
    write(chars + QStringLiteral("/Share Found.dsa"), "App.getContentMgr().openFile(\"//server.invalid/found/Char.duf\");");
#ifdef Q_OS_WIN
    // ... and a file that IS there is not reached by spelling its path as a device path.
    write(chars + QStringLiteral("/Device.dsa"), QStringLiteral("App.getContentMgr().openFile(\"//?/%1\");").arg(charDuf).toUtf8());
#endif
    // A script outside the library, linking by a content-relative path.
    const QString outside = tmp.path() + QStringLiteral("/Elsewhere/Outside.dsa");
    write(outside, "App.getContentMgr().openFile(\"/People/Gen Female/Characters/Vendor Char/Char for Gen/Char.duf\");");

    // Folders for loneFigureIn: two figures, one gzip figure, a base figure, presets only.
    write(lib + QStringLiteral("/Two/A.duf"), kFigurePreset);
    write(lib + QStringLiteral("/Two/B.duf"), gzip(kFigurePreset));
    write(lib + QStringLiteral("/Gz/One.duf"), gzip(kFigurePreset));
    write(lib + QStringLiteral("/Gz/Pose.duf"), gzip(kShapePreset));
    write(lib + QStringLiteral("/Base/Figure.dsf"), kBaseFigure);
    write(lib + QStringLiteral("/Wearable/Boots.duf"), kWearablePreset);
    write(lib + QStringLiteral("/Wearable/Leather.duf"), kMaterialPreset);
    write(lib + QStringLiteral("/Dressed/Char.duf"), kFigurePreset);
    write(lib + QStringLiteral("/Dressed/Boots.duf"), gzip(kWearablePreset));
    write(lib + QStringLiteral("/Dressed/Prop.duf"), kPropOnBone);
    write(lib + QStringLiteral("/Dressed/Wand.duf"), kStandaloneProp);
    write(lib + QStringLiteral("/Prop/Wand.duf"), kStandaloneProp);
    write(lib + QStringLiteral("/Prop/Wand in Hand.duf"), kPropOnBone);
    write(lib + QStringLiteral("/Presets/Skin.duf"), kMaterialPreset);
    write(lib + QStringLiteral("/Presets/Shape.duf"), kShapePreset);
    write(lib + QStringLiteral("/Presets/Broken.duf"), "{\"scene\":{\"nodes\":[{\"geometries\":");

    auto expect = [&](const QString& script, Link::Kind kind, const QString& target,
                      Link::Problem problem = Link::Problem::None, const QStringList& roots = {}) {
        const Link link = AssetScriptLink::follow(script, roots);
        const bool ok = link.kind == kind && link.problem == problem &&
                        (target.isEmpty() ? true : (kind == Link::Kind::Url ? link.target == target
                                                                            : samePath(link.target, target)));
        check(ok, QStringLiteral("%1 -> %2 %3 (%4)%5")
                      .arg(QFileInfo(script).fileName(), QString::fromLatin1(kindName(link.kind)),
                           link.kind == Link::Kind::Url ? link.target : QDir::toNativeSeparators(link.target),
                           QString::fromLatin1(problemName(link.problem)),
                           link.missing.isEmpty() ? QString() : QStringLiteral(" missing ") + link.missing));
    };

    expect(chars + QStringLiteral("/Vendor Char.dsa"), Link::Kind::Folder, charFolder);
    expect(product + QStringLiteral("/Vendor Char.dsa"), Link::Kind::Folder, charFolder);
    expect(product + QStringLiteral("/Vendor-Site.com.dsa"), Link::Kind::Url, QStringLiteral("https://vendor.example.com"));
    expect(chars + QStringLiteral("/Loader Content.dsa"), Link::Kind::File, charDuf);
    expect(chars + QStringLiteral("/Loader Arg.dsa"), Link::Kind::File, charDuf);
    expect(chars + QStringLiteral("/Loader Literal.dsa"), Link::Kind::File, charDuf);
    expect(chars + QStringLiteral("/Absolute.dsa"), Link::Kind::File, charDuf);
    expect(chars + QStringLiteral("/Commented.dsa"), Link::Kind::Folder, product);
    expect(chars + QStringLiteral("/Chain.dsa"), Link::Kind::Folder, charFolder);
    expect(chars + QStringLiteral("/Circle A.dsa"), Link::Kind::None, {}, Link::Problem::NotALink);
    expect(chars + QStringLiteral("/Dead.dsa"), Link::Kind::None, {}, Link::Problem::Missing);
    expect(chars + QStringLiteral("/Program.dsa"), Link::Kind::None, {}, Link::Problem::NotALink);
    expect(chars + QStringLiteral("/Encrypted.dse"), Link::Kind::None, {}, Link::Problem::Unreadable);
    expect(chars + QStringLiteral("/Binary.dsa"), Link::Kind::None, {}, Link::Problem::Unreadable);
    expect(chars + QStringLiteral("/Setup.dsa"), Link::Kind::None, {}, Link::Problem::Unsupported);  // a program is not opened
    expect(chars + QStringLiteral("/Manual.dsa"), Link::Kind::None, {}, Link::Problem::Unsupported); // nor a document
    expect(chars + QStringLiteral("/Share.dsa"), Link::Kind::None, {}, Link::Problem::Missing);      // a share is not probed
    expect(chars + QStringLiteral("/Setup Then Folder.dsa"), Link::Kind::Folder, product);
    QElapsedTimer boundedTimer;
    boundedTimer.start();
    expect(chars + QStringLiteral("/Huge.dsa"), Link::Kind::Folder, product);                        // 400,000 tokens, then the link
    expect(chars + QStringLiteral("/Multiplying.dsa"), Link::Kind::None, {}, Link::Problem::NotALink); // 40^7 terms are not evaluated
    check(boundedTimer.elapsed() < 20000, QStringLiteral("... and both are read at once, not after minutes"));
    expect(chars + QStringLiteral("/Dead Ends.dsa"), Link::Kind::None, {}, Link::Problem::Missing);  // the reader gives up
    expect(chars + QStringLiteral("/Hop 1.dsa"), Link::Kind::Folder, product);                       // four scripts in a row are followed
    expect(chars + QStringLiteral("/Hop 0.dsa"), Link::Kind::None, {}, Link::Problem::NotALink);     // ... and a fifth is one too many
    expect(chars + QStringLiteral("/Marked.dsa"), Link::Kind::Folder, product);                      // a byte-order mark is passed over
    expect(chars + QStringLiteral("/Wide.dsa"), Link::Kind::None, {}, Link::Problem::Unreadable);    // UTF-16 reads as a binary script: not followed
    expect(chars + QStringLiteral("/Share Found.dsa"), Link::Kind::File, inLibrary);                 // "//host/…" is read as a content path
#ifdef Q_OS_WIN
    expect(chars + QStringLiteral("/Device.dsa"), Link::Kind::None, {}, Link::Problem::Missing);     // "//?/C:/…" too: the file is not reached
#endif
    expect(outside, Link::Kind::None, {}, Link::Problem::Missing);          // no root to find it under
    expect(outside, Link::Kind::File, charDuf, Link::Problem::None, {lib}); // ... and with the library

    check(AssetScriptLink::isScriptFile(QStringLiteral("a.DSA")) && AssetScriptLink::isScriptFile(QStringLiteral("a.dse")) &&
              AssetScriptLink::isScriptFile(QStringLiteral("a.dsb")) && !AssetScriptLink::isScriptFile(QStringLiteral("a.duf")),
          QStringLiteral("isScriptFile: .dsa .dse .dsb, not .duf"));

    auto expectFigure = [&](const QString& folder, const QString& want) {
        const QString got = AssetScriptLink::loneFigureIn(folder);
        check(want.isEmpty() ? got.isEmpty() : samePath(got, want),
              QStringLiteral("loneFigureIn(%1) = %2").arg(QFileInfo(folder).fileName(),
                                                          got.isEmpty() ? QStringLiteral("(none)") : QFileInfo(got).fileName()));
    };
    expectFigure(charFolder, charDuf);                               // one figure among shape presets
    expectFigure(lib + QStringLiteral("/Gz"), lib + QStringLiteral("/Gz/One.duf")); // gzip
    expectFigure(lib + QStringLiteral("/Base"), lib + QStringLiteral("/Base/Figure.dsf"));
    expectFigure(lib + QStringLiteral("/Two"), {});                  // two: the user chooses
    expectFigure(lib + QStringLiteral("/Presets"), {});              // presets only (and a broken file)
    expectFigure(product, {});                                       // the figure is a level down
    expectFigure(lib + QStringLiteral("/Wearable"), {});             // clothing alone is no character
    expectFigure(lib + QStringLiteral("/Prop"), {});                 // nor is a prop with no skeleton
    expectFigure(lib + QStringLiteral("/Dressed"), lib + QStringLiteral("/Dressed/Char.duf")); // ... beside one

    return checktool::finish();
}
