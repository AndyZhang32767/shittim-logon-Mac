// shittim-logon / render / pathio.h
//
// The rule this project needed and did not have: **a narrow string here is UTF-8.**
//
// Nothing enforced it, and two places quietly assumed different answers. image.h
// widens with CP_UTF8 before handing a path to WIC. spine-cpp's DefaultSpineExtension
// opens the same path with fopen, which is the process ANSI code page. Both were fed
// by `argv` from a narrow `main` -- and that is the ANSI code page too, because the
// CRT converts the wide command line before main is entered, whatever install.exe
// passed to CreateProcessW.
//
// So an install directory outside ASCII failed twice over, differently depending on
// the machine:
//
//   * ANSI code page cannot hold the name (any Chinese folder on an English Windows,
//     code page 1252): the conversion substitutes '?' and even the .atlas does not
//     open -- "atlas has no pages".
//   * ANSI code page can (a Chinese Windows, code page 936): fopen succeeds, the
//     skeleton loads, and then WIC fails on the atlas *pages*, because GBK bytes are
//     not valid UTF-8 -- "could not open <path>.png".
//
// Same defect, two symptoms, and the installer reported both as
// "全部背景渲染失败，assets 目录可能不完整" -- which sent people looking for missing
// files that were all present. See docs/known-risks.md R62.
//
// This header supplies two of the three boundaries:
//
//   Utf8Args     argv, re-read from the wide command line and encoded as UTF-8,
//                instead of whatever the CRT's ANSI conversion left behind.
//   widenUtf8    UTF-8 back to wide, for the Windows call that opens the file.
//   narrowUtf8   the other direction, for wide paths entering narrow code.
//
// spine_io.h supplies the third: spine's own file reads. Together they make the rule
// true rather than assumed.

#pragma once

// NOMINMAX before windows.h -- see the same note in image.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")

namespace sl {

// UTF-8 -> wide.
//
// No MB_ERR_INVALID_CHARS: invalid input becomes U+FFFD rather than an error, which
// is the right failure here. The caller is about to open the path and will find out
// from the filesystem, with the mangled name in the message -- and a mangled name in
// a message is what told us where to look in the first place.
inline std::wstring widenUtf8(const std::string &s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// Wide -> UTF-8.
inline std::string narrowUtf8(const std::wstring &w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// A narrow main's argv, in UTF-8.
//
// Declare one at the top of main and take argc/argv from it. The wide command line is
// still there for the asking -- GetCommandLineW returns what the parent actually
// passed -- so nothing is recovered from the damaged narrow copy; it is simply not
// used.
//
// Why not wmain: these programs are narrow all the way down, from the flag parsing
// through to the std::string paths spine and WIC are handed. Converting argv at the
// door leaves every line below it unchanged, and the alternative -- a wide main and a
// conversion at each use -- is the same conversion done in more places, each of which
// can be forgotten.
//
// Why not an activeCodePage=UTF-8 manifest, which would also make argv UTF-8: it
// changes every narrow Windows and CRT call in the process at once, including ones
// this code does not own, and it does so only on Windows 10 1903 and later. This is
// three lines and depends on nothing.
//
// The storage lives here, so this must outlive the last use of argv -- one on main's
// stack is right.
class Utf8Args {
public:
    Utf8Args(int fallbackArgc, char **fallbackArgv) {
        int n = 0;
        wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &n);
        if (!wide || n <= 0) {
            // Nothing to re-read. Keep what the CRT gave us: a damaged argv is still
            // better than none, and every ASCII flag in it is intact.
            if (wide) LocalFree(wide);
            _argc = fallbackArgc;
            _argv = fallbackArgv;
            return;
        }
        // Reserved before filling, because the pointers below point into these
        // strings: a reallocation half way through would leave argv dangling.
        _storage.reserve((size_t)n);
        for (int i = 0; i < n; i++) _storage.push_back(narrowUtf8(wide[i]));
        LocalFree(wide);

        _pointers.reserve((size_t)n + 1);
        for (std::string &s : _storage) _pointers.push_back(&s[0]);
        _pointers.push_back(nullptr);   // argv[argc] is null, as the CRT's is
        _argc = n;
        _argv = _pointers.data();
    }

    Utf8Args(const Utf8Args &) = delete;
    Utf8Args &operator=(const Utf8Args &) = delete;

    int argc() const { return _argc; }
    char **argv() const { return _argv; }

private:
    std::vector<std::string> _storage;
    std::vector<char *> _pointers;
    int _argc = 0;
    char **_argv = nullptr;
};

} // namespace sl
