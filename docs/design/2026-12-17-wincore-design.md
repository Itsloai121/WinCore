# WinCore design

Approved 2026-12-17. Project folder: Win++. Product name: WinCore.

**Goal:** the useful parts of WinRust (fast search, file manager, disk map, system monitor, custom taskbar) as native C++
tools that sit next to Windows. **Philosophy:** improve Windows without breaking Windows.

WinRust was used only for its public documentation and bug reports. No WinRust code is used here.

## Approaches considered

| Approach | Trade-off | Result |
|---|---|---|
| Several small programs on one shared core | A crash stays in one program; a little more memory in total | **Chosen** |
| One big program | Simplest to write, but one crash takes everything down | Breaks the isolation rule |
| Extensions loaded into Explorer | Deepest integration, but our bugs become Explorer crashes | Breaks "never replace or damage the shell" |

## Programs

| Program | Job | Runs in the background? |
|---|---|---|
| `wincore.exe` | Control center: settings, recovery, tray icon, restarts crashed helpers | Only if a background feature is on |
| `wincore-search.exe` | Search popup and file index | Only if search is on |
| `wincore-bar.exe` | Optional taskbar | Only if the bar is on |
| `wincore-files.exe` | File manager | No |
| `wincore-monitor.exe` | System monitor, startup apps, Game Mode | No |
| `wincore-disk.exe` | Disk analyzer | No |
| `wincore-cli.exe` | Install, uninstall, restore, update, diagnostics | No |

## Libraries and their jobs

`core` (settings, logs, change journal, crash handling, security, compatibility) → `engine` (search, file operations, archives,
disk scan, monitoring, themes, setup, updates; no windows) → `ui` (drawing, controls) → the programs above.
Programs talk through three interfaces only: the settings file plus a "settings changed" broadcast, the change journal,
and the search pipe (current user only, no network access).

## Rules every part follows

1. No administrator rights by default. Nothing of WinCore is ever elevated; ending an administrator's program is done by Windows' own `taskkill.exe`.
2. Any change to Windows is written to the journal with its old value *before* it is made. Restore undoes it, but leaves a
   value alone if something else has changed it since.
3. Nothing touches Defender, HVCI, Secure Boot, the firewall, UAC, services, boot settings or built-in apps.
4. Deletes go to the Recycle Bin. Copies are written under a temporary name and renamed only when complete.
5. No network code at all. Updates are files the user picks; signature, hashes and version are checked first.
6. Windows APIs are documented ones. Exceptions are listed in `docs/SECURITY.md` with what happens if they disappear.

## Known limits (accepted)

- The bar cannot show other apps' tray icons: Windows has no documented way. The Windows taskbar stays available.
- The first index scan reads folders normally; the faster method needs administrator rights.
- Programs are not signed with a paid certificate, so SmartScreen can warn.
- Update packages need a publisher key that only the owner creates. Without one, the build refuses all updates.
