# Сторонние компоненты

[English](THIRD_PARTY.md) | **Русский**

Сам MultiTool распространяется по [лицензии MIT](LICENSE). У компонентов ниже свои лицензии.

## Входят в программу

| Компонент | Версия | Лицензия |
|---|---|---|
| [Microsoft WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/) | 1.0.4443.33 | типа BSD |
| [Русский словарь ru_RU](https://github.com/LibreOffice/dictionaries) | LibreOffice | типа BSD, © А. И. Лебедев |
| [Английский словарь en_US](https://github.com/LibreOffice/dictionaries) | LibreOffice | SCOWL, типа BSD |

Тексты лицензий лежат в [assets/notices](assets/notices) и в такой же папке установленной программы. Словарь раскладки собран из этих двух списков слов скриптом `scripts/layout-words.py`.

## Входят в полный установщик

| Компонент | Версия | Лицензия |
|---|---|---|
| [PDFium](https://github.com/bblanchon/pdfium-binaries) | chromium/8230 | типа BSD |
| [qpdf](https://github.com/qpdf/qpdf) | 12.4.4 | Apache-2.0 |
| [ImageMagick](https://github.com/ImageMagick/ImageMagick) | 7.1.2-38 | ImageMagick |
| [resvg](https://github.com/linebender/resvg) | 0.51.0 | Apache-2.0 / MIT |
| [7-Zip Extra](https://github.com/ip7z/7zip) | 26.06 | LGPL-2.1 или новее, BSD |

Это официальные сборки без изменений, из них убраны только части, которые MultiTool не использует. Это отдельные программы и библиотеки в папке `engines`: они запускаются или загружаются по необходимости, и их можно заменить своими сборками. Файлы лицензий лежат рядом с ними или в `assets/notices`. Исходный код доступен по ссылкам.

## Скачиваются по запросу

| Компонент | Версия | Лицензия |
|---|---|---|
| [FFmpeg (BtbN)](https://github.com/BtbN/FFmpeg-Builds) | n9.1-7 | LGPL-3.0 |
| [yt-dlp](https://github.com/yt-dlp/yt-dlp) | 2026.12.12 | GPL-3.0 или новее |
| [whisper.cpp](https://github.com/ggml-org/whisper.cpp) | b5907 | MIT |
| [Модели Whisper](https://huggingface.co/ggerganov/whisper.cpp) | 5359861c | MIT |
| [U2-Net small](https://github.com/danielgatis/rembg) | rembg v0.0.0 | Apache-2.0 |

В установщиках их нет. MultiTool скачивает их с официальных страниц после вашего нажатия. Точные адреса и контрольные суммы записаны в [assets/engines.json](assets/engines.json).

## Нужны только для сборки

TypeScript (Apache-2.0), Vite (MIT), Vitest (MIT) и их зависимости.

Названия продуктов принадлежат их владельцам. MultiTool не связан с ними.
