// The list of files that make up one version of WinCore, with a SHA-256 for each, and signed update packages.
// An update is a ZIP with manifest.json, manifest.sig and the files. Nothing from it is used before all of it is checked.
#pragma once
#include "core/json.h"
#include <atomic>
namespace wc::setup {
struct File { std::wstring name; uint64_t size = 0; std::string sha256; };   // name: a plain path below the program folder
struct Manifest { std::wstring version; DWORD minBuild = 0; std::vector<File> files; };
std::string write(const Manifest& m);
Result<Manifest> read(std::string_view text);     // refuses unsafe names, doubles and lists without the main program
Result<Manifest> describe(const std::wstring& folder, const std::wstring& version);   // makes the list for a release
Result<Manifest> load(const std::wstring& folder);
Status verify(const std::wstring& folder, const Manifest& m, bool nothingElse);       // nothingElse: files that are not in the list are refused too
int compareVersions(std::wstring_view a, std::wstring_view b);   // negative: a is older
inline constexpr wchar_t kManifest[] = L"manifest.json", kSignature[] = L"manifest.sig", kMain[] = L"wincore.exe";

std::string updateKey();                          // the public key built into this program; empty: updates are refused
std::wstring fingerprint(const std::string& publicKey);   // short form for comparing by eye
Status makeUpdate(const std::wstring& folder, const std::wstring& file, const std::string& privateKey, const std::string& publicKey = {});   // with a public key: refuses when the two do not belong together
Result<Manifest> inspectUpdate(const std::wstring& file, const std::string& publicKey);   // the signature is good; the files are not checked yet
Result<Manifest> unpackUpdate(const std::wstring& file, const std::string& publicKey, const std::wstring& toNewFolder);   // signature, names, sizes and hashes are good
}
