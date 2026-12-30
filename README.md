<div align="center">

# DevRelay

**Start work in one click.**

A lightweight, native Windows workspace launcher for developers.

Pick a project. Open your editor, terminal, and development server together — in the right folder.

[Download](https://github.com/tanmaydev56/DevRelay/releases) · [Getting started](#getting-started) · [Keyboard shortcuts](#keyboard-shortcuts) · [Privacy](#privacy) · [Build from source](#build-from-source)

<img src="docs/color.png" alt="DevRelay's light glass interface with a project, launch options, Git branch and local servers" width="860">

</div>

DevRelay keeps your development setup one shortcut away. Built with [Blood](https://github.com/anomalyco/blood) and native C++, it uses Direct2D rather than Electron or a bundled browser. The Windows x64 executable is approximately 0.6 MB, with no account or telemetry.

## Features

- **One-click workspaces** — open your editor, terminal, File Explorer, and an optional start command such as `npm run dev`, in any combination.
- **Adaptive glass** — a translucent panel that responds to the colours behind it and switches between light and dark appearances.
- **Fast project search** — find saved workspaces by their name or path.
- **Project context** — see the selected repository's Git branch and changes, and inspect local listening servers.
- **Keyboard-first navigation** — summon DevRelay from anywhere, search, select, and launch without reaching for the mouse.
- **Ready when you are** — optionally start with Windows, open projects from a terminal with `devrelay`, or right-click a folder.
- **Accessible controls** — Windows UI Automation exposes controls to screen readers.
- **Local-first** — project configurations stay on your PC.

| Dark appearance | First-run experience |
| :---: | :---: |
| <img src="docs/dark.png" alt="DevRelay over a dark code editor" width="420"> | <img src="docs/welcome.png" alt="DevRelay welcome screen showing how to add and launch a project" width="420"> |

## Getting started

### Install

1. Download the Windows x64 ZIP from the [Releases page](https://github.com/tanmaydev56/DevRelay/releases).
2. Extract it to a folder of your choice.
3. Run `DevRelay.exe`. Keep `vcruntime140.dll` beside the executable.

No Electron installation or separate Blood compiler is required to run the packaged application. The executable is currently unsigned, so Windows SmartScreen may show a warning. Only run a copy you trust.

### Launch a workspace

1. Choose your project's folder, or drag and drop it into DevRelay.
2. Choose which tools should open: your code editor, terminal, and/or File Explorer.
3. Optionally add a start command, for example `npm run dev`.
4. Press **Launch**.

Closing the window hides DevRelay in the system tray. Bring it back using its global shortcut or the tray icon. To quit completely, right-click the tray icon and select **Exit**.

### Make it part of your day

Open **Settings** with the gear or `Ctrl + ,`. Start with Windows, the folder menu and the command are off until you turn them on, and they apply only to your Windows account.

| Setting | What it does |
| --- | --- |
| **Start with Windows** | DevRelay is ready in the system tray after every sign-in, without opening its window. |
| **Shortcut** | Click it and press your own keys. |
| **"Open in DevRelay" on folders** | Adds a command to the right-click menu of folders. On Windows 11 it is under **Show more options**. |
| **devrelay command** | Lets you use DevRelay from PowerShell or Command Prompt, as shown below. |
| **Hide after launch** | The window steps aside when your project opens. On by default. |
| **Check for updates** | Shows an **Update** button when a new release is out. On by default. |

```powershell
devrelay storefront   # launch the project whose name matches
devrelay .            # add or show the current folder
devrelay              # show the window
```

If several projects match, DevRelay shows them and lets you choose.

### Update or remove

To update, choose **Exit** from the tray icon, replace the files with the new ones, and run `DevRelay.exe`. Your projects and settings stay. If you put it in a different folder, run it once and it corrects its startup, folder menu and command entries.

Before you delete DevRelay, turn off **Start with Windows**, the folder menu and the command in Settings.

### Git and local servers

DevRelay shows the selected project's Git branch and change count, along with listening servers on your computer. Click a web server to open it in your browser.

The server list is machine-wide: it does not imply that every listed server belongs to the selected project.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| `Ctrl + Alt + Space` | Show or hide DevRelay |
| `Up` / `Down` | Select a project |
| `Enter` in search | Launch the selected project |
| `Ctrl + Enter` | Launch from anywhere in the panel |
| `Ctrl + N` | Add a project |
| `Ctrl + F` | Focus project search |
| `Ctrl + ,` | Open settings |
| `Esc` | Clear the search, then hide the panel |

If another application has reserved the default global shortcut, DevRelay attempts `Ctrl + Alt + R`, then `Ctrl + Shift + Space`. The active shortcut is displayed in the panel, and you can choose your own in Settings.

## Privacy

### How adaptive glass works

**While the panel is open and transparency effects are enabled, DevRelay captures small images of the display behind it.** Those images are downsampled and blurred in memory to render the adaptive glass effect. They are not saved to disk or sent anywhere.

To disable screen capture for the glass effect, turn off **Settings > Personalization > Colors > Transparency effects** in Windows. DevRelay then uses a solid background.

During capture, DevRelay temporarily excludes its own panel from screen captures to prevent visual feedback. As a result, the panel may appear to flicker or be missing in a screen recording or screen share.

Set `DEVRELAY_THEME=light` or `DEVRELAY_THEME=dark` to fix the appearance instead of using adaptive light and dark modes.

### Project data

Projects are stored as individual JSON files in `%LOCALAPPDATA%\DevRelay`. Removing a project removes its saved configuration, not its source code or directory.

Set the `DEVRELAY_HOME` environment variable to use a different local configuration directory.

Start commands run in a terminal with your own Windows user permissions. Only add commands you trust.

DevRelay does not require an account and includes no telemetry.

### Update check

Soon after it starts, and then once a day, DevRelay asks GitHub for the address of the latest release. It sends nothing about you or your projects, but GitHub sees your IP address, as with any web request. It never downloads or installs anything by itself: **Update** opens the release page. Turn off **Check for updates** in Settings to stop this.

## Build from source

### Prerequisites

- Windows x64
- [Blood 0.0.26](https://github.com/anomalyco/blood/releases/tag/v0.0.26), available on your `PATH`
- LLVM / Clang
- Visual Studio C++ Build Tools with the Windows SDK

Clone the repository and run the build script from its root:

```powershell
git clone https://github.com/tanmaydev56/DevRelay.git
cd DevRelay
powershell -ExecutionPolicy Bypass -File scripts/build.ps1
```

The script checks and tests the Blood code, builds the release executable, embeds its icon, and runs an isolated Windows integration test. The executable is written to `dist/DevRelay.exe`.

To build the distributable ZIP:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Package
```

To inspect a workspace's launch plan without opening any applications:

```powershell
.\dist\DevRelay.exe plan .\examples\workspace.json
```

## Why Blood?

DevRelay is an experiment in building a practical native desktop application with [Blood](https://blood-lang.org), a new general-purpose programming language.

- **Native compilation** — ahead-of-time compilation without a garbage collector or bundled browser.
- **Ownership checking** — the compiler aims to enforce memory safety without explicit lifetime parameters.
- **Explicit failures** — typed errors make it easier to handle invalid or manually edited project configurations.
- **Typed JSON** — the workspace file format is described using typed records.
- **Integrated tooling** — checking, tests, linting, and compilation are available in the Blood toolchain.
- **C and C++ interoperability** — native interoperability lets the app use Windows APIs and Direct2D directly.

**Blood handles the application logic; C++ integrates with Windows.** Blood implements project configuration, search ranking, Git parsing, and animation spring calculations. C++ implements the window, graphics, accessibility, and operating-system integration, and represents most of the code by line count.

Blood is still pre-alpha. Its ownership checks have known gaps and Windows support is experimental. DevRelay currently targets Blood 0.0.26.

## Architecture

| Source | Responsibility |
| --- | --- |
| [`src/*.blood`](src/) | Project configuration, data types, search, Git parsing, version comparison, and animation springs |
| [`src/native/window.cpp`](src/native/window.cpp) | Direct2D layout, rendering, and input |
| [`src/native/glass.cpp`](src/native/glass.cpp) | Adaptive glass and shadow |
| [`src/native/access.cpp`](src/native/access.cpp) | Screen reader support through Windows UI Automation |
| [`src/native/platform.cpp`](src/native/platform.cpp) | Files, process launching, Git, local servers, Windows integration, and the update check |

The `desktop/` folder and `scripts/launch.ps1` are remnants of an early prototype and are not part of the native application build.

## Known limitations

- Windows x64 only.
- The release is not code-signed.
- Tested on one PC; multi-monitor setups, high-contrast mode, and additional display scales need more testing.
- Updates are downloaded and installed by hand.
- Future Blood compiler releases may require source or build changes.

## Contributing

Contributions, feedback, and bug reports are welcome. If you report an issue, include your Windows version, display configuration, DevRelay version, and steps to reproduce it. Please do not include sensitive project paths or terminal output.

[Report an issue](https://github.com/tanmaydev56/DevRelay/issues) · [Changelog](CHANGELOG.md)

## License

DevRelay is open source under the [MIT License](LICENSE).
