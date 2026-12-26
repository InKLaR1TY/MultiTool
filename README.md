# MultiTool

**English** | [Русский](README.ru.md)

One Windows 11 tray program instead of a dozen utilities. Select a file or some text, open the menu and pick an action: convert it, fix the keyboard layout, capture the screen, find out what is using a file.

![Circle menu and grid menu for selected text](docs/images/menu-en.png)

- **About 140 functions** in one menu that follows what is selected.
- **Works on your computer.** Files and text are not sent anywhere. The few functions that need the internet are [listed below](#privacy).
- **Light in the background.** The part that stays in memory takes about 2 MB, everything else starts on demand.
- **Yours to set up.** Install only the functions you need, change menus, shortcuts, colours and sizes.
- Interface in English and Russian. It follows the Windows language, or you can choose one in **Settings → General**.

**Contents:** [Installation](#installation) · [Opening the menu](#opening-the-menu) · [Functions](#functions) · [Formats](#formats) · [Automation](#automation) · [Layout while typing](#layout-while-typing) · [Additional engines](#additional-engines) · [Command line](#command-line) · [Files and settings](#files-and-settings) · [Privacy](#privacy) · [Limitations](#limitations) · [Building from source](#building-from-source) · [Licence](#licence)

## Installation

You need Windows 11 x64. Administrator rights are not required.

Download one of the files from [Releases](../../releases):

| File | Contents |
|---|---|
| `MultiTool-<version>-setup.exe` | Every function plus the engines for PDF, archives and rare pictures. No internet needed |
| `MultiTool-<version>-light-setup.exe` | The same without the large engines. They can be downloaded during setup or later |

The installer offers three choices: everything, without engines, or your own selection. In your own selection you can tick a whole group or single functions inside it. Functions you leave out appear neither in the menu nor in search. Add or remove them at any time in **Settings → Modules**.

Video, sound and screen recording need FFmpeg. If it is not on the computer, the installer offers to download it.

**Windows warning.** The installer has no digital signature, so SmartScreen may stop it: choose **More info → Run anyway**. You can check the file first by comparing its checksum with `SHA256SUMS.txt` from the same release:

```powershell
Get-FileHash .\MultiTool-0.5.3-setup.exe -Algorithm SHA256
```

**Update.** Run the installer of a newer version. Settings and files are kept.

**Removal.** Windows **Settings → Apps → Installed apps → MultiTool**. The folder with your files and settings stays unless you tick its removal. Then it goes to the Recycle Bin.

## Opening the menu

| Way | How |
|---|---|
| Keyboard | Press Ctrl twice |
| Mouse | Hold the wheel, drag to a section and release over an action |
| Tray | Click the MultiTool icon |
| Explorer | Right-click a file and choose **Show more options → MultiTool** |
| Command line | `mt --help` |

The menu depends on what is selected: files, a folder, text or nothing. Start typing in the open menu to search. The search field also calculates: try `15% of 240` or `10 km in miles`.

The look of the menu (circle, list or grid) is set separately for each way of opening it. A program can have a menu of its own.

![Menu page in the settings](docs/images/settings-en.png)

Other default shortcuts:

| Shortcut | Action |
|---|---|
| Double Shift | Fix the keyboard layout of the selected text |
| Ctrl+Alt+V | Clipboard history |
| Ctrl+Alt+T | Text from the screen |
| Ctrl+Alt+A | Auto layout on or off |
| Backspace right after an auto layout correction | Get the typed word back |

Any function can be given its own shortcut in the settings.

Windows 11 can also show MultiTool right in the first context menu. Turn on **Settings → Triggers and keys → Right in the Windows 11 menu**. Windows will ask for administrator permission, because a small package without a digital signature is added to the system. The same switch removes it.

## Functions

### Text
- **Layout and case:** wrong keyboard layout, upper and lower case, title and sentence case, inversion, `camelCase`, `snake_case`, `kebab-case`, transliteration, text for a URL.
- **Clean up:** extra spaces, joined lines, typography, pasting without formatting.
- **Lines:** sorting, duplicates, reverse order, numbering, counting, comparing two texts.
- **Extract:** links, email addresses, phone numbers, numbers.
- **Other:** regular expression test, numbers and amounts in words, placeholder text, web search, snippets.

### Files and archives
- **Names and order:** renaming by rules, sorting into folders, folder rules, changing dates.
- **Space:** duplicates, large files, empty folders, disk map, temporary files.
- **Safety:** checksums, comparing files, encryption, splitting and joining.
- **Archives:** pack, extract, protect with a password, test.
- **Small things:** copy the path or name, folder listing, open a terminal.
- **[What is using the file](#a-file-is-in-use-and-cannot-be-deleted):** the programs that hold it, and a way to free it.

### PDF
Merge, split, extract pages, rotate, compress, save pictures, add a watermark and page numbers, set or remove a password, repair, recognise text.

### Pictures
Resize, compress, rotate, crop, watermark, join, remove metadata, recognise text, remove the background.

### Video and sound
- **Video:** compress, trim, mute, change speed, save frames, rotate, join, add subtitles.
- **Sound:** even out loudness, trim, change speed.
- **Speech to text** with subtitles, and **download by link**.

### Screen and clipboard
- **Capture** an area, a window, the full screen or a scrolling page, with drawing on the picture.
- **Record** the screen to MP4 or GIF.
- **Read** text, QR codes and barcodes from the screen.
- **Colour picker, ruler, magnifier** and pictures pinned on top of other windows.
- **Clipboard history** is encrypted, and items can be pasted in sequence. History is off until you turn it on.

### System
- **Windows:** always on top, opacity, arranging, moving to the next display.
- **Computer:** keep awake, shutdown timer, sound device, volume of each program, microphone.
- **Under the hood:** processes, ports in use, startup programs, environment variables, hosts file, computer information, network, saved Wi-Fi password.

### Development
JSON, XML, SQL, encoding and decoding, JWT, UUID, passwords, hashes, Unix time, cron, number bases, colours and contrast, Markdown, a local server for a folder, HTTP requests.

### Helpers
Calculator, units, currency rates, dates and time zones, timer, stopwatch, pomodoro, reminders, notes, QR codes, random choice.

### A file is in use and cannot be deleted

Select one or several files or a folder, open the menu and choose **Tools → What is using the file**. The window lists the programs that hold the files and explains what they are.

- **Close** asks the program to close normally, so it may ask about unsaved work.
- **End** stops it at once. Unsaved data is lost.
- **Free and delete** closes the programs in the way and moves the files to the Recycle Bin. You see beforehand what will be deleted and what will be closed.

Parts of Windows, services and MultiTool itself cannot be ended. System folders cannot be deleted. Close a program that runs as administrator in Task Manager.

## Formats

Select files and choose **Convert**. The menu shows only the formats that suit the selected files. Word, Excel and other programs are not needed.

| Type | Opens | Saves |
|---|---|---|
| Documents | DOC, DOCX, DOCM, DOTX, ODT, RTF, HTML, MD, TXT, PDF | DOCX, ODT, RTF, HTML, MD, TXT, PDF |
| Slides | PPT, PPTX, PPTM, ODP | Document formats and PDF |
| Books | EPUB, FB2 | EPUB, FB2, document formats |
| Tables | XLSX, XLSM, ODS, CSV, TSV, SQLite | XLSX, ODS, CSV, TSV, SQLite, JSON and others |
| Pictures | JPG, PNG, WEBP, GIF, BMP, TIFF, ICO, AVIF, JXL, HEIC, JP2, TGA, DDS, EXR, PSD, SVG, CR2, NEF, ARW, DNG | JPG, PNG, WEBP, GIF, BMP, TIFF, ICO, AVIF, JXL, TGA, PDF |
| Video and sound | MP4, MKV, AVI, MOV, WEBM, MP3, WAV, FLAC, M4A, OGG | The same, GIF and frames |
| Archives | ZIP, 7Z, RAR, TAR, TGZ, TBZ2, TXZ, TZST, ISO | ZIP, 7Z, TAR, TGZ, TBZ2, TXZ, TZST |
| Data | JSON, YAML, XML, TOML, INI | The same and tables |
| Subtitles | SRT, VTT, ASS, SBV | The same |
| 3D models | OBJ, STL, PLY, 3MF, GLB, GLTF | The same |
| Fonts | TTF, OTF, WOFF | TTF, OTF, WOFF |

Not every format turns into every other one: a font in OTF, for example, does not become TTF. Conversion keeps the text and the main formatting, but complex documents may look a little different.

## Automation

- **Chain:** several actions in a row for one file or text, for example make a picture smaller, convert it to WEBP and pack it.
- **Own command:** any program or script with the selected files or text.
- **Event:** an action starts by itself when a file appears in a folder, at a set time, or when a disk is connected.

Your chains and commands appear in the menu, in search and in the shortcut settings. An event starts your own command only after you have seen and approved its command line. If the command changes, it needs approval again.

## Layout while typing

MultiTool can fix a word typed in the wrong layout by itself, for Russian and English. This is off by default: **Settings → Triggers and keys → Text**. It does not work in password fields and in the programs you exclude.

Words are checked against built-in dictionaries. Short words such as “а”, “в” or “не” are fixed together with the next word, because on their own they are easy to confuse with English ones. If a correction is wrong, press Backspace right after it: the text comes back and the word is not touched again until the program restarts.

## Additional engines

These are downloaded separately, only when you press the button, in **Settings → Modules** or on the page of the function:

| Function | What is needed |
|---|---|
| Video, sound, screen recording | FFmpeg |
| Download by link | yt-dlp |
| Text from speech | whisper.cpp and a speech model |
| Remove the background | A picture model |

After that speech and pictures are processed on your computer, without the internet. Every download is checked against a known checksum. Download only what you have the right to.

## Command line

`mt.exe` is in the program folder.

```powershell
mt list
mt convert report.docx --to pdf
mt run text.upper --text "hello"
mt run file.hash photo.jpg --json
mt status
```

| Command | What it does |
|---|---|
| `mt list` | Lists the actions |
| `mt convert <files> --to <format>` | Converts files |
| `mt run <action> [files]` | Runs an action. Text comes from `--text` or `--stdin`, parameters from `--param name=value`, a password from `--password-stdin` |
| `mt settings` | Opens the settings |
| `mt status`, `mt quit` | Shows the state of the tray process or closes it |

## Files and settings

Everything lives in one folder, `%USERPROFILE%\MultiTool`:

| Folder | Contents |
|---|---|
| `Screenshots` | Screen captures |
| `Recordings` | Screen recordings |
| `Data` | Settings, menus, notes, snippets, history |

Choose another folder during setup or in **Settings → General**. The program moves the files itself. Settings can be exported to one file and imported on another computer.

## Privacy

Files are processed on the computer and are not sent anywhere. There are no accounts, statistics or advertising. Keystrokes are not recorded: fixing the layout while typing keeps only the last few words in memory.

Only these functions use the internet:

- currency rates (the Bank of Russia site);
- the public address on the Network page, on a button press;
- HTTP request, to the address you enter;
- searching for the selected text in the browser;
- download by link, from the address you enter;
- engine downloads, after you press the button.

## Limitations

- Windows 11 x64 only.
- Screen recording has no sound.
- The old binary XLS format is not supported. DOC and PPT are read.
- Formulas are not calculated: tables show the values saved in the file.
- Background removal uses a small model and is weaker on low-contrast photos.
- Text recognition uses the languages installed in Windows.

Found a problem? Open an [issue](../../issues) and describe the steps, the version (**Settings → About**) and the Windows version. Do not attach files with personal data.

## Building from source

You need:

- Visual Studio 2022 with **Desktop development with C++** (MSVC x64, Windows 11 SDK, CMake tools);
- Node.js 22.13, 24 or newer.

```powershell
npm ci --prefix studio-ui
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Config Release -Test
```

The program appears in `build/Release/bin`. Without `-Test` the tests are skipped. Some tests open windows and need an ordinary desktop session.

To make the installers:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-engines.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package.ps1
```

The first command downloads the engines into `.engines` and checks their checksums, about 38 MB. The second puts both installers into `build/package`. With `-Light` it makes only the light one and needs no engines.

| Folder | Contents |
|---|---|
| `src` | The program: C++20, Win32, Direct2D |
| `studio-ui` | Settings window: TypeScript, WebView2 |
| `tools-ui` | Tool windows: TypeScript, WebView2 |
| `assets` | Texts in both languages, icons, menus, dictionaries, engine list |
| `tests` | Tests |
| `scripts` | Building, packaging, speed and memory measurement |

## Licence

MultiTool is under the [MIT licence](LICENSE). Third-party components keep their own licences, see [THIRD_PARTY.md](THIRD_PARTY.md).
