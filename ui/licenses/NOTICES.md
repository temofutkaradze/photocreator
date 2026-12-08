# Licenses and sources

PhotoCreator (News Post Studio desktop editor): Copyright (C) 2026 temofutkaradze, AGPL-3.0-or-later.
The interface comes from https://github.com/temofutkaradze/news-post-system . Complete source for this
app: https://github.com/temofutkaradze/photocreator . See `AGPL-3.0.md` for license and warranty terms.

## Shipped with the app

- ONNX Runtime 1.22.0, Copyright (c) Microsoft Corporation, MIT: https://github.com/microsoft/onnxruntime .
  Its license and third-party notices are copied next to the program.
- Microsoft Edge WebView2 loader, Microsoft Corporation, under the WebView2 SDK license:
  https://www.nuget.org/packages/Microsoft.Web.WebView2 .

## Downloaded on first use, not shipped

- ISNet model files `isnet_quint8` (Compact) and `isnet_fp16` (Detailed) from the publisher's npm package
  `@imgly/background-removal-data@1.4.5`, IMG.LY GmbH, GNU AGPL v3:
  https://www.npmjs.com/package/@imgly/background-removal-data/v/1.4.5 .
  The publisher's notices (`IMG-LY-ThirdPartyLicenses.json`, from the website editor's 1.5.5 version)
  identify ISNet as MIT and link to https://github.com/xuebinqin/DIS . These are publisher declarations.
- The image preparation steps follow `@imgly/background-removal@1.5.5` (AGPL-3.0), re-implemented in C++
  in `src/image_ops.cpp`.

Imported masks and photographs are user data. The license does not grant rights to photographs, club
crests, trademarks or other third-party content.
