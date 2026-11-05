# shittim-logon / macos / Makefile
#
# Builds the two products of the port:
#
#   build/render_still          one frame of a scene to a PNG (the stage-1 still)
#   build/ShittimLogon.saver    the live lock-screen screen saver bundle
#
# and the two checks:
#
#   build/metal_check           Metal vs software, pixel for pixel
#   build/saver_test            hosts the saver in a window, no lock needed
#
# Run `make spine` before the first build; generated static libraries are not tracked.

CXX      ?= clang++
ARCH     := $(shell uname -m)
SPINE    := third_party/spine-cpp
SPINELIB := lib/$(ARCH)/libspine-cpp.a
INCLUDES := -I$(SPINE)/include -Isrc
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter
FRAMEWORKS := -framework CoreGraphics -framework ImageIO -framework CoreFoundation
METALFW    := -framework Metal -framework QuartzCore -framework AppKit -framework Foundation

SAVER_BUNDLE := build/ShittimLogon.saver
SAVER_BIN    := $(SAVER_BUNDLE)/Contents/MacOS/ShittimLogonSaver

.PHONY: all clean spine still saver checks install uninstall

all: still saver checks

# ---------------------------------------------------------------- the runtime

spine:
	@mkdir -p lib/obj lib/$(ARCH)
	@for f in $(SPINE)/src/spine/*.cpp; do \
	  b=$$(basename $$f .cpp); \
	  $(CXX) $(CXXFLAGS) -I$(SPINE)/include -c $$f -o lib/obj/$$b.o || exit 1; \
	done
	@ar rcs $(SPINELIB) lib/obj/*.o
	@echo "built $(SPINELIB)"

# ---------------------------------------------------------------- the still

still: build/render_still
build/render_still: src/render_still.cpp src/image.h src/spine_io.h src/portable/*.h $(SPINELIB)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(INCLUDES) src/render_still.cpp $(SPINELIB) \
	  $(FRAMEWORKS) -o $@

# ---------------------------------------------------------------- the saver

saver: $(SAVER_BIN)
$(SAVER_BIN): src/saver/ShittimLogonSaver.mm src/saver/Info.plist src/engine.h \
              src/metal_renderer.h src/sprite_renderer.h src/clock.h src/image.h \
              src/spine_io.h src/portable/*.h $(SPINELIB)
	@mkdir -p $(SAVER_BUNDLE)/Contents/MacOS $(SAVER_BUNDLE)/Contents/Resources
	$(CXX) -bundle $(CXXFLAGS) -fobjc-arc $(INCLUDES) src/saver/ShittimLogonSaver.mm \
	  $(SPINELIB) -framework ScreenSaver $(METALFW) $(FRAMEWORKS) -o $@
	@cp src/saver/Info.plist $(SAVER_BUNDLE)/Contents/Info.plist
	@echo "built $(SAVER_BUNDLE)"

# ---------------------------------------------------------------- checks

checks: build/metal_check build/saver_test build/render_clock build/saver_shot
build/metal_check: tools/metal_check.mm src/engine.h src/metal_renderer.h src/image.h \
                   src/spine_io.h src/portable/*.h $(SPINELIB)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INCLUDES) tools/metal_check.mm $(SPINELIB) \
	  -framework Metal $(METALFW) $(FRAMEWORKS) -o $@

# Renders a whole frame -- room plus clock and date -- offscreen, the way the saver
# draws it. The check that does not need a lock.
build/render_clock: tools/render_clock.mm src/engine.h src/metal_renderer.h \
                    src/sprite_renderer.h src/clock.h src/image.h src/spine_io.h \
                    src/portable/*.h $(SPINELIB)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INCLUDES) tools/render_clock.mm $(SPINELIB) \
	  -framework Metal $(METALFW) -framework CoreText $(FRAMEWORKS) -o $@

# Hosts the installed .saver, runs it, and reads the frame back out of its own
# CAMetalLayer. Works while the screen is locked, where a window-server screenshot
# shows only the lock screen.
build/saver_shot: tools/saver_shot.mm src/image.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc $(INCLUDES) tools/saver_shot.mm \
	  -framework ScreenSaver $(METALFW) $(FRAMEWORKS) -o $@

build/saver_test: tools/saver_test.mm
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -fobjc-arc tools/saver_test.mm \
	  -framework ScreenSaver $(METALFW) -o $@

# ---------------------------------------------------------------- install

install: saver
	@./scripts/install.sh

uninstall:
	@./scripts/uninstall.sh

clean:
	rm -rf build
