# Dependencies

WinCore uses three libraries, built from source into the programs. Nothing has to be installed next to it.

| Library | Version | Used for | Licence |
|---|---|---|---|
| [libarchive](https://github.com/libarchive/libarchive) | 3.8.11 | Reading and writing ZIP and 7z | BSD 2-clause |
| [liblzma (XZ Utils)](https://github.com/tukaani-project/xz) | 5.8.5 | The compression inside 7z | 0BSD |
| [zlib](https://github.com/madler/zlib) | 1.4 | The compression inside ZIP | zlib |

Only for building: CMake 4.5.1 (downloaded by the script), Visual Studio 2022 Build Tools with the C++ workload and a Windows SDK.

Everything else comes with Windows: Direct2D, DirectWrite, the shell, the crypto functions (bcrypt), performance counters.
The file index is our own code instead of SQLite: it only has to find names quickly in memory, and that needs one array and
a text block, not a database.

## How downloads are checked

`scripts\get-deps.ps1` downloads four files. Their addresses, versions and SHA-256 values are in `scripts\env.ps1`. A file
that does not fit its SHA-256 is deleted and never used. The downloads stay in `.tools\downloads`, so later builds work
without the internet. To build on a computer without internet, copy that folder there first.

## Changing a version

1. Download the new version from the project's own page and check its signature there.
2. Put the new name, address and SHA-256 into `scripts\env.ps1`, and the version into `get-deps.ps1`, `build.ps1` and `package.ps1`.
3. Delete `.tools\deps` and run `scripts\test.ps1`.

Unused parts of libarchive (other compressions, encryption, XML, command line tools) are switched off: less code that
could have a fault.
