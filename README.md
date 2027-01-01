# PasteOrbit

[简体中文](README.zh-CN.md)

<img width="358" alt="PasteOrbit clipboard history" src=".github/screenshots/history-en.png" />

PasteOrbit is a Qt Widgets desktop clipboard history manager with a Windows release and initial macOS support.

## Features

- Stores text, rich text, images, and file records.
- Displays clipboard history near the active input position.
- Filters history by content type, custom group, or source application and supports full-text search.
- Type and group filters wrap onto additional rows, with the All filter at the start.
- The source application menu lists apps in two columns.
- Displays format labels for plain text, Markdown, HTML, and RTF records.
- Opens detected web links in a browser and paths in the file manager.
- Supports pasting as original content, plain text, or files.
- Supports previews for text, images, and file records.
- Edit text in the preview, then choose **Done** to save or **Cancel** to discard changes.
- Preview tables in history cards and the preview window, and export detected tables as CSV or TSV.
- To keep history in its original order, turn off **Settings → General → Move items to the top after pasting**. This option is on by default.
- Supports pinning, deleting, and clearing unpinned records from the current list.
- Supports number-key quick paste for records in the current list.
- Supports saving text and image records as files.
- Supports excluding clipboard records from specified applications.
- The tray menu pauses clipboard monitoring for 10 minutes, shows the paused state, and lets users resume early.
- Supports encrypted local backup and restore.
- Supports optional LAN & iOS sync via a mobile web page (QR scan) and iOS Shortcuts API.
- Supports checking for updates, downloading installers, and upgrading in place.
- Supports Chinese and English interfaces, plus light and dark themes.
- Uses a compact layout by default and supports configurable shortcuts, retention days, and history limits.

Default shortcuts for a selected history item: `Enter` pastes, `Shift+Enter` pastes as plain text, `Space` toggles the preview, and `Ctrl+O` opens a detected target or a list of targets.

On Windows, the default panel shortcut is `Ctrl+Shift+V`. Use `Alt+C` to copy selected content into a queue and `Alt+V` to paste in first-in, first-out order; the queue ends after the final paste is sent successfully. Ordinary copies do not join the queue.
Custom shortcut settings are preserved; resolve occupied shortcuts on the shortcut settings page after upgrading.

## Editing history

Select a record, press **Space** to preview it, then choose **Edit**. **Done** saves changes to the original record and returns to the preview without pasting. Choose **Paste** when ready. Closing the preview or switching records discards unsaved changes.

- **Markdown** opens as source and renders again after saving.
- **Standalone HTML tables** use tabs between cells and new lines between rows. Keep the column count consistent so the preview can render the table again.
- **HTML and RTF** edits are saved as plain text. Formatting and embedded images are lost. Choose **Cancel** to keep the original record.

## LAN & iOS Sync

Enable **Settings → Privacy → LAN & iOS Sync** to run a lightweight local HTTP server (default port `48764`, private LAN IPv4 only, authenticated with a random 64-char token; off by default).

### Web page (recommended, zero setup)

1. Connect your iPhone to the same Wi-Fi network and scan the **Web QR** code with the iPhone Camera to open the page in Safari.
2. Tap the **Share** button at the bottom of Safari, then choose **Add to Home Screen** for one-tap access. Multiple PCs (such as work and home) can each be saved as separate home-screen icons.
3. **PC → iPhone**: Copy normally on the PC; the web page silently refreshes every 3 seconds and supports search, **Load more** pagination, copying text, viewing/downloading full-resolution images (long-press an image on iOS to copy or save to Photos), and downloading files.
4. **iPhone → PC**: Paste text (auto-submitted) or pick photos/files at the top of the page to add them directly to the PC's current clipboard and history.

If Windows Defender Firewall blocks access from your phone, allow `PasteOrbit.exe` on Private networks in Windows Security, or allow inbound TCP port `48764` for the Private profile in an elevated PowerShell.

### iOS Shortcuts (optional)

Useful for triggering sync from the iOS Share Sheet, Home Screen, Control Center, or Back Tap, with automatic Wi-Fi-based switching across multiple PCs:

