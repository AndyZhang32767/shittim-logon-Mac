// shittim-logon / macos / engine.h
//
// One loaded scene, posed and ready to be drawn: atlas, skeleton, animation state,
// and the track layout the playbook specifies. Both the still renderer and the live
// lock-screen saver drive this, so the frames the saver shows are produced by the
// same code that baked the stills someone inspected.
//
// The track layout is the Windows build's, unchanged: Idle_background_00 loops on
// track 0, the room's occupant on track 1, and a companion (where a scene has one)
// on track 4.

#pragma once

#include "image.h"
#include "portable/raster.h"
#include "portable/scene.h"
#include "portable/scenes.h"

#include <spine/spine.h>
#include <spine/Extension.h>
#include <spine/SkeletonRenderer.h>

#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>

namespace engine {

class ImageTextureLoader : public spine::TextureLoader {
public:
	void load(spine::AtlasPage &page, const spine::String &path) override {
		_owned.push_back(sharedImage(path.buffer()));
		sl::Image *img = _owned.back().get();
		page.width = img->width;
		page.height = img->height;
		page.texture = img;
	}
	void unload(void *) override {}

	// Concurrent wallpaper surfaces share immutable decoded pages, while retaining
	// independent skeletons, poses and GPU renderers. The atlas stores a raw pointer;
	// each loader keeps its pages alive until its atlas has been destroyed.
	const std::vector<std::shared_ptr<sl::Image>> &owned() const { return _owned; }

private:
	static std::shared_ptr<sl::Image> sharedImage(const std::string &path) {
		struct Entry {
			off_t size;
			timespec modified;
			std::weak_ptr<sl::Image> image;
		};
		static std::mutex mutex;
		static std::unordered_map<std::string, Entry> pages;
		struct stat info{};
		if (stat(path.c_str(), &info) != 0) throw std::runtime_error("could not stat " + path);
		std::lock_guard<std::mutex> guard(mutex);
		for (auto i = pages.begin(); i != pages.end();) {
			if (i->second.image.expired()) i = pages.erase(i); else ++i;
		}
		auto found = pages.find(path);
		if (found != pages.end() && found->second.size == info.st_size &&
		    found->second.modified.tv_sec == info.st_mtimespec.tv_sec &&
		    found->second.modified.tv_nsec == info.st_mtimespec.tv_nsec) {
			if (auto image = found->second.image.lock()) return image;
		}
		auto image = std::make_shared<sl::Image>(sl::loadPng(path));
		pages[path] = {info.st_size, info.st_mtimespec, image};
		return image;
	}
	std::vector<std::shared_ptr<sl::Image>> _owned;
};

// Member order is load-bearing: the atlas stores raw pointers into the loader's
// images and its regions are referenced by the skeleton's attachments, so loader and
// atlas both have to outlive `data`.
struct Scene {
	explicit Scene(const std::string &assets, const scenes::Resolved &r, float posSeconds = 1.0f,
	               int width = 1920, int height = 1080) {
		// A failed atlas load used to leak because make_unique had not assigned `atlas`
		// when the loader threw. Construct into a raw owner first, and free it on failure.
		spine::Atlas *rawAtlas = new spine::Atlas((assets + "/" + r.room + ".atlas").c_str(), &loader);
		atlas.reset(rawAtlas);
		if (atlas->getPages().size() == 0) throw std::runtime_error("atlas has no pages");

		atlasLoader = std::make_unique<spine::AtlasAttachmentLoader>(atlas.get());
		binary = std::make_unique<spine::SkeletonBinary>(atlasLoader.get());
		data = binary->readSkeletonDataFile((assets + "/" + r.room + ".skel").c_str());
		if (!data) {
			// spine's readSkin returns NULL without calling setError on some corrupt
			// inputs, so getError().buffer() can be nullptr; concatenating it crashes on
			// strlen(nullptr). Build the message defensively.
			const char *err = binary->getError().buffer();
			throw std::runtime_error(std::string("skeleton: ") + (err ? err : "unreadable"));
		}

		skeleton = std::make_unique<spine::Skeleton>(data);
		stateData = std::make_unique<spine::AnimationStateData>(data);
		state = std::make_unique<spine::AnimationState>(stateData.get());

		char idleName[32];
		std::snprintf(idleName, sizeof(idleName), "Idle_%02d", r.idle);
		scene::playIfPresent(*state, *data, 0, "Idle_background_00", true);
		scene::playIfPresent(*state, *data, 1, idleName, true);
		if (r.companion) {
			char nm[24];
			std::snprintf(nm, sizeof(nm), "Idle_%02d", r.companion);
			scene::playIfPresent(*state, *data, 4, nm, true);
		}

		const float step = 1.0f / 60.0f;
		for (float t = 0.0f; t < posSeconds; t += step) advance(step);

		vp = scene::roomViewport(width, height);
		gain = r.gain;
	}

	~Scene() {
		// Teardown in the reverse of construction, explicitly, because the skeleton and
		// the animation state hold a `SkeletonData *` and SkeletonData's destructor frees
		// the BoneData/SlotData/Animation objects those still point at. Implicit member
		// destruction would run `data`'s users first only by accident of declaration
		// order; naming the order makes it independent of that.
		state.reset();
		stateData.reset();
		skeleton.reset();
		delete data;
		data = nullptr;
		binary.reset();
		atlasLoader.reset();
		atlas.reset();
		// `loader` is last: the atlas's regions hold pointers into its Images.
	}
	Scene(const Scene &) = delete;
	Scene &operator=(const Scene &) = delete;

	void advance(float dt) {
		state->update(dt);
		state->apply(*skeleton);
		skeleton->update(dt);
		skeleton->updateWorldTransform(spine::Physics_Update);
	}

	void render() { commands = renderer.render(*skeleton); }
	bool playWakeAnimation() {
		auto *track = state->getCurrent(1);
		if (!track || !track->getAnimation()) return false;
		const std::string idle(track->getAnimation()->getName().buffer());
		if (idle.find("_Touch_") != std::string::npos) return false;
		auto *wake = data->findAnimation((idle + "_Touch_A").c_str());
		if (!wake) return false;
		// These reactions key only part of the pose; Idle must continue to supply
		// the body attachments. Track 4 remains available to the companion.
		state->setAnimation(2, wake, false);
		state->addEmptyAnimation(2, 0.1f, 0);
		return true;
	}

	ImageTextureLoader loader;
	std::unique_ptr<spine::Atlas> atlas;
	std::unique_ptr<spine::AtlasAttachmentLoader> atlasLoader;
	std::unique_ptr<spine::SkeletonBinary> binary;
	spine::SkeletonData *data = nullptr;
	std::unique_ptr<spine::Skeleton> skeleton;
	std::unique_ptr<spine::AnimationStateData> stateData;
	std::unique_ptr<spine::AnimationState> state;
	spine::SkeletonRenderer renderer;
	spine::RenderCommand *commands = nullptr;
	scene::Viewport vp;
	// The scene's own brightness from the table (day rooms sit at 0.95). The stills apply
	// it in render_still; the live path must use the same number, or the handover between
	// a baked still and the live scene steps 5% in brightness. Exposed so a caller that has
	// no shader-side gain (the lock-screen presenter) can scale commands itself.
	float gain = 1.0f;
};

} // namespace engine
