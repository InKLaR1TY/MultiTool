# Third-party components

**English** | [Русский](THIRD_PARTY.ru.md)

MultiTool itself is under the [MIT licence](LICENSE). The components below keep their own licences.

## Part of the program

| Component | Version | Licence |
|---|---|---|
| [Microsoft WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/) | 1.0.4443.33 | BSD-style |
| [Russian dictionary ru_RU](https://github.com/LibreOffice/dictionaries) | LibreOffice | BSD-style, © Alexander I. Lebedev |
| [English dictionary en_US](https://github.com/LibreOffice/dictionaries) | LibreOffice | SCOWL, BSD-style |

The licence texts are in [assets/notices](assets/notices) and in the same folder of the installed program. The layout dictionary is a file built from the two word lists with `scripts/layout-words.py`.

## Included in the full installer

| Component | Version | Licence |
|---|---|---|
| [PDFium](https://github.com/bblanchon/pdfium-binaries) | chromium/8230 | BSD-style |
| [qpdf](https://github.com/qpdf/qpdf) | 12.4.4 | Apache-2.0 |
| [ImageMagick](https://github.com/ImageMagick/ImageMagick) | 7.1.2-38 | ImageMagick |
| [resvg](https://github.com/linebender/resvg) | 0.51.0 | Apache-2.0 / MIT |
| [7-Zip Extra](https://github.com/ip7z/7zip) | 26.06 | LGPL-2.1-or-later, BSD |

These are unmodified official builds without the parts MultiTool does not use. They are separate programs and libraries in the `engines` folder, started or loaded when needed, and can be replaced with your own builds. Their licence files are next to them or in `assets/notices`. The source code is available at the links.

## Downloaded on request

| Component | Version | Licence |
|---|---|---|
| [FFmpeg (BtbN)](https://github.com/BtbN/FFmpeg-Builds) | n9.1-7 | LGPL-3.0 |
| [yt-dlp](https://github.com/yt-dlp/yt-dlp) | 2026.12.12 | GPL-3.0-or-later |
| [whisper.cpp](https://github.com/ggml-org/whisper.cpp) | b5907 | MIT |
| [Whisper models](https://huggingface.co/ggerganov/whisper.cpp) | 5359861c | MIT |
| [U2-Net small](https://github.com/danielgatis/rembg) | rembg v0.0.0 | Apache-2.0 |

They are not in the installers. MultiTool downloads them from the official pages after you press the button. The exact addresses and checksums are in [assets/engines.json](assets/engines.json).

## Used only for building

TypeScript (Apache-2.0), Vite (MIT), Vitest (MIT) and their dependencies.

All product names belong to their owners. MultiTool is an independent project and is not affiliated with them.
