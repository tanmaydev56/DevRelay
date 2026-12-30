<div align="center">

# DevRelay

**Start work in one click.**

Pick a project, press **Launch**, and its editor, terminal and start command open together in the right folder.

[Use it](#use-it) · [Why Blood](#why-blood) · [Your privacy](#the-glass-and-your-privacy) · [Build](#build)

<img src="docs/color.png" alt="DevRelay as a light glass panel over a colourful window, showing a project with its apps, start command, Git branch and local servers" width="860">

</div>

DevRelay is a small, native launcher for Windows developers, made with [Blood](https://blood-lang.org) and C++. It has no Electron, no account and no telemetry, and the program is about 0.6 MB.

- **One click to a working setup.** Editor, terminal, File Explorer and a command such as `npm run dev`, in any combination.
- **Glass that fits your desktop.** It blurs what is behind it, takes on its colours and turns light or dark to match.
- **The state of your project at a glance.** Git branch and changes, and the servers listening on your PC.
- **Made for the keyboard.** Show it with a shortcut, type to search, press Enter to launch. Its controls are exposed to screen readers.

| Over a dark window | The first time you open it |
| --- | --- |
| <img src="docs/dark.png" alt="DevRelay over a dark code editor" width="420"> | <img src="docs/welcome.png" alt="The welcome: add a project, pick what opens, press Launch" width="420"> |

## Use it

1. Unzip the download and run `DevRelay.exe`. Keep `vcruntime140.dll` beside it.
2. Choose your project's folder, or drop it into the window.
3. Turn on what should open: your code editor, Terminal, File Explorer. Add a start command such as `npm run dev` if you want one.
4. Press **Launch**.

Closing the window only hides it. Bring it back with the shortcut shown at the top of the window, or with the icon near the clock. To quit, right-click that icon and choose **Exit**.

| Key | Does |
| --- | --- |
| Ctrl+Alt+Space | Show or hide DevRelay. If another app has it, DevRelay uses Ctrl+Shift+Space or Ctrl+Alt+R. |
| Up, Down | Choose a project |
| Enter in search, or Ctrl+Enter anywhere | Launch |
| Ctrl+N | Add a project |
| Ctrl+F | Search |
| Esc | Clear the search, then hide |

It also shows the project's Git branch and number of changes, and the servers that are listening on your PC. Click a web server to open it in your browser. The server list covers the whole PC, not only the selected project.

## The glass, and your privacy

The panel looks like glass over whatever is behind it, and turns light or dark to match. To do that, **DevRelay takes small pictures of the screen it is on while its window is open**. It shrinks and blurs them, keeps them in memory only, and never saves or sends them.

- Turn off **Settings > Personalization > Colors > Transparency effects** and it takes no pictures and uses a plain background.
- For the moment of each picture, the panel leaves itself out of screen captures. In a recording or screen share it may flicker or be missing while things move behind it.
- `DEVRELAY_THEME=light` or `dark` fixes the appearance.

## Your data

Each project is one JSON file in `%LOCALAPPDATA%\DevRelay`. Removing a project deletes that file and never touches your code. Set `DEVRELAY_HOME` to a folder to keep the files somewhere else. A start command runs in a terminal with your own permissions, so only add commands you trust.

## Build

You need Windows x64, Blood 0.0.26, LLVM/Clang, and the Visual Studio C++ Build Tools with the Windows SDK.

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build.ps1
```

This checks, tests and builds `dist/DevRelay.exe`. Add `-Package` to make the zip.

```powershell
.\dist\DevRelay.exe plan .\examples\workspace.json
```

prints what a project file would open, without opening it.

## Why Blood

[Blood](https://github.com/anomalyco/blood) is a new general-purpose language that compiles to native code. DevRelay is also an experiment in using it for a real desktop app. What was good about it here:

- **Native and small.** Blood compiles ahead of time and has no garbage collector, so there is no runtime to install apart from one Microsoft DLL.
- **Memory safety without lifetimes.** The compiler checks ownership, and there are no lifetime parameters to write.
- **Failures are visible.** A function says how it can fail, and the caller has to deal with it. That suits code that reads files people may have edited by hand.
- **JSON from a type.** The project file format is a typed record, and Blood generates the code that reads and writes it.
- **Tools included.** Checking, testing, linting and building are one program, and tests sit beside the code.
- **It works with C and C++.** Blood builds the C++ files itself and calls go both ways, so DevRelay can use Direct2D and other Windows features directly.

Blood decides; C++ talks to Windows. The rules live in Blood: project files, search ranking, Git parsing, and the springs behind every animation. The window, drawing and system calls are C++, which is most of the code by line count.

Blood is still early pre-alpha: its ownership checks have known gaps, and its Windows support is experimental. This project uses version 0.0.26.

## How it is made

| Part | Does |
| --- | --- |
| `src/*.blood` | Project files, search ranking, Git parsing, project and server types, animation springs |
| `src/native/window.cpp` | Layout, drawing (Direct2D) and input |
| `src/native/glass.cpp` | The glass and the shadow |
| `src/native/access.cpp` | Screen reader support (UI Automation) |
| `src/native/platform.cpp` | Files, launching, Git and servers |

`desktop/` and `scripts/launch.ps1` belong to an early prototype and are not part of the app.

## Known limits

- Blood changes quickly, so a newer compiler may need changes here.
- The download is not code-signed, so Windows SmartScreen may warn about it.
- It has been tried on one PC. Several monitors, high contrast and other display scales need more testing.
- It does not start with Windows, and the shortcut cannot be changed yet.

MIT licensed.
