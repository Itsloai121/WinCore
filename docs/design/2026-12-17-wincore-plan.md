# WinCore build plan

Spec: [design](2026-12-17-wincore-design.md). Each task: write tests for the logic, implement, build Debug and Release, run the
tests (Debug also checks for memory leaks), look at screenshots of any window, commit.

**Constraints:** C++23 (MSVC 14.44), CMake, Win32 + Direct2D + DirectWrite, x64, Windows 10 1809 (build 17763) or newer, static
C runtime, warnings are errors. Dependencies: libarchive, xz and zlib only.

| # | Task | Files | Proven by |
|---|---|---|---|
| 1 | Core | `src/core/*` | Broken settings file falls back to a backup; interrupted save keeps the old file; journal restores old values and skips ones changed by others |
| 2 | Search | `src/engine/search/*`, `src/apps/search` | Query filters, calculator, index add/rename/delete, saved index rejects damage, pipe answers |
| 3 | Disk analyzer | `src/engine/disk/*`, `src/apps/disk` | Sizes match a known tree, links are not followed, duplicates are exact, treemap fills its area |
| 4 | File manager | `src/engine/files/*`, `src/apps/files` | Copy/move/cancel/conflict, unsafe archive paths refused, ZIP and 7z round trips |
| 5 | Monitor, Game Mode | `src/engine/monitor/*`, `src/apps/monitor` | Values agree with Windows, protected processes refused, Game Mode fully undone |
| 6 | Taskbar, themes | `src/engine/theme/*`, `src/apps/bar` | Theme round trip, bad theme rejected, screen space returned after exit and after a crash |
| 7 | Control center, setup, updates | `src/engine/setup/*`, `src/apps/hub`, `src/apps/cli` | Install then uninstall leaves nothing; tampered, unsigned and older updates refused; failed update rolls back |
| 8 | Benchmarks, docs, full check | `bench/*`, `docs/*`, `README.md` | Numbers come from a script anyone can run |

## Likely trouble, each with its own test

1. Folder disappears or access is denied while it is being listed, scanned or copied.
2. File names with emoji, Arabic, trailing dots or more than 260 characters.
3. A drive fills up or is unplugged during a copy: no half-written file under the real name.
4. A program is killed while the bar or Game Mode is on: the next start, or Restore, puts Windows back.
5. Two WinCore programs save settings at the same time: neither change is lost.
