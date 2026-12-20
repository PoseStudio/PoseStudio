=====================================================================
 PoseStudio - Portable Edition
=====================================================================

Thanks for trying PoseStudio! This is the portable (no-install)
version. If you'd rather have a normal installer with a Start Menu
entry, grab PoseStudio-<version>-Windows-Setup.exe instead from:

    https://github.com/PoseStudio/PoseStudio/releases/latest


HOW TO RUN
----------
1. Put this PoseStudio folder anywhere you like
   (e.g. C:\Apps\PoseStudio or a USB drive).

2. Double-click PoseStudio.exe

   If Windows shows a blue "Windows protected your PC" screen,
   click "More info", then "Run anyway". The warning appears because
   we're a new open-source project without a paid code-signing
   certificate - the app is built in public by GitHub Actions
   directly from our source code:
   https://github.com/PoseStudio/PoseStudio


STOCK CONTENT: NOTHING TO SET UP
--------------------------------
The "Built-In" folder next to this file is PoseStudio's
built-in library: free (CC0) HDR lighting environments (its HDRIs
folder) and materials (Materials) from polyhaven.com, a set of
physically based materials, and the base figures (Reflex). PoseStudio
reads it where it is - the Environment tab's HDRI picker and the
Materials Library tab list it as soon as you start the application.

Leave that folder as it is: a newer version of PoseStudio replaces
it. Your own content goes into "My PoseStudio Library" in your
Documents folder, which PoseStudio creates the first time it runs
(panoramas into its "HDRIs" folder, materials into "Materials").


SYSTEM REQUIREMENTS
-------------------
- 64-bit Windows 10 or 11
- A Vulkan-capable GPU (virtually any graphics card from 2016 onward)
  with reasonably current drivers. If the 3D viewport shows an error
  message instead of a grid, update your graphics drivers.


FEEDBACK
--------
This build exists so you can try PoseStudio and tell us what is
confusing, broken, or missing:

- Usability feedback / bugs:
  https://github.com/PoseStudio/PoseStudio/issues
- Discussions:
  https://github.com/PoseStudio/PoseStudio/discussions
- Discord:
  https://discord.gg/SaKvt9aYCM

Full installation guide and troubleshooting:
  https://github.com/PoseStudio/PoseStudio/blob/main/docs/INSTALL.md

PoseStudio is free, open-source software under the GNU AGPL v3 with
the additional permission and terms in LICENSE-ADDITIONAL-TERMS.txt -
the license is LICENSE.txt next to this file. "PoseStudio" and its
logo are trademarks of PoseFoundation LLC. The base figures in the
Built-In\Reflex folder are under the PoseStudio Content License
(CONTENT-LICENSE.md), not the AGPL. It is built on the Qt framework
(LGPL v3) and a few other open-source components; their licenses and
notices are in the licenses\ folder (start with licenses\NOTICES.txt).
  https://github.com/PoseStudio/PoseStudio
=====================================================================
