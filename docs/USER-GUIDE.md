# WinCore user guide

WinCore is a set of separate tools. You can use one and leave the rest. Nothing starts by itself until you switch it on, and
everything it changes in Windows can be put back.

| I want to… | Use |
|---|---|
| find a file, start an app, open a Windows setting, do a sum | [Search](#search) |
| browse, copy, pack and unpack files | [Files](#files) |
| have an extra taskbar with my own look | [Bar](#bar) |
| see what uses the processor, memory, disk or network | [Monitor](#monitor) |
| find out what fills my drive | [Disk Space](#disk-space) |
| switch parts on and off, undo, update, remove | [Control center](#control-center) |

## If something looks wrong

**Press `Ctrl+Alt+Shift+R`**, or open "Restore Windows desktop" in the Start menu. The bar closes, Game Mode ends and
Windows gets its own settings back, at once. The shortcut works while WinCore's control center runs; the Start menu entry
always works.

Other ways back, from small to big:

| Problem | What to do |
|---|---|
| One part keeps crashing | WinCore starts it again, but stops after three crashes in five minutes. Home shows "Try again". |
| WinCore itself does not start well | After three bad starts it opens in **Safe Mode**: no bar, no search, only settings and recovery. You can also start it yourself: Recovery, "Start Safe Mode". |
| A setting was a bad idea | Recovery, "Earlier settings": choose a backup. Or "Reset settings". |
| An update was a bad idea | Updates, "Go back one version" |
| I want to see what WinCore changed in Windows | Recovery lists every change, and each one can be undone alone |
| I want to ask somebody for help | Recovery, "Save report…". It is a text file without your name. WinCore never sends it. |

## Search

Switch it on at Home, then press `Ctrl+Alt+F` anywhere (the shortcut can be changed). Windows Search stays as it is.

| Type | You get |
|---|---|
| `report 2026` | Names that contain both words |
| `"year end"` | Exactly these words together |
| `report -draft` | Without the word "draft" |
| `*.pdf`, `IMG_??.jpg` | `*` stands for anything, `?` for one character |
| `ext:pdf,docx` | These file types |
| `type:image` | Also `folder`, `file`, `video`, `audio`, `document`, `archive`, `program` |
| `size:>10mb`, `size:<1gb` | By size |
| `date:today`, `date:week`, `date:2026-01-31`, `date:>2026-01-31` | By the day of the last change. Also `yesterday`, `month`, `year` |
| `in:C:\Work invoice` | Only below this folder |
| `work\report` | With a `\`, the whole path is searched |
| `12*(3+4)`, `sqrt(2)`, `0xFF` | The result. Enter copies it. |
| `end chrome` | Running programs with this name. Enter asks, then ends it. |
| `bluetooth`, `display` | The Windows settings page |
| an app's name | Starts the app |

| Key | |
|---|---|
| `Enter` | Open |
| `Ctrl+Enter` | Show the file in its folder |
| `Ctrl+Shift+Enter` | Run a program as administrator (Windows asks first) |
| `Ctrl+C` | Copy the path |
| `Esc` | Close |

Which folders are searched, and which are left out, is set in the control center under Search. The first reading takes a
moment. After that, only changes are read. Search knows names, sizes and dates, never what is inside your files.

## Files

| Key | | Key | |
|---|---|---|---|
| `Ctrl+T` / `Ctrl+W` | New tab / close tab | `F2` | Rename |
| `Ctrl+Tab` | Next tab | `F5` | Read again |
| `Alt+Left` / `Alt+Right` | Back / forward | `Del` | To the Recycle Bin |
| `Alt+Up`, `Backspace` | One folder up | `Ctrl+Shift+N` | New folder |
| `Ctrl+L` | Type an address | `Alt+Enter` | Windows' properties |
| `Ctrl+F` | Search from here | `Alt+P` | Preview on or off |

- **Copying** uses several threads and can be cancelled at any time. A file gets its real name only when it is complete, so
  a half file never looks like a good one. When moving, the original goes away only after that.
- **Same name already there?** You choose: replace, keep both, or skip, for one file or for all.
- **ZIP and 7z** open like folders. "Extract…" makes a new folder for the content. "Compress…" makes a ZIP (opens everywhere)
  or a 7z (smaller). Archives with a password cannot be opened.
- **Protected places**, such as Program Files: WinCore hands the job to Windows, which asks for permission.
- Dragging works between WinCore Files, Explorer and other programs.

## Bar

An extra taskbar. Windows' own taskbar stays where it is. If you want, WinCore switches on Windows' own auto-hide setting
for it, and switches it back when the bar closes.

- **Themes:** Midnight, Light, Windows 7 style, Windows 98 style, Terminal. Change colors, opacity or shape and WinCore makes
  your own copy. "Export…" saves a theme as a file that others can import.
- **Position:** any of the four edges, on the main monitor or on all.
- **Pin a program:** right-click its button on the bar. The middle mouse button opens another window.
- **Volume:** scroll over it to change it, click to mute.
- Hidden system icons (the "tray") are shown only by Windows' taskbar, because Windows offers no official way to read them.

If the bar is ended or crashes, the space it used on the screen is given back.

## Monitor

Live shows the processor, memory, disk and network of the last minute. Point at a chart to read a value.

**Programs:** sort by any column. "End program" asks first. Windows' own parts and security programs cannot be ended. For a
program that runs as administrator, Windows asks for your permission for this one action.

**Startup:** programs that start when you sign in. Those for your account can be switched off and on again here. For the
others, WinCore opens Windows' own page.

**Game Mode** does only what you tick, and puts all of it back when you stop it, after a crash, and after a restart:
High performance power plan (when your computer has one), screen stays on, WinCore's indexing pauses, programs you choose get
a lower priority. Expect small differences: it removes disturbances, it does not make hardware faster.

## Disk Space

Choose a drive or folder. The bigger the rectangle, the more space it takes. Click a folder to go into it. The other tabs show
the largest files, the file types, and exact duplicates (same content, not only the same name).

Nothing is deleted by itself, and nothing is suggested for deletion. You select, you confirm, and it goes to the Recycle Bin.
For duplicates, one copy always stays.

## Control center

| Page | |
|---|---|
| Home | Switch the bar and the background search on or off, open the tools, restore the desktop |
| Bar, Search, General | Settings |
| Recovery | What WinCore changed in Windows, backups, Safe Mode, reports, logs |
| Updates | Install an update from a file, go back, remove WinCore, check whether the computer fits |

Closing the window leaves WinCore in the notification area while the bar or the search is on. Right-click its icon to quit.

## Command line

`%LOCALAPPDATA%\Programs\WinCore\wincore-cli.exe` does the same without windows. Useful ones:

```powershell
wincore-cli restore     # back to the plain Windows desktop
wincore-cli changes     # what WinCore changed in Windows
wincore-cli undo        # put all of it back
wincore-cli verify      # are the installed files unchanged?
wincore-cli uninstall   # remove WinCore; add --settings to remove your settings too
```

## Remove WinCore

Windows Settings, Apps, WinCore, Uninstall. Or "Remove WinCore…" under Updates. First everything WinCore changed in Windows
is put back, then its files go. Your settings stay in `%LOCALAPPDATA%\WinCore` unless you choose to remove them too.