1. **Sign the templates on a Mac**: Copy `Scripts/ios-shortcuts/` (containing `PasteOrbitPair.plist`, `发到贴环.plist`, `从贴环拉取.plist`, and `SignOnMac.command`) to a Mac and run `SignOnMac.command` (or `zsh SignOnMac.command` in Terminal) to generate the 3 signed `.shortcut` files under `signed/`.
2. **Import to iPhone**: AirDrop the 3 `.shortcut` files from `signed/` to your iPhone. When multiple files are AirDropped together, iOS saves them to the **Files** app under **Downloads**—open each file there and tap **Add Shortcut** (keep `PasteOrbitPair` named exactly `PasteOrbitPair`).
3. **Pair each PC**: Switch to **Shortcuts QR** in **Settings → Privacy → LAN & iOS Sync**, scan it with the iPhone Camera, and run `PasteOrbitPair`. It saves the current Wi-Fi SSID mapping to `Shortcuts/PasteOrbit.json` in iCloud Drive. Scan once on each PC (e.g., work and home) to switch targets automatically by Wi-Fi.
4. **Daily use**:
   - **Send photos, PDFs, or files to PC**: Use the iOS Share Sheet (from Photos, Files, or "Open in Another App") and pick **发到贴环**.
   - **Send text or links to PC**: Copy the text first, then run **发到贴环** (from Home Screen, Control Center, or **Settings → Accessibility → Touch → Back Tap**).
   - **Pull from PC**: Run **从贴环拉取** to copy the PC's latest clipboard entry onto the iPhone clipboard.

> Without a Mac for signing, use the Web page above, or click **Copy Shortcuts config** in Settings to get `sendUrl`, `latestUrl`, and `token` and create the actions manually (`Get Contents of URL` with `Authorization: Bearer <token>`, `POST` with Request Body set to File for sending, or `GET` followed by `Copy to Clipboard` for pulling).

### Multi-PC auto-sync (Windows ↔ macOS)

Computers running PasteOrbit on the same LAN automatically sync clipboard changes once paired:

1. Enable **LAN & iOS Sync** in **Settings → Privacy** on both computers.
2. On Computer A, click **Copy PC pair code** and send the code to Computer B.
3. On Computer B, click **Pair a PC** (auto-filled when the code is on the clipboard) and confirm. Both computers store each other under **Paired computers** and can be removed at any time.
4. **LAN auto-discovery & background push**: While enabled, PasteOrbit broadcasts its device ID and port over UDP `48765` (without tokens or clipboard data) so paired computers automatically refresh endpoints after IP changes. Local text, images, and single files (≤ 20 MB) are pushed asynchronously to online paired computers and labeled `<Host> (LAN)` without sync loops.
5. Received files are stored in the cache directory; click **Open received folder** in Settings to browse or clean them up (deleting history records does not delete received files).

## System Requirements

- Windows 10 version 1809 or later.
- x64 processor and operating system.
- No .NET or Windows App Runtime installation is required for the release package.

## Build from source

- Visual Studio 2026 requires Desktop development with C++ and CMake tools; Qt 6.11.1 MSVC x64 (including Qt Svg) resides in `C:\Qt`. First configuration fetches a pinned Qlementine 1.5 development revision.
- Open the repository folder in Visual Studio, select `windows-msvc` and the `PasteOrbitNative` startup target, then press F5.
- Configure with `cmake --preset windows-msvc`; build with `cmake --build --preset windows-debug` or `windows-release`.
- After configuration, `build\windows-msvc\PasteOrbitNative.slnx` can also be opened directly with Debug/Release and x64 selected.
- The executable and Qt dependencies reside in `build\windows-msvc\bin\Debug` or `bin\Release`.
- `Scripts\Publish.ps1` deploys runtime dependencies to the Release output directory and writes the ZIP to `dist`.
- Inno Setup 6 builds the installer from `Scripts\Installer.iss` and writes it to `dist`.
- Both local publishing and Windows CI build with MSVC and official Qt 6.11.1, reusing the Release output in `build/windows-msvc`.

