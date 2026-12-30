# Changelog

## 0.3.0

DevRelay now fits into your day: it can be ready when you sign in, and open projects from a terminal or a folder.

### New

- **Settings**, behind the gear or Ctrl+comma.
- **Start with Windows.** Ready near the clock after every sign-in, without opening its window. Off until you turn it on.
- **Your own shortcut.** Click the shortcut in Settings and press the keys you want.
- **A `devrelay` command.** `devrelay storefront` launches that project, and `devrelay .` adds the current folder.
- **"Open in DevRelay" on folders.** On Windows 11, look under "Show more options".
- **Update notice.** An Update button appears when a new version is out. DevRelay asks GitHub once a day, downloads nothing by itself, and you can turn this off.

### Changed

- The window hides after a successful launch. You can turn this off in Settings.
- When Ctrl+Alt+Space is taken, DevRelay now tries Ctrl+Alt+R before Ctrl+Shift+Space, which VS Code uses.

### Update from 0.2.0

Version 0.2.0 cannot tell you about updates. Right-click its icon near the clock and choose **Exit**, then unzip `DevRelay-0.3.0-windows-x64.zip` and run `DevRelay.exe`. Your projects stay.

## 0.2.0

The first public release. DevRelay opens a project's editor, terminal and start command together, in the right folder, with one click.

### What it does

- Keeps a searchable list of your projects. Add one by choosing its folder or dropping it into the window.
- Opens your code editor, Terminal, File Explorer and a start command, in any combination.
- Shows the Git branch and number of changes, and the servers listening on your PC.
- Comes back from anywhere with a keyboard shortcut, and stays near the clock when closed.
- Welcomes new users with three steps, and explains its buttons when you hover or tab to them.
- Works with the keyboard and exposes its controls to screen readers.

### Good to know

- **It takes small pictures of your screen while its window is open**, to make the glass look. They are blurred, stay in memory, and are never saved or sent. Turn off "Transparency effects" in Windows to stop this.
- The panel may flicker or be missing in screen recordings and screen shares.
- The download is not code-signed, so Windows SmartScreen may warn about it.
- It has been tried on one PC with one display. Please report problems with several monitors, high contrast or other display scales.

### Install

Download `DevRelay-0.2.0-windows-x64.zip`, unzip it and run `DevRelay.exe`. Keep `vcruntime140.dll` beside it. Windows x64 only.
