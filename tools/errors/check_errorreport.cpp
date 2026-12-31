// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_errorreport.cpp
 * @brief Checks of what an ERROR REPORT may carry and how reports are told apart
 *        (diagnostics/reportscrub.h), and of the session's timings (diagnostics/perflog.h).
 *
 * The promise an error report makes to the user is that nothing of theirs is in it: no folder,
 * no file name, not their account's or their computer's name, no e-mail address. That promise is
 * ReportScrub::scrub(), and these are its checks — every kind of path a message can hold, on
 * every platform's spelling, with what must SURVIVE beside it (the file's kind, the
 * application's own files, a web address, a stack frame). Then the fingerprint, which decides
 * which reports are one problem on the server; then PerfLog, whose numbers go into a report.
 *
 * QtCore only. Registered with CTest (`ctest -R error-report-check`).
 * Exit code = number of failed checks (0 = green).
 */

#include "perflog.h"
#include "reportscrub.h"

#include "checktool.h"
#include "checktool_qt.h"

#include <QString>
#include <QStringList>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace {

using checktool::check;

ReportScrub::Rules rules() {
    ReportScrub::Rules r;
    r.appDir = QStringLiteral("C:/Program Files/PoseStudio");
    r.userNames = QStringList{QStringLiteral("janedoe"), QStringLiteral("Jane Doe")};
    r.hostName = QStringLiteral("STUDIO-PC");
    return r;
}

QString scrubbed(const QString& text) {
    return ReportScrub::scrub(text, rules());
}

/// @p text scrubbed is exactly @p expected.
void becomes(const char* name, const QString& text, const QString& expected) {
    const QString out = scrubbed(text);
    check(out == expected, name, out);
}

/// @p text scrubbed holds none of @p secrets and all of @p kept.
void hides(const char* name, const QString& text, const QStringList& secrets, const QStringList& kept = {}) {
    const QString out = scrubbed(text);
    bool          ok = true;
    for (const QString& secret : secrets) {
        ok = ok && !out.contains(secret, Qt::CaseInsensitive);
    }
    for (const QString& word : kept) {
        ok = ok && out.contains(word);
    }
    check(ok, name, out);
}

