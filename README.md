<div align="center">

<img src="assets/banner.svg" alt="WinCore: Improve Windows without breaking Windows" width="100%">

<br>

![C++23](https://img.shields.io/badge/C%2B%2B-23-3776AB?style=for-the-badge) ![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0F766E?style=for-the-badge) ![Version](https://img.shields.io/badge/version-0.1.0-7C3AED?style=for-the-badge) ![Network](https://img.shields.io/badge/network%20use-none-15803D?style=for-the-badge) ![License](https://img.shields.io/badge/license-personal%20use%20only-B45309?style=for-the-badge)

**Seven small native tools for Windows: fast search, a file manager, a disk map, a system monitor and an optional extra taskbar. Everything they change can be put back.**

[Introduction](#-part-1--introduction) · [Use it safely](#-part-2--how-to-use-it-and-run-it-safely) · [How it works](#-part-3--deep-dive-how-it-works) · [Security & scope](#-part-4--security-scope--metadata)

</div>

---

## 💡 Part 1 · Introduction

### The problem

Windows can do a lot, but some everyday things are slow or hidden: finding a file by name, seeing what fills the drive,
copying thousands of small files, giving the taskbar your own look. Tools that promise to fix this often want something
risky in return: administrator rights all the time, replaced system parts, switched-off protection, or updates that run
without asking.

### The idea

WinCore sits **next to** Windows instead of inside it. Nothing of Windows is replaced. Every change to a Windows setting is
written down with its old value *before* it is made, so one button brings the plain Windows desktop back.

<div align="center">
<img src="docs/images/home.png" alt="The WinCore control center with a switch for each part" width="78%">
</div>

| What you get | Why it helps |
|---|---|
| 🔎 **Search** with `Ctrl+Alt+F` | Files on all drives while you type, apps, Windows settings, a calculator, ending a stuck program |
| 📁 **Files** | Tabs, previews, copying on several threads, ZIP and 7z that open like folders |
| 🗺️ **Disk Space** | A map where big things look big, the largest files, exact duplicates |
| 📈 **Monitor** | Processor, memory, disk and network live, programs, startup programs, a Game Mode you can undo |
| 🎨 **Bar** | An extra taskbar for any screen edge, with five themes (two in the style of Windows 7 and 98) and your own |
| 🛟 **Recovery** | Safe Mode, backups of your settings, a list of every change, and the way back |

<div align="center">
<img src="docs/images/disk.png" alt="Disk Space showing folders as rectangles by size" width="49%"> <img src="docs/images/monitor.png" alt="Monitor with live charts" width="49%">
<br>
<img src="docs/images/files.png" alt="Files with folders, icons and a preview area" width="55%"> <img src="docs/images/search.png" alt="Search showing videos found with type:video" width="43%">
<br>
<img src="docs/images/bars.png" alt="The same bar in five themes" width="98%">
</div>

### The goal

> Useful, fast tools that you can try without fear, because leaving is as easy as starting.

---

## 🚀 Part 2 · How to use it and run it safely

### What you need

| Requirement | Why |
|---|---|
| Windows 10 (1809 or newer) or Windows 11, 64-bit | WinCore checks this itself and says so if it does not fit |
| Visual Studio 2022 or its Build Tools, with "Desktop development with C++" | Only to build it. The finished programs need nothing else |
| Internet once, about 66 MB | Only to build it. The build script fetches CMake and three libraries and checks their SHA-256. Later builds work offline |

No administrator rights are needed, neither for building nor for using.

### Install

> [!IMPORTANT]
> You may download, install and use WinCore for personal, non-commercial purposes. It is not open source: without written
> permission from the author you may not change, share or sell it. The exact terms are in the [LICENSE](LICENSE).

#### The easy way: download it

**1.** Get `WinCore-0.1.0-x64.zip` from the **[latest release](https://github.com/Itsloai121/WinCore/releases/latest)**.

**2.** Check that your copy is genuine. Open PowerShell in your Downloads folder and run:

```powershell
Get-FileHash .\WinCore-0.1.0-x64.zip
```

The long number must be the same as the one for this file in `SHA256SUMS.txt` on the release page (capital letters do not
matter). If it is different, delete the file.

**3.** Right-click the ZIP → "Extract All…", then open **Install WinCore** in the new folder. You should see:

```text
Install WinCore 0.1.0 in C:\Users\you\AppData\Local\Programs\WinCore for you only? Type yes to go on:
```

#### The other way: build it yourself

**1. Get the source code.** Open PowerShell and run this, or use the green "Code" button → "Download ZIP" and unpack it:

```powershell
git clone https://github.com/Itsloai121/WinCore.git
```

You now have a folder `WinCore`. Go into it:

```powershell
cd WinCore
```

**2. Build it:**

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
```

The programs are now in `build\bin\Release`. You can try them from there without installing:

```powershell
build\bin\Release\wincore.exe
```

**3. Install it for yourself** (optional). This makes a release in `dist\`, checks it, and copies it into your own user folder:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\install.ps1
```

It asks you the same question as above before it installs anything.

### Use it

Open **WinCore** from the Start menu. At first everything is off. Switch on what you want at Home:

| Do this | Then |
|---|---|
| Switch on **Search** | Press `Ctrl+Alt+F` anywhere and type. Try `*.pdf date:week`, `size:>1gb` or `12*(3+4)` |
| Switch on **Bar** | An extra bar appears at the top. Click "Customize" for themes, edges and colors |
| Open **Disk Space** | Choose a drive and click into the big rectangles |

All filters, keys and settings are in the **[user guide](docs/USER-GUIDE.md)**.

### Run it safely

> [!WARNING]
> A copy from the internet can be a changed copy. Compare its SHA-256 with `SHA256SUMS.txt` from a place you trust, or build it
> yourself. Windows SmartScreen can warn about WinCore, because it has no paid certificate. That warning is right to make you check.

- ✅ **Remember `Ctrl+Alt+Shift+R`**: it brings the plain Windows desktop back while WinCore runs. "Restore Windows desktop" in the Start menu always does.
- ✅ Look at **Recovery** in the control center now and then. It lists everything WinCore changed in Windows.
- ✅ Keep your virus scanner on. WinCore never asks you to switch it off.
- ✅ Keep a backup of important files, as with every file manager.

> [!TIP]
> Want to try it without leaving traces? Run it from `build\bin\Release` and set the environment variable `WINCORE_DATA_DIR` to a test
> folder. Your settings then live there, and deleting the folder removes them.

**Remove it:** Windows Settings → Apps → WinCore → Uninstall, or:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\uninstall.ps1
```

It first puts back what it changed in Windows, then removes its files.

<details>
<summary><b>Something went wrong?</b></summary>

<br>

| What you see | What to do |
|---|---|
| The bar is in the way or looks broken | `Ctrl+Alt+Shift+R` |
| "Stopped after three crashes in five minutes" | Press "Try again". If it happens again: Recovery → "Save report…" |
| WinCore opens in Safe Mode | It did not start properly three times. Try an earlier backup of the settings under Recovery, then "Leave Safe Mode" |
| "The shortcut … is in use by another program" | Choose another one: Search → Shortcut |
| Update refused: "has no update key" | This build accepts no update packages. Install the new version over the old one |
| `does not match its pinned SHA-256` while building | The download is broken or was changed. It is already deleted; run the script again |

</details>

---

## 🔬 Part 3 · Deep-dive: how it works

### The big picture

```mermaid
flowchart TD
    U["You change a setting"] --> C["Control center"]
    C --> S[("settings.json<br>+ 10 backups")]
    S --> P["Bar, Search, Files,<br>Monitor, Disk Space"]
    P --> Q{"Does it change<br>something in Windows?"}
    Q -- "no" --> D["Just do it"]
    Q -- "yes" --> J[("Journal: old value<br>is written down first")]
    J --> W["Change Windows"]
    W -. "Restore, Undo, Uninstall<br>or a crash" .-> J
    J -. "old value" .-> W
```

### Step by step

**1. Every tool is its own program.** If the bar crashes, search goes on. The control center starts a crashed part again, but
not more than twice in five minutes, so a fault cannot turn into an endless loop.

**2. Settings are all or nothing.** A new settings file is written under another name and then swapped in. After a power
cut you have the old one or the new one, never half of one. The last ten are kept.

**3. The journal makes changes reversible.** Before WinCore touches a Windows setting, the old value is on the disk. Undo puts
it back, unless you or another program changed it in the meantime: then your change wins and WinCore only tells you.

**4. Search keeps its own list.** It reads all file names once, keeps them in memory in one compact block, and afterwards
only follows Windows' change messages. It knows names, sizes and dates, never contents. Windows Search is not touched.

**5. Copying is careful, then fast.** Several threads write files under temporary names. A file gets its real name only when it
is complete. When moving, the original goes away only after that.

**6. The bar asks politely.** It uses the official Windows interface for extra toolbars, so windows make room for it. If it
crashes, the space is given back.

**7. Updates must prove themselves.** You choose a file. Signature, version and the SHA-256 of every part must fit before one
byte is replaced. If the new version cannot start, the old one returns by itself.

### How fast is it?

Measured against what Windows itself uses, in turns, on the same files. Slower results are shown too.

| Work | WinCore | Windows | |
|---|---|---|---|
| List 5,000 files in 50 folders, 20 times | 196 ms | 4.01 s | **20.5x faster** |
| Copy 5,000 small files (the way Explorer copies) | 5.64 s | 38.04 s | **6.7x faster** |
| The same copy (`robocopy` with 8 threads) | 5.46 s | 3.33 s | 1.6x slower |
| Copy one file of 1 GB | 658 ms | 642 ms | about the same |
| Make a ZIP of 5,000 files (`tar.exe`) | 1.56 s | 2.52 s | **1.6x faster** |
| Unpack it again (`tar.exe`) | 5.83 s | 4.89 s | 1.2x slower |

Search on this computer: 1,306,926 names read in 22.5 s, 85.5 MB of memory, then 13.7 ms for a search. Each program uses 10.7 to 28.9 MB when idle.

Computer, method and all numbers: **[bench/RESULTS.md](bench/RESULTS.md)**. Run `bench\run.ps1` to get them for your computer.

### Project structure

```text
src/core        settings, journal, logs, crash handling, signatures
src/engine      search, files, disk, monitor, bar, hub, setup: all the logic, no windows
src/ui          windows, buttons, lists and drawing
src/apps        the seven programs
tests           test program; tests/ui drives the real windows on an invisible desktop
bench           speed comparison with Windows
scripts         build, test, package, install, uninstall
docs            user guide, building, security, modules, dependencies, design
```

| Read more | |
|---|---|
| [User guide](docs/USER-GUIDE.md) | Every tool, filter and key |
| [Modules](docs/MODULES.md) | Who does what, and what happens when something fails |
| [Building](docs/BUILDING.md) | Build, test, release, signed updates, checking a release |
| [Design](docs/design/2026-12-17-wincore-design.md) | The decisions and why |

---

## 🔒 Part 4 · Security, Scope & Metadata

### Security

| Question | Answer |
|---|---|
| **What files does it read or change?** | Its own folder `%LOCALAPPDATA%\WinCore`, and files you choose. Search reads names, sizes and dates, not contents. Deleting means the Recycle Bin |
| **Does it use the internet?** | No. There is no network code in it. No telemetry, no ads, no update check |
| **Does it need special permissions?** | No. WinCore itself never runs as administrator. Windows asks you in [three cases](docs/SECURITY.md#when-windows-asks-for-administrator-rights), for example when you end a program that runs as administrator |
| **Does it store personal data or passwords?** | No passwords. The index holds your file names, on your computer, in your own folder |
| **Does it switch off protection?** | Never. Defender, Memory Integrity, Secure Boot, firewall and UAC are not touched |

Every promise, how it is kept and which test checks it: **[docs/SECURITY.md](docs/SECURITY.md)**.

**Found a security problem?** Tell the author privately before writing about it in public.

### Scope

| ✅ It does | ❌ It doesn't |
|---|---|
| Add an extra bar next to Windows' taskbar | Replace or change Explorer or the taskbar |
| Use Windows' own auto-hide setting, if you want | Show the hidden icons (tray) of other programs: Windows has no official way |
| Switch startup programs of your account off and on | Remove apps, services or drivers |
| Open ZIP and 7z | Open archives with a password, or RAR |
| Install updates that you choose and confirm | Look for updates or install them alone |

**Known limits**

- There is no paid certificate, so SmartScreen can warn about a downloaded copy.
- Tested on one computer with Windows 11 and one monitor. Windows 10 and several monitors are built in, but not tested yet.
- The bar shows running programs and a few widgets, not the hidden icons of other programs.
- Search finds names, not words inside files.
- Very many small files are copied faster by `robocopy`, see the table above.

### Metadata

| | |
|---|---|
| **Name** | WinCore (project "Win++") |
| **Version** | 0.1.0 |
| **Status** | First version |
| **Language** | C++23, Win32, Direct2D |
| **Libraries** | libarchive, liblzma, zlib ([details](docs/DEPENDENCIES.md)) |
| **Tested on** | Windows 11 Home, build 26300, one monitor at 125 % |
| **License** | Free for personal, non-commercial use. All other rights reserved, see [LICENSE](LICENSE). The libraries keep their own licenses |
| **Author** | Loai (zynx) |

The idea comes from the public description of [WinRust](https://github.com/Lemxy/WinRust). WinCore is written independently and
contains none of its code.

---

<div align="center">

**WinCore** · by **Loai (zynx)**

</div>
