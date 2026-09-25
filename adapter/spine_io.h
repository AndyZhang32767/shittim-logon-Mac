// shittim-logon / render / spine_io.h
//
// spine-cpp opens its own files, and DefaultSpineExtension opens them with fopen.
//
// fopen takes a narrow path and interprets it in the process ANSI code page, which is
// the one assumption pathio.h exists to remove. Everything else in these programs had
// already been made to agree that a narrow string is UTF-8; this is the last place
// that did not, and it is not ours to edit -- the vendored runtime is pinned by
// SHA-256 in render/vendor/spine-cpp/PROVENANCE.txt and patching it locally would
// make that pin a lie.
//
// spine provides the seam instead: getDefaultExtension() is the host's to implement,
// and _readFile is virtual. So the whole of the change is this one override, and the
// vendored bytes stay exactly what the provenance file says they are.
//
// Every binary that links spine defines getDefaultExtension(). They all return this
// now:
//
//     spine::SpineExtension *spine::getDefaultExtension() {
//         return new sl::WidePathExtension();
//     }
//
// Include this header after <spine/spine.h> or Extension.h.

#pragma once

// SpineString.h as well as Extension.h: the latter only forward-declares
// spine::String, and _readFile has to call buffer() on one. Including both means this
// header stands on its own wherever it lands in an include order.
#include <spine/Extension.h>
#include <spine/SpineString.h>
#include <cstdio>

#include "pathio.h"

namespace sl {

class WidePathExtension : public spine::DefaultSpineExtension {
public:
    virtual ~WidePathExtension() {}

protected:
    // Deliberately the same shape as DefaultSpineExtension::_readFile -- same
    // allocator, same "return null and leave *length at zero" contract -- with the
    // one difference that the path is widened from UTF-8 and opened through _wfopen.
    //
    // The short reads and the seek failures are checked where the original does not.
    // Not from tidiness: a truncated skeleton read as a whole one is the failure this
    // project keeps meeting, where something loads, reports success, and draws
    // nothing.
    virtual char *_readFile(const spine::String &path, int *length) override {
        *length = 0;
        if (!path.buffer()) return nullptr;

        const std::wstring wide = widenUtf8(path.buffer());
        if (wide.empty()) return nullptr;

        FILE *file = nullptr;
        if (_wfopen_s(&file, wide.c_str(), L"rb") != 0 || !file) return nullptr;

        if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return nullptr; }
        const long size = ftell(file);
        if (size < 0) { fclose(file); return nullptr; }
        rewind(file);

        char *data = spine::SpineExtension::alloc<char>((size_t)size, __FILE__, __LINE__);
        if (!data) { fclose(file); return nullptr; }

        const size_t got = fread(data, 1, (size_t)size, file);
        fclose(file);
        if (got != (size_t)size) {
            spine::SpineExtension::free(data, __FILE__, __LINE__);
            return nullptr;
        }

        *length = (int)size;
        return data;
    }
};

} // namespace sl