void checkPaths() {
    checktool::section("Paths are taken out, the file's kind is kept");

    becomes("a Windows path with spaces, mid-sentence",
            QStringLiteral(R"(Cannot open "C:\Users\Jane Doe\Documents\Client X\My Model.fbx": access denied)"),
            QStringLiteral(R"(Cannot open "<path>.fbx": access denied)"));
    becomes("a Windows path written with forward slashes",
            QStringLiteral("could not read D:/Work/Secret Project/scene.pss"),
            QStringLiteral("could not read <path>.pss"));
    hides("a Windows path with no quotes keeps nothing of its folders",
          QStringLiteral(R"(Import failed: D:\Clients\Acme Corp\hero figure.duf has no geometry)"),
          {QStringLiteral("Clients"), QStringLiteral("Acme"), QStringLiteral("hero")},
          {QStringLiteral("Import failed"), QStringLiteral("<path>.duf")});
    hides("a folder (no file) is just a path",
          QStringLiteral(R"(The folder E:\Library\People\Private Stuff\ could not be listed)"),
          {QStringLiteral("Library"), QStringLiteral("Private")}, {QStringLiteral("<path>")});
    hides("a network share",
          QStringLiteral(R"(\\fileserver\projects\nda\model.obj could not be read)"),
          {QStringLiteral("fileserver"), QStringLiteral("projects"), QStringLiteral("nda")}, {QStringLiteral("<path>.obj")});
    hides("a home folder on Linux",
          QStringLiteral("cannot open /home/janedoe/models/client/figure.glb for reading"),
          {QStringLiteral("janedoe"), QStringLiteral("models"), QStringLiteral("client"), QStringLiteral("figure")},
          {QStringLiteral("<path>.glb")});
    hides("a home folder on macOS",
          QStringLiteral("cannot open /Users/janedoe/Library/Application Support/x/y.usdz"),
          {QStringLiteral("janedoe"), QStringLiteral("Application Support")}, {QStringLiteral("<path>.usdz")});
    hides("a path that begins with ~",
          QStringLiteral("saved to ~/Documents/poses/secret.pose"),
          {QStringLiteral("Documents"), QStringLiteral("secret")}, {QStringLiteral("<path>.pose")});
    hides("two paths in one message",
          QStringLiteral(R"(copy "C:\Users\janedoe\a\one.png" to "D:\backup\two.png" failed)"),
          {QStringLiteral("janedoe"), QStringLiteral("one"), QStringLiteral("backup"), QStringLiteral("two")},
          {QStringLiteral("copy"), QStringLiteral("failed")});
    hides("a path on each line of a log",
          QStringLiteral("[import] reading C:\\Users\\janedoe\\m\\a.obj\n[import] reading C:\\Users\\janedoe\\m\\b.mtl\n[import] done"),
          {QStringLiteral("janedoe")}, {QStringLiteral("<path>.obj"), QStringLiteral("<path>.mtl"), QStringLiteral("[import] done")});
    becomes("the extension is lower case, whatever the file's was",
            QStringLiteral(R"(D:\x\MODEL.FBX)"), QStringLiteral("<path>.fbx"));

    checktool::section("The application's own files are kept");
    becomes("a shader under the application's folder",
            QStringLiteral("cannot read C:/Program Files/PoseStudio/shaders/mesh.vert.spv"),
            QStringLiteral("cannot read <app>/shaders/mesh.vert.spv"));
    becomes("the same with backslashes and another case",
            QStringLiteral(R"(cannot read c:\program files\posestudio\engines\cycles\PoseStudioCycles.dll)"),
            QStringLiteral(R"(cannot read <app>\engines\cycles\PoseStudioCycles.dll)"));

    checktool::section("Names and addresses");
    becomes("the account's name on its own", QStringLiteral("profile of janedoe could not be loaded"),
            QStringLiteral("profile of <user> could not be loaded"));
    becomes("the account's display name", QStringLiteral("Licensed to Jane Doe."), QStringLiteral("Licensed to <user>."));
    becomes("a longer word that only contains the name is left", QStringLiteral("janedoes are welcome"),
            QStringLiteral("janedoes are welcome"));
    becomes("the computer's name", QStringLiteral("host studio-pc refused the connection"),
            QStringLiteral("host <host> refused the connection"));
    becomes("an e-mail address", QStringLiteral("contact jane.doe+work@example.co.uk for the file"),
            QStringLiteral("contact <email> for the file"));

    checktool::section("What is no path stays as it is");
    const QStringList untouched = {
        QStringLiteral("The file holds no mesh."),
        QStringLiteral("vkCreateSwapchainKHR failed: VK_ERROR_OUT_OF_DEVICE_MEMORY (-2)"),
        QStringLiteral("PoseStudio+0x1a2b3c"),
        QStringLiteral("Qt6Core+0x4d5e6f"),
        QStringLiteral("see https://www.posestudio.io/report for details"),
        QStringLiteral("rendered 3/4 of the picture at 16:9, and/or more"),
        QStringLiteral("[vulkan] NVIDIA GeForce RTX 4090, driver 566.36, 24564 MiB, 4x MSAA"),
        QStringLiteral("took 12.5 ms (1/60 s is 16.7)"),
        QStringLiteral("a <path>.fbx that was scrubbed before"),
    };
    for (const QString& text : untouched) {
        const QString out = scrubbed(text);
        check(out == text, QStringLiteral("unchanged: ") + text, out);
    }
    check(scrubbed(QString()).isEmpty(), "an empty text");

    // With no rules at all (a tool, a test) paths and addresses still go.
    const QString bare = ReportScrub::scrub(QStringLiteral(R"("C:\Users\someone\x.obj", from a@b.org)"), ReportScrub::Rules());
    check(bare == QStringLiteral(R"("<path>.obj", from <email>)"), "with no rules, paths and addresses still go", bare);

    // The rule when in doubt: an unquoted path may take the words after it along (a file's name
    // may hold spaces and dots), never leave a part of itself behind.
    hides("an unquoted path followed by a sentence loses words rather than keep a name",
          QStringLiteral(R"(D:\Jobs\Big Client\final v2.1 model.fbx could not be read. See notes.txt)"),
          {QStringLiteral("Jobs"), QStringLiteral("Client"), QStringLiteral("final"), QStringLiteral("model")}, {QStringLiteral("<path>")});
}

