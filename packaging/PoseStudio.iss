; SPDX-License-Identifier: AGPL-3.0-only
; Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
; Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
; ==============================================================================
; PoseStudio Open Source Project
; File: packaging/PoseStudio.iss
; Description: Inno Setup script that produces the Windows installer
;              (PoseStudio-<version>-Windows-Setup.exe).
;
; This script is normally compiled by the release workflow
; (.github/workflows/release.yml), which passes the defines below on the
; ISCC command line. It can also be compiled locally — see docs/RELEASING.md.
;
; Requires Inno Setup 6.3+ (for the x64compatible architecture identifier).
; ==============================================================================

; ---- Build-time parameters (overridable via ISCC /D switches) ----------------
; AppVersion : the human version, e.g. 0.3.9 (from the git tag in CI)
; AppDir     : the fully-deployed application folder (exe + Qt DLLs + shaders + the built-in
;              asset library, "Built-In", with its stock content: the workflow
;              copies the source tree's resources\assets there)
; OutDir     : where the compiled Setup.exe is written
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppDir
  #define AppDir "..\dist\app"
#endif
#ifndef OutDir
  #define OutDir "..\dist\out"
#endif

[Setup]
; Fixed GUID identifying PoseStudio to Windows' installed-programs machinery.
; NEVER change this — it is how upgrades find and replace an existing install.
AppId={{48F1B66A-96FA-4C59-9603-E4C71AB121B4}
AppName=PoseStudio
AppVersion={#AppVersion}
AppVerName=PoseStudio {#AppVersion}
AppPublisher=The PoseStudio Open-Source Project
AppPublisherURL=https://posestudio.org/
AppSupportURL=https://github.com/PoseStudio/PoseStudio/discussions
AppUpdatesURL=https://github.com/PoseStudio/PoseStudio/releases

; Per-user install: no administrator prompt, lands in the user's own Programs
; folder ({localappdata}\Programs\PoseStudio). This is the friendliest mode for
; testers — double-click, next, next, done — and sidesteps UAC entirely.
PrivilegesRequired=lowest
DefaultDirName={autopf}\PoseStudio
DisableProgramGroupPage=yes
DefaultGroupName=PoseStudio

; 64-bit only (the app ships 64-bit Qt + Vulkan binaries).
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

OutputDir={#OutDir}
OutputBaseFilename=PoseStudio-{#AppVersion}-Windows-Setup
SetupIconFile=..\resources\icon.ico
UninstallDisplayIcon={app}\PoseStudio.exe
UninstallDisplayName=PoseStudio

LicenseFile=..\LICENSE
WizardStyle=modern
; The app binaries and the HDR panoramas are large: the strongest compression, solid.
; (The stock materials' texture maps are JPEG and PNG and do not shrink: the installer is
; about as large as the stock content, some hundreds of megabytes.)
Compression=lzma2/max
SolidCompression=yes
; One language (English, below): nothing to ask.
ShowLanguageDialog=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; The built-in asset library was a folder "Maquettes" up to 0.4.4 and is "Built-In"
; since (with the base figures in its Reflex folder, after PoseStudio's base character).
; An upgrade only ever adds and replaces files, so without this the old folder would
; stay beside the new one, registered nowhere.
; Only the five files PoseStudio itself put there are removed, and the folder only if
; that leaves it empty: anything a user placed in it is theirs and stays.
Type: files; Name: "{app}\Maquettes\About Maquettes.txt"
Type: files; Name: "{app}\Maquettes\Maquette 1F.png"
Type: files; Name: "{app}\Maquettes\Maquette 1F.psj"
Type: files; Name: "{app}\Maquettes\Maquette 1M.png"
Type: files; Name: "{app}\Maquettes\Maquette 1M.psj"
Type: dirifempty; Name: "{app}\Maquettes"
; THE FOLDERS THAT ARE THE APPLICATION'S ALONE are emptied before the new files go in: the
; compiled shaders, the render engine (engines\cycles: its libraries and GPU kernels change
; with every Cycles release), the AI Enhance helper (engines\enhance: the helper and the models'
; descriptions — never the models, which are downloaded into the user's AI models folder) and
; the Qt plugin folders windeployqt makes. An upgrade only adds and
; replaces, so a file the new version no longer has would otherwise stay — a shader dropped
; from the build (harmless), and, when the Qt version moves, a plugin the new Qt renamed or
; dropped, which the new Qt would find beside its own and LOAD. Nothing a user keeps can be
; in these folders (the stock content is not among them: see above, and [Files] below); they
; are written again, whole, by this very installation.
; When windeployqt begins to make another plugin folder, add it here.
Type: filesandordirs; Name: "{app}\shaders"
Type: filesandordirs; Name: "{app}\engines"
Type: filesandordirs; Name: "{app}\generic"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\sqldrivers"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\tls"
; Up to 0.6.0 windeployqt put the Direct3D shader compiler beside the exe; Qt 6.12's leaves
; it to Windows (System32 has it), and a copy left in the application's folder would be the
; one loaded, beside a Qt that no longer ships it.
Type: files; Name: "{app}\D3Dcompiler_47.dll"

[Files]
; The fully-deployed application: PoseStudio.exe, Qt runtime + plugins, the
; compiled SPIR-V shaders, the Cycles render engine ({app}\engines\cycles), the AI
; Enhance helper ({app}\engines\enhance), and the built-in asset library ({app}\Built-In).
;
; THE STOCK CONTENT IS PART OF IT: the base figures ({app}\Built-In\Reflex), the
; stock materials (...\Materials) and the stock lighting environments (...\HDRIs) are
; installed WITH the application, in its
; own folder — so an update replaces them, an uninstall removes them, and nothing is
; written into the user's Documents (which Windows may be syncing to the cloud). The
; application lists them beside the user's own: src/core/builtinlibrary.h.
;
; Up to 0.4.4 the stock panoramas were copied into "{userdocs}\My PoseStudio Library\hdri"
; instead. Those copies are the user's now and are left exactly where they are: this
; installer neither updates nor removes them, and the application shows a panorama that
; is in both places once.
Source: "{#AppDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\PoseStudio"; Filename: "{app}\PoseStudio.exe"
Name: "{autodesktop}\PoseStudio"; Filename: "{app}\PoseStudio.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\PoseStudio.exe"; Description: "{cm:LaunchProgram,PoseStudio}"; Flags: nowait postinstall skipifsilent
