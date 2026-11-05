// shittim-logon / macos / spine_io.h
//
// spine-cpp opens its own files through DefaultSpineExtension::_readFile, which on
// Windows is the ANSI-code-page fopen the Windows adapter had to correct (see
// adapter/pathio.h there). On macOS fopen takes a UTF-8 path directly and there is
// no code page, so the Windows correction has nothing to fix.
//
// What is still worth having is the strictness: the original does not check short
// reads or seek failures, and a truncated skeleton that loads as a whole one draws
// nothing while reporting success. This keeps the default allocator and adds those
// checks.

#pragma once

#include <spine/Extension.h>
#include <spine/SpineString.h>
#include <cstdio>

namespace sl {

class FileExtension : public spine::DefaultSpineExtension {
public:
	virtual ~FileExtension() {}

protected:
	virtual char *_readFile(const spine::String &path, int *length) override {
		*length = 0;
		if (!path.buffer()) return nullptr;

		FILE *file = fopen(path.buffer(), "rb");
		if (!file) return nullptr;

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
