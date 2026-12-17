# Building WinCore

## You need

- Windows 10 (1809 or newer) or Windows 11, 64-bit
- Visual Studio 2022 or its Build Tools, with "Desktop development with C++" and a Windows 10/11 SDK
- About 2 GB of free space. Git only for making the source ZIP of a release

## Build and test

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1
```

The first run downloads CMake and the three libraries (about 66 MB), checks their SHA-256 and builds them. The programs are
then in `build\bin\Release`. They run from there without being installed.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\test.ps1
```

This runs the test program in Release and Debug (Debug also looks for memory leaks) and then the window tests. Those open
the real programs on an invisible desktop, so nothing pops up and your keyboard stays yours. `-Quick` runs only the first part.

| Useful while working | |
|---|---|
| `scripts\build.ps1 -Config Debug` | Debug build |
| `scripts\build.ps1 -Test -Filter archive` | Build, then only tests with "archive" in their name |
| `tests\ui\hub_test.ps1 -Shots C:\pics` | One window test, with pictures of the windows |
| `tests\real_install_test.ps1` | Installs `dist\` for you, uses it, removes it, and compares Windows before and after. The bar appears for some seconds. It refuses to run when WinCore is already installed |
| Environment variable `WINCORE_DATA_DIR` | Another folder for settings, so your own stay untouched |

Warnings are errors (`/W4 /WX`).

## Make a release

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package.ps1
```

It needs a commit without open changes, builds from scratch, runs the tests and fills `dist\`:

| File | |
|---|---|
| `WinCore-<version>-x64\` | The unpacked release. `scripts\install.ps1` installs this one. |
| `WinCore-<version>-x64.zip` | The same, for sharing |
| `WinCore-<version>-source.zip` | The source code of exactly this commit |
| `SHA256SUMS.txt` | Checksums to publish next to the files |

### Signed updates

Do this once, and keep the file safe. Whoever has it can make updates that your users' copies accept.

```powershell
build\bin\Release\wincore-cli.exe keygen C:\somewhere\safe\wincore.key
```

The command prints the public key. From then on, build every release with both:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package.ps1 -UpdateKey <public key> -SignWith C:\somewhere\safe\wincore.key
```

This adds `WinCore-<version>.wcupdate`. Raise the version in the second line of `CMakeLists.txt` first: older or equal
versions are refused.

## Check that a release comes from this source

Neither the time nor the folder of the build gets into the programs, so the same source with the same tools gives the same bytes:

1. Unpack `WinCore-<version>-source.zip` into any folder and run `scripts\package.ps1` there (with the same `-UpdateKey`, if
   the release has one).
2. Compare `dist\WinCore-<version>-x64\program\manifest.json` with the one of the release. It lists the SHA-256 of every program.

They are the same when the compiler version is the same. `manifest.json` is plain text. Compiler used for 0.1.0:
MSVC 14.44, SDK 10.0.26100.
