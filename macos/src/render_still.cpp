// shittim-logon / macos / render_still.cpp
//
// Renders one frame of the Shittim Chest room to a PNG. The macOS port of
// adapter/render_still.cpp: the scene logic is unchanged (it is the same
// portable/ headers), and the platform code is ImageIO + CoreGraphics instead of
// WIC, and a FileExtension instead of the Windows wide-path extension.
//
// This is the stage-1 background: the room only. The character is the top layer of
// the live composition and does not belong in stills the lock screen draws the
// credential UI on top of.

#include "image.h"
#include "portable/raster.h"
#include "portable/scene.h"
#include "portable/scenes.h"

#include <spine/spine.h>
#include <spine/Extension.h>
#include <spine/SkeletonRenderer.h>

#include "spine_io.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace sl;

spine::SpineExtension *spine::getDefaultExtension() {
	return new sl::FileExtension();
}

namespace {

class ImageTextureLoader : public spine::TextureLoader {
public:
	void load(spine::AtlasPage &page, const spine::String &path) override {
		auto img = std::make_unique<Image>(loadPng(path.buffer()));
		page.width = img->width;
		page.height = img->height;
		std::printf("    page %-44s %d x %d\n", page.name.buffer(), img->width, img->height);
		page.texture = img.get();
		_owned.push_back(std::move(img));
	}
	void unload(void *) override {}

private:
	std::vector<std::unique_ptr<Image>> _owned;
};

Image toImage(const Target &t, float gain = 1.0f) {
	Image img;
	img.width = t.width;
	img.height = t.height;
	img.rgba.resize(size_t(t.width) * t.height * 4);
	for (size_t i = 0; i < img.rgba.size(); i++) {
		float v = t.rgba[i];
		if ((i & 3) != 3) v *= gain;
		v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
		img.rgba[i] = (uint8_t)(v * 255.0f + 0.5f);
	}
	return img;
}

const char *argValue(int argc, char **argv, const char *flag, const char *fallback) {
	for (int i = 1; i + 1 < argc; i++) if (std::strcmp(argv[i], flag) == 0) return argv[i + 1];
	return fallback;
}

} // namespace

int main(int argc, char **argv) {
	for (int i = 1; i < argc; i++) {
		if (std::strcmp(argv[i], "--list-scenes") != 0) continue;
		for (const scenes::Entryv &e : scenes::Table()) std::printf("%s\n", e.name);
		return 0;
	}

	const std::string assets = argValue(argc, argv, "--assets", "./assets");
	const std::string out = argValue(argc, argv, "--out", "./room.png");
	const int width = std::atoi(argValue(argc, argv, "--width", "1920"));
	const int height = std::atoi(argValue(argc, argv, "--height", "1080"));
	const int idle = std::atoi(argValue(argc, argv, "--idle", "1"));
	const float atTime = (float)std::atof(argValue(argc, argv, "--time", "2.0"));
	const char *companionArg = argValue(argc, argv, "--companion", "1");
	const int companion = (std::strcmp(companionArg, "1") == 0) ? 11 : std::atoi(companionArg);
	const bool character = std::strcmp(argValue(argc, argv, "--character", "0"), "1") == 0;
	const bool probe = std::strcmp(argValue(argc, argv, "--probe", "0"), "1") == 0;

	std::string base = argValue(argc, argv, "--room", "room_night");
	int idleN = idle;
	int compN = companion;
	float gain = 1.0f;

	const char *sceneArg = argValue(argc, argv, "--scene", "");
	if (sceneArg[0]) {
		const scenes::Resolved r = scenes::Resolve(sceneArg);
		if (!r.ok) {
			std::printf("FAILED: '%s' is not a scene this build has\n", sceneArg);
			return 1;
		}
		base = r.room;
		idleN = r.idle;
		compN = r.companion;
		gain = r.gain;
		std::printf("[0] scene %s -> room %s, Idle_%02d, companion %d, gain %.2f\n",
		            r.name.c_str(), r.room.c_str(), r.idle, r.companion, gain);
	}

	try {
		std::printf("[1] atlas\n");
		ImageTextureLoader loader;
		spine::Atlas atlas((assets + "/" + base + ".atlas").c_str(), &loader);
		if (atlas.getPages().size() == 0) throw std::runtime_error("atlas has no pages");

		std::printf("[2] skeleton\n");
		spine::AtlasAttachmentLoader attachmentLoader(&atlas);
		spine::SkeletonBinary binary(&attachmentLoader);
		spine::SkeletonData *data = binary.readSkeletonDataFile((assets + "/" + base + ".skel").c_str());
		if (!data) {
			const char *err = binary.getError().buffer();
			throw std::runtime_error(std::string("skeleton: ") + (err ? err : "unreadable"));
		}
		std::printf("    %d bones, %d slots, %d animations\n",
		            (int)data->getBones().size(), (int)data->getSlots().size(),
		            (int)data->getAnimations().size());

		spine::Skeleton skeleton(data);
		spine::AnimationStateData stateData(data);
		spine::AnimationState state(&stateData);

		std::printf("[3] tracks\n");
		char idleName[32];
		std::snprintf(idleName, sizeof(idleName), "Idle_%02d", idleN);
		scene::playIfPresent(state, *data, 0, "Idle_background_00", true);
		scene::playIfPresent(state, *data, 1, idleName, true);
		if (compN) {
			char nm[24];
			std::snprintf(nm, sizeof(nm), "Idle_%02d", compN);
			if (!scene::playIfPresent(state, *data, 4, nm, true))
				std::printf("    (no %s in this room)\n", nm);
		}

		std::printf("[4] posing at t=%.2fs\n", atTime);
		const float step = 1.0f / 60.0f;
		for (float t = 0.0f; t < atTime; t += step) {
			state.update(step);
			state.apply(skeleton);
			skeleton.update(step);
			skeleton.updateWorldTransform(spine::Physics_Update);
		}

		scene::Viewport sceneVp = scene::roomViewport(width, height);
		if (probe) {
			std::printf("[4b] slot classification\n");
			char compAnim[24] = "";
			if (compN) std::snprintf(compAnim, sizeof(compAnim), "Idle_%02d", compN);
			scene::describeClassification(skeleton, std::printf, &sceneVp, width, height, compAnim);
		}

		std::printf("[5] rasterising %d x %d\n", width, height);
		Target target;
		target.resize(width, height);
		target.clear(0.0f, 0.0f, 0.0f, 1.0f);

		spine::SkeletonRenderer renderer;
		if (character) {
			scene::drawSkeleton(target, skeleton, renderer, sceneVp);
		} else {
			scene::drawFiltered(target, skeleton, renderer, sceneVp, false);
		}

		std::printf("[6] writing %s\n", out.c_str());
		savePng(toImage(target, gain), out);

		delete data;
		std::printf("OK\n");
		return 0;
	} catch (const std::exception &e) {
		std::printf("FAILED: %s\n", e.what());
		return 1;
	}
}