void checkFingerprint() {
    checktool::section("The fingerprint: which reports are one problem");
    using ReportScrub::fingerprint;

    const QString a = fingerprint(QStringLiteral("failure"), QStringLiteral("import.fbx"), QStringLiteral("Mesh 12 of 40 has 0 faces"));
    const QString b = fingerprint(QStringLiteral("failure"), QStringLiteral("import.fbx"), QStringLiteral("Mesh 7 of 113 has 0 faces"));
    check(a.size() == 16 && a == a.toLower() && !a.contains(QChar(u' ')), "sixteen lower-case hex digits", a);
    check(a == b, "the same message with other numbers is the same problem", a + QStringLiteral(" / ") + b);
    check(a == fingerprint(QStringLiteral("failure"), QStringLiteral("Import.FBX"), QStringLiteral("mesh 1 of 2  has 0 faces")),
          "nor do case and spacing make another problem");
    check(a != fingerprint(QStringLiteral("failure"), QStringLiteral("import.obj"), QStringLiteral("Mesh 12 of 40 has 0 faces")),
          "another category is another problem");
    check(a != fingerprint(QStringLiteral("error"), QStringLiteral("import.fbx"), QStringLiteral("Mesh 12 of 40 has 0 faces")),
          "another kind is another problem");
    check(a != fingerprint(QStringLiteral("failure"), QStringLiteral("import.fbx"), QStringLiteral("Mesh 12 of 40 has no normals")),
          "another message is another problem");
    check(fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation at 0x00007FF6A1B2C3D4")) ==
              fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation at 0x0000000000000010")),
          "an address in the message does not make another problem");

    QStringList stack = {QStringLiteral("PoseStudio+0x100"), QStringLiteral("PoseStudio+0x200"), QStringLiteral("PoseStudio+0x300"),
                         QStringLiteral("PoseStudio+0x400"), QStringLiteral("Qt6Core+0x500"),    QStringLiteral("Qt6Core+0x600"),
                         QStringLiteral("Qt6Widgets+0x700"), QStringLiteral("kernel32+0x800")};
    const QString crash = fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation"), stack);
    check(crash != fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation")),
          "a crash is told by its stack");
    QStringList elsewhere = stack;
    elsewhere[0] = QStringLiteral("PoseStudio+0x999");
    check(crash != fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation"), elsewhere),
          "a crash somewhere else is another problem");
    QStringList reachedOtherwise = stack;
    reachedOtherwise[7] = QStringLiteral("ntdll+0x123");
    reachedOtherwise << QStringLiteral("ntdll+0x456");
    check(crash == fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation"), reachedOtherwise),
          "the same crash reached another way is the same problem (the first frames count)");

    // A thrown exception's first frames are the system's: the same on no two Windows builds.
    const QStringList thrown = {QStringLiteral("KERNELBASE.dll+0xc41ca"), QStringLiteral("VCRUNTIME140.dll+0x6ba7"),
                                QStringLiteral("PoseStudio.exe+0x1234"), QStringLiteral("PoseStudio.exe+0x5678")};
    QStringList       otherWindows = thrown;
    otherWindows[0] = QStringLiteral("KERNELBASE.dll+0xbb220");
    otherWindows[1] = QStringLiteral("VCRUNTIME140.dll+0x7001");
    const QString thrownPrint = fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Unhandled C++ exception"), thrown);
    check(thrownPrint == fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Unhandled C++ exception"), otherWindows),
          "the same crash on another build of the system is the same problem (a system library's offset does not count)");
    QStringList otherThrow = thrown;
    otherThrow[2] = QStringLiteral("PoseStudio.exe+0x9999");
    check(thrownPrint != fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Unhandled C++ exception"), otherThrow),
          "an exception thrown from another place of PoseStudio is another problem");
    QStringList otherModule = thrown;
    otherModule[1] = QStringLiteral("ucrtbase.dll+0x6ba7");
    check(thrownPrint != fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Unhandled C++ exception"), otherModule),
          "a crash through another system library is another problem (its name counts)");
    QStringList otherQt = {QStringLiteral("Qt6Core.dll+0x100"), QStringLiteral("PoseStudio.exe+0x1234")};
    QStringList otherQtPlace = {QStringLiteral("Qt6Core.dll+0x200"), QStringLiteral("PoseStudio.exe+0x1234")};
    check(fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation"), otherQt) !=
              fingerprint(QStringLiteral("crash"), QStringLiteral("crash.exception"), QStringLiteral("Access violation"), otherQtPlace),
          "a frame of the Qt PoseStudio ships with counts by its offset");

    check(ReportScrub::normalized(QStringLiteral("  Took 12.5 ms\n at 0xDEADBEEF, 3 times ")) == QStringLiteral("took # ms at #, # times"),
          "a message as it is compared", ReportScrub::normalized(QStringLiteral("  Took 12.5 ms\n at 0xDEADBEEF, 3 times ")));
}

