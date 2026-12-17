# Benchmark results

Measured on 2026-12-17 with `bench\run.ps1 -Index`: 13th Gen Intel(R) Core(TM) i7-13650HX, 24 GB memory, NVMe disk, Microsoft Windows 11 Home build 26300, Microsoft Defender on.
One computer, one day: run the script on yours before you rely on a number.

## Files

"Windows" is the engine Explorer uses (`IFileOperation` for copying, `IShellFolder` for lists), called without a window, unless the row names another tool.

5 rounds each, in turns. Median (fastest to slowest).

| Work | WinCore | Windows | Difference |
|---|---|---|---|
| List 5,000 files in 50 folders, 20 times | 196 ms (185 ms to 235 ms) | 4.01 s (3.40 s to 4.94 s) | 20.5x faster |
| Copy 5,000 files of 4 KB | 5.64 s (5.17 s to 6.22 s) | 38.04 s (36.09 s to 39.86 s) | 6.7x faster |
| The same copy (Windows: robocopy, 8 threads) | 5.46 s (5.20 s to 5.88 s) | 3.33 s (3.31 s to 3.50 s) | 1.6x slower |
| Copy one file of 1.00 GB | 658 ms (560 ms to 775 ms) | 642 ms (520 ms to 1.20 s) | about the same |
| Make a ZIP of 5,000 files (Windows: tar.exe) | 1.56 s (1.53 s to 1.60 s) | 2.52 s (2.43 s to 2.53 s) | 1.6x faster |
| Unpack that ZIP (Windows: tar.exe) | 5.83 s (5.74 s to 6.55 s) | 4.89 s (4.79 s to 5.20 s) | 1.2x slower |

Search index of all drives, hidden files included: 1,306,926 files and folders.

| What | Result |
|---|---|
| Read all names, first time | 22.5 s |
| Read all names, right after that | 7.0 s |
| Memory of the index | 85.5 MB |
| Save to disk | 82 ms |
| Load from disk | 269 ms |
| One search (200 searches of 10 kinds) | 13.7 ms in the middle, 50.1 ms slowest |

## Programs

Start: from creating the process to its first visible window, middle of 5 starts after one warm-up. Memory and processor: private memory and processor time over 10 seconds, without touching the program. Bar, Monitor and Disk Space draw with Direct2D. Their start includes loading that part of Windows, which can take some hundred milliseconds more or less from one moment to the next. The search program has an almost empty index here; the memory of a full index is in the table above when the script ran with -Index.

| Program | Start | Idle memory | Idle processor time in 10 s |
|---|---|---|---|
| Control center | 210 ms | 21.2 MB | 16 ms |
| Search (window) | 81 ms | 16.1 MB | 0 ms |
| Files | 175 ms | 20.7 MB | 0 ms |
| Monitor | 190 ms | 28.9 MB | 172 ms |
| Disk Space | 145 ms | 18.7 MB | 16 ms |
| Bar | 410 ms | 10.7 MB | 31 ms |
