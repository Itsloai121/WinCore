# Modules

WinCore is seven small programs on three shared libraries. A program that crashes takes nothing else with it.

```text
programs   wincore (control center) · wincore-search · wincore-files · wincore-bar · wincore-monitor · wincore-disk · wincore-cli
   ↓
ui         windows, buttons, lists, drawing (Direct2D and DirectWrite), icons
   ↓
engine     search · files · disk · monitor · bar · hub · setup            no windows in here, so all of it can be tested
   ↓
core       settings · journal · logs · crash handling · files and paths · signatures · JSON
```

Programs talk to each other in three ways only:

1. **Settings file** plus a "settings changed" message. Everyone reads it, everyone changes it under one lock.
2. **The journal** of changes to Windows, shared by all.
3. **The search pipe**: one question, one answer, only for the same user on the same computer.

## Who does what

| Asked for in the specification | Where | Job |
|---|---|---|
| Core Engine | `src/core` | Files and paths, text, JSON, logs, starting programs, crash handling, hashes and signatures |
| Configuration Manager | `core/config` | Settings, checks, backups |
| Security Manager | `core/journal`, `core/system`, `files/shell`, `monitor/programs` | Reversible changes; signatures; what may not be deleted or ended |
| File Manager | `engine/files`, `apps/files` | Lists, copies, archives, previews |
| Search Engine | `engine/search`, `apps/search` | Index, filters, calculator, apps, settings pages |
| Taskbar, Theme Manager | `engine/bar`, `apps/bar` | Screen space, windows, layout, themes |
| System Monitor | `engine/monitor`, `apps/monitor` | Measuring, programs, startup programs |
| Performance Manager | `engine/monitor/game` | Game Mode |
| Disk Analyzer | `engine/disk`, `apps/disk` | Sizes, map, duplicates |
| Update Manager, Installer and Uninstaller | `engine/setup`, `apps/cli` | Signed packages, installing, going back, removing |
| Diagnostics and Recovery | `engine/hub`, `apps/hub` | Watching the parts, Safe Mode, restoring the desktop, reports |

## Each module when things go wrong

| Module | What can fail | What happens | Tests |
|---|---|---|---|
| **config** | File damaged, power lost while saving, two programs save at once | The newest good backup is used; the file is always the old or the new one; nothing gets lost | `config_*`, `atomic_write_*` |
| **journal** | Crash between writing down and changing; value changed by others; journal cannot be written | Undo still works; foreign changes stay; then the change is not made at all | `journal_*` |
| **files: copy** | Drive full, stick pulled, cancel, no access | No half files under a real name; originals stay; each failure is listed with its reason | `copy_*`, `move_*` |
| **files: archive** | Hostile names, damaged data, huge content, same name twice | Left out with a reason; nothing outside the folder; stops before the drive is full | `archive_*` |
| **search** | Saved index damaged or for other folders; folder vanishes; change messages lost | Index is built again; folders are compared again | `index_*`, `service_*`, `query_filters` |
| **disk** | No access to folders, links in circles, online-only files | Counted as "could not be read"; links are not followed; nothing is downloaded | `disk_*` |
| **monitor** | A counter does not exist; a number belongs to a new program | "Windows gives no numbers for this"; the start time is compared before ending a program | `monitor_*`, `ending_a_program`, `startup_*` |
| **Game Mode** | Crash or restart while on | Put back at the next start | `game_mode_is_undone` |
| **bar** | Explorer restarts; bar crashes; broken theme file; monitor unplugged | The bar asks for its space again; gives it back; the theme is refused; the layout is made again | `bar_*`, `theme_files`, `bar_test.ps1` |
| **hub** | A part crashes again and again; three bad starts | Stops after the third crash; Safe Mode | `hub_*`, `hub_test.ps1` |
| **setup** | Wrong signature, changed file, older version, new version does not start, file in use | Refused before anything is replaced, or the old version comes back | `setup_*` |

## Memory and threads

- Windows never wait for slow work. Reading folders, copying, scanning, measuring and indexing run on their own threads and
  can be stopped.
- The index holds each file in 32 bytes plus its name, in one block. Lists in windows hold no copies of rows: they ask for
  the rows that are visible.
- Every handle, thread and COM object is owned by an object that closes it. The Debug test program runs each test twice and
  compares the memory, so a leak fails the test.
