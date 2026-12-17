# Security

What WinCore may do to a computer, what it never does, and how each promise is kept. Where a promise has a test, the test
is named, so you can check it instead of believing it.

## Promises and how they are kept

| Promise | How | Checked by |
|---|---|---|
| No part of WinCore runs as administrator | The manifest of every program says `asInvoker`. WinCore lies in your user folder, where malware could have changed it, so none of its files ever asks for these rights. The three cases where Windows asks you are listed [below](#when-windows-asks-for-administrator-rights). | `ending_with_windows_own_tool` |
| No network use | There is no network code and no network library in the build. | `git grep -iE "winhttp\|wininet\|ws2_32\|WSAStartup" src CMakeLists.txt` finds nothing |
| Every change to Windows can be undone | The journal (`changes.json`) writes the old value down *before* a change is made. | `journal_*` tests, also after a crash in the middle |
| Removing WinCore removes only WinCore | Program files are deleted by the list of the release, settings by their names. Everything else in these folders stays. | `setup_install_and_remove`, `setup_removes_only_its_own_settings` |
| Undo never destroys somebody else's change | A value that is no longer what WinCore set is left alone and reported. | `journal_*` |
| Registry changes only for you | The journal can only write below `HKEY_CURRENT_USER`. | `journal_*` |
| Windows protections stay on | No code touches Defender, Memory Integrity, Secure Boot, the firewall, UAC, services, drivers or start-up (boot) settings. Security programs cannot be ended from WinCore. | `ending_a_program` |
| System folders cannot be deleted | Drives, Windows, Program Files and your user folders themselves are refused before anything starts. | `files_protected_places`, `files_names` |
| Nothing is deleted for good without Windows asking | Deleting always means the Recycle Bin. | `files_test.ps1` |
| Archives cannot write outside their folder | Names that are absolute, climb up with `..`, name a device or a hidden stream are left out. Ways that lead through links are refused. | `archive_hostile_names_stay_inside` |
| The "came from the internet" mark survives unpacking | It is copied to every unpacked file, so Windows still warns. | `archive_damage_and_mark` |
| Only signed updates are installed | See below. | `setup_*`; each check was also removed once to see the tests fail |

## When Windows asks for administrator rights

Only after you started one of these, and always with Windows' own question:

| You do this | What gets the rights |
|---|---|
| End a program that runs as administrator (Monitor) | Windows' own `taskkill.exe`, for this one program |
| Change something in a protected folder such as Program Files (Files) | Windows' own file operation, the same as in Explorer |
| Press `Ctrl+Shift+Enter` on a program (Search) | The program that you chose |

## Updates

WinCore never looks for updates. You choose a `.wcupdate` file, and then:

1. the signature (ECDSA P-256) over the list of files must fit the public key that was built into your copy,
2. names, sizes and the SHA-256 of every file must fit that list, and no extra file may be inside,
3. the version must be newer than the installed one,
4. WinCore asks you, and only then replaces itself,
5. the new version must be able to start, or the old one comes back by itself. "Go back one version" stays possible later.

A build without a public key refuses every update. That is how this source code builds until its owner makes a key pair:
`wincore-cli keygen <file>`. The secret half never belongs in the repository; `*.key` and `*.pem` are ignored by Git.

## What is stored, and where

| Where | What |
|---|---|
| `%LOCALAPPDATA%\WinCore\settings.json`, `backups\` | Settings, and the last ten versions of them |
| `%LOCALAPPDATA%\WinCore\changes.json` | The journal of changes to Windows |
| `%LOCALAPPDATA%\WinCore\search.idx` | Names, sizes and dates of your files. No contents. Other users of the computer cannot read your folder. |
| `%LOCALAPPDATA%\WinCore\opened\` | Files you opened straight out of an archive; cleaned up later |
| `%LOCALAPPDATA%\WinCore\logs\`, `crashes\` | Logs (under 1 MB) and crash details. File names can appear in them. |
| `%LOCALAPPDATA%\Programs\WinCore` | The programs; `WinCore.previous` is the version before the last update |
| `HKCU\...\Uninstall\WinCore`, Start menu folder | So that Windows can show and remove WinCore |

A diagnostic report leaves out the names of you, your computer and your user folder. It is a text file that you can read
before you give it to anyone.

## Protection inside the programs

- Libraries are loaded only from Windows' own System32, from the first moment on. A fake `dwmapi.dll` next to a program in your Downloads folder is ignored (`setup_ignores_planted_libraries`).
- Built with Control Flow Guard, shadow stacks (CET), DEP and address randomisation. A damaged heap ends the program.
- Programs talk over a pipe that only your own account on this computer can open.
- All files that come from outside (settings, themes, archives, updates, the saved index) are treated as hostile: sizes are
  limited, values are checked, and a damaged file leads to a message or a default, not to a crash.

## Windows functions that are not fully documented

| What | Why | When it disappears |
|---|---|---|
| The theme name `DarkMode_Explorer` | Dark scroll bars in lists | Scroll bars become light |
| Reading (never writing) `StartupApproved` in the registry | To show which startup programs Task Manager has switched off | They are shown as switched on |
| The window class `Shell_TrayWnd` | To notice whether Explorer runs | The bar covers windows instead of getting its own space |

Nothing is loaded into Explorer or any other program, and no system file is replaced.

## Known weak spots

- **No paid certificate.** Windows SmartScreen can warn when you start a downloaded copy. Compare the SHA-256 with
  `SHA256SUMS.txt`, or build it yourself.
- **Programs that already run as you** can change your WinCore settings and files, as they can with every program installed
  for one user. WinCore's signature check protects update packages, not a computer that is already infected.
- **libarchive, liblzma and zlib** read files from strangers. They are pinned to exact versions, so security fixes need a new
  WinCore build. [DEPENDENCIES.md](DEPENDENCIES.md) says how.
