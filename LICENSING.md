# Licensing PoseStudio

PoseStudio is free and open-source software. This page explains what its license lets you do,
what the license asks of you in return, and how to get a commercial license when the
open-source terms don't fit your plans.

This page is a summary. The license texts are what count: [LICENSE](LICENSE) and
[LICENSE-ADDITIONAL-TERMS.txt](LICENSE-ADDITIONAL-TERMS.txt).

## The open-source license

PoseStudio is licensed under the **GNU Affero General Public License, version 3** (AGPL v3).
Its copyright holders add five terms under section 7 of that license, plus a permission for
NVIDIA's render software. Both are in [LICENSE-ADDITIONAL-TERMS.txt](LICENSE-ADDITIONAL-TERMS.txt).

Versions up to and including 0.4.4 were released under the GNU General Public License,
version 3, and remain available under that license.

## What you can do

- **Use PoseStudio for anything**, commercial work included. Pose, light and render, then sell
  the images, animations and poses you make. The license covers PoseStudio itself, not your
  scenes, renders or content.
- **Study and change the source code.**
- **Share copies**, modified or not, as long as you meet the conditions below.

## What the license asks in return

These conditions apply if you distribute PoseStudio or any program that contains part of it.
They also apply if you let people use a modified version over a network.

- **Publish the source.** Release the complete source code of the whole program under the AGPL
  v3, including your own changes and additions.
- **Keep the attribution.** Keep the copyright and license notices. Keep the line *"PoseStudio by
  Ion Hatzithomas and the PoseStudio contributors - https://posestudio.org"* in the legal notices
  the program displays (Help → License in PoseStudio).
- **Use a name of your own.** Mark a modified version as different from PoseStudio, and don't
  present it as PoseStudio or as endorsed by its authors.
- **Respect the trademarks.** Use the PoseStudio name and logo only as the
  [trademark policy](TRADEMARKS.md) allows.
- **Don't use our names to promote your version.** Don't use the names of PoseStudio's authors
  to advertise a product or service without their permission. The required attribution, and
  saying truthfully that your version is based on PoseStudio, are fine.
- **Stand behind your own promises.** If you give your customers a warranty, support or an
  indemnity for PoseStudio or your version of it, you must cover PoseStudio's authors for any
  liability those promises create for them.

## Content: the base figures and the stock library

PoseStudio's software and its content are licensed separately. The AGPL covers the software.
It does not cover the content described here.

- **The base figures.** PoseStudio's own characters, in the *Built-In* library, are licensed
  under the [PoseStudio Content License](CONTENT-LICENSE.md). You may use them in your renders,
  animations and other pictures, and use what you make for any purpose. You may also make your
  own poses, morphs, clothing and textures for them, and share or sell those. You may not
  redistribute, sell or bundle the figures themselves, except as part of PoseStudio itself;
  a modified or renamed version of PoseStudio may not include them. Using them in a game, an
  app, an avatar or an online service, or training an AI model on their files, needs
  permission. The content license is not an open-source license. PoseStudio works without the
  base figures, and its source code is complete without them.
- **The stock materials.** PoseStudio's own material files (`.psm`), and the icons it rendered
  for them, are dedicated to the public domain under CC0: share, change and sell them and the
  materials you make from them. Their textures come from Poly Haven and their values from the
  Physically Based database, both CC0. The Physically Based materials' icons are that
  database's own renders, under CC BY 4.0.
- **The lighting environments and backdrop pictures.** These come from Poly Haven and Wikimedia
  Commons, under CC0.
- Each source's folder holds its license as `license.txt`, and `licenses/NOTICES.txt` in the
  package lists them all.
- **Your own content.** The figures, scenes, poses, materials and renders you make are yours.
  Neither license claims them.

## Commercial licenses

If the AGPL's conditions don't work for you, a commercial license lets you use PoseStudio's
code without them. You need one if you want to:

- build PoseStudio, or part of it, into a product whose source you don't publish. That covers a
  closed application, a plugin or an engine, and parts such as the posing and IK system, the
  importers or the render engine bridge;
- offer a modified PoseStudio, or software built from its code, as an online service without
  publishing the source;
- distribute PoseStudio under terms the AGPL doesn't allow;
- use the base figures in ways the content license doesn't allow, such as in a game or bundled
  with your own product;
- get terms the open-source license doesn't include, such as a warranty or support.

Commercial licenses are granted by PoseStudio's maintainer, Ion Hatzithomas, or an organization
he forms to steward the project. To ask, email **community@posestudio.org** and say what you
plan to build. Terms are agreed case by case.

A commercial license covers PoseStudio's own code. The third-party components it builds on
stay under their own licenses (see [ATTRIBUTIONS.md](ATTRIBUTIONS.md)). For example, Qt remains
under the LGPL v3 unless you license Qt commercially from The Qt Company, and NVIDIA's software
remains under NVIDIA's terms.

## Contributions

Contributors sign the [PoseStudio Contributor License Agreement](.github/CONTRIBUTING.md#contributor-license-agreement-cla)
([its text](.github/CLA.md)). A company whose employees contribute signs the
[Corporate CLA](.github/CORPORATE-CLA.md). Contributors keep the copyright to their work. The
agreement gives the project the right to offer that work under the open-source license, the
content license and commercial licenses. The income from commercial licenses helps fund
PoseStudio's development.
