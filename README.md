# DevRelay

Start work in one click. Pick a project, press **Launch**, and its editor, terminal and start command open together in the right folder.

DevRelay is a small, native Windows app. It is written in Blood and C++, with no Electron, no account and no telemetry.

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

- Blood is pre-release, so a newer compiler may need changes here.
- The download is not code-signed, so Windows SmartScreen may warn about it.
- It has been tried on one PC. Several monitors, high contrast and other display scales need more testing.
- It does not start with Windows, and the shortcut cannot be changed yet.

MIT licensed.
