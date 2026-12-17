# Benchmark results

Measured on 2026-12-17 with `bench\run.ps1 -Index`: 13th Gen Intel(R) Core(TM) i7-13650HX, 24 GB memory, NVMe disk, Microsoft Windows 11 Home build 26300, Microsoft Defender on.
One computer, one day: run the script on yours before you rely on a number.

## Files

"Windows" is the engine Explorer uses (`IFileOperation` for copying, `IShellFolder` for lists), called without a window, unless the row names another tool.

5 rounds each, in turns. Median (fastest to slowest).

| Work | WinCore | Windows | Difference |
|---|---|---|---|
| List 5,000 files in 50 folders, 20 times | 82 ms (80 ms to 102 ms) | 1.60 s (1.55 s to 1.63 s) | 19.5x faster |
| Copy 5,000 files of 4 KB | 4.71 s (4.69 s to 5.06 s) | 35.96 s (35.31 s to 38.36 s) | 7.6x faster |
| The same copy (Windows: robocopy, 8 threads) | 4.65 s (4.43 s to 5.15 s) | 2.83 s (2.55 s to 3.16 s) | 1.6x slower |
| Copy one file of 1.00 GB | 1.77 s (1.73 s to 2.08 s) | 1.13 s (850 ms to 1.26 s) | 1.6x slower |
| Make a ZIP of 5,000 files (Windows: tar.exe) | 1.57 s (1.45 s to 1.62 s) | 2.64 s (2.48 s to 2.69 s) | 1.7x faster |
| Unpack that ZIP (Windows: tar.exe) | 5.63 s (5.48 s to 5.64 s) | 4.89 s (4.81 s to 4.92 s) | 1.2x slower |

Search index of all drives, hidden files included: 1,265,103 files and folders.

| What | Result |
|---|---|
| Read all names, first time | 17.9 s |
| Read all names, right after that | 6.6 s |
| Memory of the index | 82.6 MB |
| Save to disk | 73 ms |
| Load from disk | 318 ms |
| One search (200 searches of 10 kinds) | 21.9 ms in the middle, 53.7 ms slowest |

## Programs

Start: from creating the process to its first visible window, middle of 5 starts after one warm-up. Memory and processor: private memory and processor time over 10 seconds, without touching the program. The search program has an almost empty index here; the memory of a full index is in the table above when the script ran with -Index.

| Program | Start | Idle memory | Idle processor time in 10 s |
|---|---|---|---|
| Control center | 221 ms | 22 MB | 0 ms |
| Search (window) | 78 ms | 18.4 MB | 0 ms |
| Files | 218 ms | 22.9 MB | 0 ms |
| Monitor | 197 ms | 31.3 MB | 250 ms |
| Disk Space | 191 ms | 18.4 MB | 16 ms |
| Bar | 145 ms | 12.6 MB | 31 ms |