Sources in `src` are grouped into `app` (startup, settings, localization), `data` (history storage and model), `services` (backup and updates), `ui` (windows and cards), `platform` (data protection, global hotkeys, and paste target interaction), and `resources` (icons, resource manifest, and localized strings).
Platform implementations reside in `src/platform/windows` and `src/platform/macos`.
`build/windows-msvc` contains the CMake-generated Visual Studio solution, project files, and build output; these files are not source files and are not committed.

## Building and using on macOS

PasteOrbit targets macOS 13 or later. Compatibility on physical Macs still needs verification.

### Installation and first launch

1. Download the DMG from [Releases](https://github.com/ShrlAlgo/PasteOrbit/releases). Choose **arm64** for Apple Silicon or **x86_64** for Intel.
2. Open the DMG and drag PasteOrbit on the left to Applications on the right. Once copying finishes, eject the disk image and open PasteOrbit from Applications.
3. The app is ad-hoc signed and has not been notarized by Apple. If macOS cannot verify the developer, first confirm that you trust the source and the download is intact. Then follow [Apple's instructions](https://support.apple.com/en-us/102445) to select **System Settings → Privacy & Security → Open Anyway**.

Automatic pasting requires separate permission under **System Settings → Privacy & Security → Accessibility**. Without it, you can still paste manually with **⌘V**.

### Build from source

Install Xcode Command Line Tools, CMake, Ninja, and Qt 6.11.1 with Qt Svg on a Mac, then run:

```sh
cmake --preset macos -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.1/macos"
cmake --build --preset macos-release
ctest --test-dir build/macos --output-on-failure
open build/macos/bin/Release/PasteOrbit.app
```

Set `CMAKE_PREFIX_PATH` to the actual Qt installation directory.
The build targets the current Apple Silicon or Intel architecture; Windows Qt and MSVC cannot build the Mac application.
The self-check covers key encryption, tamper rejection, encrypted history, and backup restore in a temporary directory inside the build output.

The default panel shortcut is Control+Shift+P; sequential copy and paste use Control+Shift+C and Control+Shift+V.
Control+Return opens the selected record's menu; Return pastes, Shift+Return pastes plain text, Space previews, Command+D toggles favorites, Command+Shift+S pastes as a file, and Command+O opens a detected target.
Shortcut settings display native Mac symbols: ⌃ Control, ⌥ Option, ⇧ Shift, and ⌘ Command.
The first upgrade migrates matching legacy defaults when the new combination is available; custom bindings are preserved.
The macOS panel activates normally and omits Win+V interception and administrator settings.
Clipboard source attribution uses the foreground application and may be inaccurate for background clipboard writers.
Login startup uses a per-user LaunchAgent and takes effect at the next login.
Updates download the matching Mac DMG, verify the app, replace the installed bundle, and restart PasteOrbit.
Automatic replacement requires a writable installation outside the mounted DMG; failures preserve the previous app.

Run `macdeployqt build/macos/bin/Release/PasteOrbit.app -always-overwrite -codesign=-` before distribution to bundle Qt libraries.
The macOS workflow builds separate Apple Silicon and Intel DMGs on manual runs and version tags and attaches them to the matching Release.

## GitHub Actions

- The build workflow runs only when started manually from GitHub Actions.
- Pushing a `v<major>.<minor>.<patch>` tag builds the installer and ZIP and generates release notes from commits between the current and previous tags.

## Data and Privacy

- Clipboard history and application settings remain on the local device.
- File records store file or folder paths without copying the original files.
- Applications can be excluded from clipboard monitoring.
- Windows protects content and backup keys with DPAPI; macOS stores AES/HMAC keys in the system Keychain.
- Backups depend on the system user key and cannot be transferred directly between Windows and macOS.
- Text format labels are stored with each record; existing records receive labels when first displayed.
- Supported older history databases are upgraded at startup; older backups are upgraded during restore.
- Older application versions cannot open the upgraded database directly; retain a backup made before upgrading when planning a downgrade.

## License

PasteOrbit is licensed under the [Apache License 2.0](LICENSE.txt).
Third-party dependencies retain their respective licenses.
