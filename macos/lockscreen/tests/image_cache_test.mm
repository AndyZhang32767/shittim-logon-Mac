#include "engine.h"
#include "spine_io.h"
#include <cassert>
#include <fcntl.h>
#include <iostream>

spine::SpineExtension *spine::getDefaultExtension() { return new sl::FileExtension(); }

int main(int argc, char **argv) {
    assert(argc == 2);
    const std::string path = std::string(argv[1]) + "/page.png";
    sl::Image source;
    source.width = source.height = 8;
    source.rgba.resize(8*8*4, 255);
    sl::savePng(source, path);
    std::weak_ptr<sl::Image> lifetime;
    {
        engine::ImageTextureLoader first, second;
        spine::AtlasPage a("page"), b("page"), c("page");
        first.load(a, path.c_str());
        second.load(b, path.c_str());
        assert(a.texture == b.texture);
        assert(a.width == 8 && a.height == 8);
        lifetime = first.owned().front();
        {
            engine::ImageTextureLoader temporary;
            temporary.load(c, path.c_str());
            assert(c.texture == a.texture);
        }
        assert(static_cast<sl::Image *>(b.texture)->rgba[0] == 255);
        struct stat before{};
        assert(stat(path.c_str(), &before) == 0);
        for (size_t i=0; i<source.rgba.size(); i+=4) source.rgba[i] = 0;
        sl::savePng(source, path);
        timespec stamp[] = {before.st_atimespec, before.st_mtimespec};
        ++stamp[1].tv_sec;
        assert(utimensat(AT_FDCWD, path.c_str(), stamp, 0) == 0);
        engine::ImageTextureLoader changed;
        changed.load(c, path.c_str());
        assert(c.texture != a.texture);
        assert(static_cast<sl::Image *>(c.texture)->rgba[0] == 0);
        assert(static_cast<sl::Image *>(a.texture)->rgba[0] == 255);
    }
    assert(lifetime.expired()); // the cache must not retain all previously seen atlases
    std::remove(path.c_str());
    std::cout << "PASS decoded image sharing, file invalidation, independent lifetimes, release\n";
}