// What the sink was told (PerfLog's sink is a plain function).
struct Told {
    std::string name;
    double      ms = 0.0;
    std::string note;
};
std::vector<Told>& told() {
    static std::vector<Told> list;
    return list;
}
void sink(const char* name, double ms, const char* note) {
    told().push_back({name, ms, note != nullptr ? note : ""});
}

void checkPerfLog() {
    checktool::section("The session's timings");
    PerfLog::start();
    PerfLog::setSink(sink);

    PerfLog::record("check.op", 10.0);
    PerfLog::record("check.op", 30.0);
    PerfLog::record("check.op", 20.0);
    PerfLog::record("check.other", 5.0);
    bool found = false;
    for (const PerfLog::Stat& stat : PerfLog::stats()) {
        if (stat.name == "check.op") {
            found = true;
            check(stat.count == 3 && stat.totalMs == 60.0 && stat.maxMs == 30.0 && stat.lastMs == 20.0,
                  "an operation's count, total, longest and last",
                  std::to_string(stat.count) + " / " + std::to_string(stat.totalMs) + " / " + std::to_string(stat.maxMs) + " / " +
                      std::to_string(stat.lastMs));
        }
    }
    check(found, "a recorded operation is listed");

    const PerfLog::Frames before = PerfLog::frames();
    for (const double ms : {4.0, 8.0, 40.0, 150.0, 1200.0}) {
        PerfLog::frame(ms);
    }
    const PerfLog::Frames after = PerfLog::frames();
    check(after.count - before.count == 5 && after.over33 - before.over33 == 3 && after.over100 - before.over100 == 2 &&
              after.over1000 - before.over1000 == 1 && after.maxMs >= 1200.0,
          "frames counted, and the slow ones by how slow",
          std::to_string(after.count - before.count) + " frames, " + std::to_string(after.over33 - before.over33) + " / " +
              std::to_string(after.over100 - before.over100) + " / " + std::to_string(after.over1000 - before.over1000));

    const char* ops[8] = {};
    check(PerfLog::activeOps(ops, 8) == 0, "nothing is running at first");
    {
        PerfLog::Scope outer("check.outer", 0.0);
        outer.setNote("fbx");
        {
            PerfLog::Scope inner("check.inner", 1.0e9); // never slow enough to be said
            const int      count = PerfLog::activeOps(ops, 8);
            check(count == 2 && std::string(ops[0]) == "check.outer" && std::string(ops[1]) == "check.inner",
                  "what is running now, the innermost last", std::to_string(count));
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        check(PerfLog::activeOps(ops, 8) == 1, "an operation that ended is no longer running");
        outer.finish();
        check(PerfLog::activeOps(ops, 8) == 0, "finish() ends one early");
        check(outer.elapsedMs() >= 10.0, "an operation knows how long it took", std::to_string(outer.elapsedMs()));
    }
    bool saidOuter = false;
    bool saidInner = false;
    for (const Told& one : told()) {
        saidOuter = saidOuter || (one.name == "check.outer" && one.note == "fbx" && one.ms >= 10.0);
        saidInner = saidInner || one.name == "check.inner";
    }
    check(saidOuter, "an operation at or over its threshold is said, with its note, once it ends");
    check(!saidInner, "one under its threshold is not");
    int outerCount = 0;
    for (const PerfLog::Stat& stat : PerfLog::stats()) {
        if (stat.name == "check.outer") {
            outerCount = static_cast<int>(stat.count);
        }
    }
    check(outerCount == 1, "finish() and the end of the scope record it once", std::to_string(outerCount));

    // From several threads at once: nothing lost.
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([]() {
            for (int i = 0; i < 500; ++i) {
                PerfLog::record("check.threads", 1.0);
                PerfLog::Scope scope("check.scoped", 1.0e9);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    std::uint64_t recorded = 0;
    std::uint64_t scoped = 0;
    for (const PerfLog::Stat& stat : PerfLog::stats()) {
        if (stat.name == "check.threads") {
            recorded = stat.count;
        }
        if (stat.name == "check.scoped") {
            scoped = stat.count;
        }
    }
    check(recorded == 2000 && scoped == 2000 && PerfLog::activeOps(ops, 8) == 0, "recorded from four threads at once, none lost",
          std::to_string(recorded) + " / " + std::to_string(scoped));
    PerfLog::setSink(nullptr);
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, "check_errorreport: no arguments"); code >= 0) {
        return code;
    }
    checkPaths();
    checkFingerprint();
    checkPerfLog();
    return checktool::finish();
}
