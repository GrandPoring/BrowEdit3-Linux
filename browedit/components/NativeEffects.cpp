#include "NativeEffects.h"

#include <browedit/util/FileIO.h>
#include <browedit/util/Sprite.h>
#include <browedit/util/Util.h>

#include <json.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>

// Measured against RagEffects.dll with tools/effects-capture (torch 47 from three cameras):
// sprites face the camera, a sprite pixel is 0.1418 world units, and the DLL's queue for
// them is one alpha-blended queue of 4-vertex commands.
namespace native_effects
{
	namespace
	{
		using json = nlohmann::json;
		constexpr float WorldPerSpritePixel = 0.1418f;
		constexpr int FramesPerSecond = 60;

		struct Part
		{
			enum class Type { Sprite } type = Type::Sprite;
			std::string file;      // game encoding, without data\ and extension: sprite\...\torch_01
			int action = 0;
			float lift = 0;        // world units above the effect's position
			float scale = 1;
		};
		struct Definition
		{
			int lifetime = 100;    // frames between launches (GetDefaultLifetime)
			int duration = 0;      // frames an instance lives; 0: one loop of its longest animation
			std::vector<Part> parts;
		};

		struct Sprite
		{
			bool loaded = false;
			util::SprFile spr;
			util::ActFile act;
			std::map<std::pair<int, int>, int> textures;   // (type, image) -> texture id from the game mode
		};

		struct Instance
		{
			int uid = 0;
			int effectId = 0;
			glm::vec3 position{ 0 };
			long long startFrame = 0;
			const Definition* definition = nullptr;
		};

		struct GameMode
		{
			RagEffects::GameModeCallbacks* callbacks = nullptr;
			glm::vec3 centre{ 0 };
			glm::mat4 viewProjection{ 1 };
			int viewport[2] = { 1, 1 };
			std::vector<Instance> instances;
			std::map<std::string, std::unique_ptr<Sprite>> sprites;
		};

		struct Engine
		{
			std::map<int, Definition> definitions;
			RagEffects::EngineCallbacks* engine = nullptr;
			std::map<std::intptr_t, GameMode> gameModes;
			std::intptr_t active = 0;
			long long frame = 0;
			bool manualClock = false;
			std::chrono::steady_clock::time_point clockStart = std::chrono::steady_clock::now();
			long long framesTaken = 0;
			int pending = 0;   // manual clock: frames stepped by hand, taken by the next ON_PROGRESS
		};
		Engine* engine = nullptr;

		GameMode* activeMode()
		{
			auto it = engine->gameModes.find(engine->active);
			return it == engine->gameModes.end() ? nullptr : &it->second;
		}

		std::vector<uint8_t> readFile(const std::string& path)
		{
			std::vector<uint8_t> data;
			if (!engine->engine || !engine->engine->GetData)
				return data;
			uint32_t size = 0;
			uint8_t* bytes = engine->engine->GetData(0, path.c_str(), &size);
			if (bytes)
			{
				data.assign(bytes, bytes + size);
				if (engine->engine->FreeData)
					engine->engine->FreeData(bytes);
			}
			return data;
		}

		Sprite& sprite(GameMode& mode, const std::string& file)
		{
			auto& slot = mode.sprites[file];
			if (!slot)
			{
				slot = std::make_unique<Sprite>();
				std::string error;
				auto spr = readFile(file + ".spr"), act = readFile(file + ".act");
				slot->loaded = !spr.empty() && !act.empty() && slot->spr.load(spr, error) && slot->act.load(act, error);
				if (!slot->loaded)
					std::cerr << "Native effects: can't read " << util::gameToUtf8(file) << " (" << (error.empty() ? "missing" : error) << ")" << std::endl;
			}
			return *slot;
		}

		int texture(GameMode& mode, Sprite& s, int image, int type)
		{
			auto key = std::make_pair(type, image);
			auto it = s.textures.find(key);
			if (it != s.textures.end())
				return it->second;
			int id = -1;
			const util::SprFile::Image* img = s.spr.image(image, type);
			if (img && mode.callbacks && mode.callbacks->CreateSpriteTexture && img->width > 0 && img->height > 0)
			{
				if (img->rgba)
				{
					// The editor's callback takes BGRA without a palette.
					std::vector<uint8_t> bgra(img->pixels);
					for (size_t i = 0; i + 3 < bgra.size(); i += 4)
						std::swap(bgra[i], bgra[i + 2]);
					id = mode.callbacks->CreateSpriteTexture(nullptr, img->width, img->height, int(bgra.size()), bgra.data());
				}
				else if (s.spr.palette.size() == 1024)
				{
					std::vector<uint8_t> palette(s.spr.palette), pixels(img->pixels);   // the callback writes to the palette
					id = mode.callbacks->CreateSpriteTexture(palette.data(), img->width, img->height, int(pixels.size()), pixels.data());
				}
			}
			s.textures[key] = id;
			return id;
		}

		// Frames one loop of a sprite part's animation takes.
		int animationFrames(GameMode& mode, const Part& part)
		{
			Sprite& s = sprite(mode, part.file);
			if (!s.loaded || s.act.actions.empty())
				return 0;
			const auto& action = s.act.actions[std::min<size_t>(part.action, s.act.actions.size() - 1)];
			float msPerFrame = std::max(1.0f, action.delay * 25.0f);
			return int(std::ceil(action.frames.size() * msPerFrame * FramesPerSecond / 1000.0f));
		}

		struct Queue
		{
			std::vector<RagEffects::RenderCommandData> commands;
			std::vector<RagEffects::RenderVertex> vertices;
		};

		uint32_t argb(const uint8_t rgba[4])
		{
			return (uint32_t(rgba[3]) << 24) | (uint32_t(rgba[0]) << 16) | (uint32_t(rgba[1]) << 8) | rgba[2];
		}

		void drawSprite(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			Sprite& s = sprite(mode, part.file);
			if (!s.loaded || s.act.actions.empty())
				return;
			const auto& action = s.act.actions[std::min<size_t>(part.action, s.act.actions.size() - 1)];
			if (action.frames.empty())
				return;
			float msPerFrame = std::max(1.0f, action.delay * 25.0f);
			size_t frameIndex = size_t(age * 1000.0f / FramesPerSecond / msPerFrame) % action.frames.size();
			const auto& frame = action.frames[frameIndex];

			// The effect's place as RagEffects.dll takes it: RSW position around the map's centre,
			// y down; the matrix the editor sends flips y back.
			glm::vec4 world(mode.centre.x + instance.position.x, instance.position.y - part.lift, mode.centre.z - instance.position.z, 1);
			glm::vec4 clip = mode.viewProjection * world;
			if (clip.w <= 0.1f)
				return;   // behind the camera
			float halfW = mode.viewport[0] / 2.0f, halfH = mode.viewport[1] / 2.0f;
			float sx = (clip.x / clip.w + 1) * halfW, sy = (1 - clip.y / clip.w) * halfH;
			float sz = (clip.z / clip.w + 1) / 2, rhw = 1 / clip.w;
			// Screen pixels per world unit at this depth, from the projection's vertical scale.
			float pixelsPerUnit = mode.viewProjection[1][1] != 0 ? std::abs(glm::length(glm::vec3(mode.viewProjection[0][1], mode.viewProjection[1][1], mode.viewProjection[2][1]))) * halfH / clip.w : 0;
			float pixelsPerSpritePixel = pixelsPerUnit * WorldPerSpritePixel * part.scale;

			// The DLL lists a frame's layers last first.
			for (auto it = frame.layers.rbegin(); it != frame.layers.rend(); ++it)
			{
				const auto& layer = *it;
				const util::SprFile::Image* img = s.spr.image(layer.image, layer.imageType);
				if (!img)
					continue;
				int tex = texture(mode, s, layer.image, layer.imageType);
				if (tex < 0)
					continue;
				float w = float(layer.width > 0 ? layer.width : img->width) * layer.scaleX;
				float h = float(layer.height > 0 ? layer.height : img->height) * layer.scaleY;
				float cx = sx + layer.x * pixelsPerSpritePixel, cy = sy + layer.y * pixelsPerSpritePixel;
				float hw = w / 2 * pixelsPerSpritePixel, hh = h / 2 * pixelsPerSpritePixel;
				float a = glm::radians(float(layer.rotation)), c = std::cos(a), sn = std::sin(a);
				float u0 = layer.mirror ? 1.0f : 0.0f, u1 = 1 - u0;
				const float corners[4][4] = { { -hw, -hh, u0, 0 }, { -hw, hh, u0, 1 }, { hw, hh, u1, 1 }, { hw, -hh, u1, 0 } };
				uint32_t color = argb(layer.color);
				for (const auto& k : corners)
				{
					RagEffects::RenderVertex v{};
					v.x = cx + k[0] * c - k[1] * sn;
					v.y = cy + k[0] * sn + k[1] * c;
					v.z = sz;
					v.rhw = rhw;
					v.diffuse = color;
					v.specular = 0;
					v.u = k[2];
					v.v = k[3];
					queue.vertices.push_back(v);
				}
				RagEffects::RenderCommandData command{};
				command.vertexCount = 4;
				command.depthFlags = 1;
				command.sourceBlend = 5;        // D3DBLEND_SRCALPHA
				command.destinationBlend = 6;   // D3DBLEND_INVSRCALPHA
				command.textureId = uint32_t(tex);
				command.primitiveType = 5;
				queue.commands.push_back(command);
			}
		}

		int instanceDuration(GameMode& mode, const Instance& instance)
		{
			if (instance.definition->duration > 0)
				return instance.definition->duration;
			int longest = 0;
			for (const auto& part : instance.definition->parts)
				longest = std::max(longest, animationFrames(mode, part));
			return std::max(longest, instance.definition->lifetime);
		}

		void render()
		{
			GameMode* mode = activeMode();
			if (!mode || !mode->callbacks || !mode->callbacks->RenderCompleted)
				return;
			Queue queue;
			for (auto it = mode->instances.begin(); it != mode->instances.end();)
			{
				long long age = engine->frame - it->startFrame;
				if (age > instanceDuration(*mode, *it))
				{
					it = mode->instances.erase(it);
					continue;
				}
				for (const auto& part : it->definition->parts)
					if (part.type == Part::Type::Sprite)
						drawSprite(*mode, *it, part, age, queue);
				++it;
			}
			if (queue.commands.empty())
				return;
			RagEffects::RenderQueue header{};
			header.type = 60;
			header.flags = RagEffects::SrcAlpha_OneMinusSrcAlpha | RagEffects::AlphaBlend;
			header.discardValue = 1.0f / 255.0f;
			header.comparisonFunc = 0;
			header.commandCount = uint32_t(queue.commands.size());
			header.numVertices = uint32_t(queue.vertices.size());
			mode->callbacks->RenderCompleted(&header, queue.commands.data(), queue.vertices.data());
		}

		// One frame step when a 60th of a second has passed since the last, as RagEffects.dll
		// does: a slow editor slows the effects down rather than skipping, so the renderer's
		// own frame count (it relaunches effects by it) stays in step with the instances.
		int takeFrames()
		{
			if (engine->manualClock)
			{
				int frames = engine->pending;
				engine->pending = 0;
				return frames;
			}
			auto elapsed = std::chrono::steady_clock::now() - engine->clockStart;
			long long due = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() * FramesPerSecond / 1000;
			if (due <= engine->framesTaken)
				return 0;
			engine->framesTaken = due;
			return 1;
		}

		std::intptr_t idAt(void* message)
		{
			std::intptr_t id = 0;
			if (message)
				std::memcpy(&id, message, sizeof(id));
			return id;
		}

		bool sendCommand(int command, void* message)
		{
			switch (command)
			{
			case RagEffects::C_INIT:
				return true;
			case RagEffects::C_CREATE_GAMEMODE:
				engine->gameModes[idAt(message)];
				return true;
			case RagEffects::C_SET_ACTIVE_GAMEMODE:
				engine->active = idAt(message);
				return true;
			case RagEffects::C_DESTROY_GAMEMODE:
				engine->gameModes.erase(idAt(message));
				return true;
			}
			GameMode* mode = activeMode();
			if (!mode)
				return false;
			switch (command)
			{
			case RagEffects::C_SET_BROWEDIT_CENTER:
				if (message)
					std::memcpy(glm::value_ptr(mode->centre), message, sizeof(float) * 3);
				return true;
			case RagEffects::C_SET_VIEW_PROJECTION_MAT:
				if (message)
					std::memcpy(glm::value_ptr(mode->viewProjection), message, sizeof(float) * 16);
				return true;
			case RagEffects::C_SET_VIEWPORT_SIZE:
				if (message)
					std::memcpy(mode->viewport, message, sizeof(int) * 2);
				return true;
			case RagEffects::C_SET_CAMERA_DATA:
				return true;
			case RagEffects::C_ON_PROGRESS: {
				int frames = takeFrames();
				engine->frame += frames;
				return frames > 0;
			}
			case RagEffects::C_DESTROY_OBJECT: {
				int uid = message ? *static_cast<int*>(message) : 0;
				std::erase_if(mode->instances, [uid](const Instance& i) { return i.uid == uid; });
				return true;
			}
			case RagEffects::C_UPDATE_OBJECT_POS: {
				if (!message)
					return false;
				RagEffects::UpdatePositionCmd cmd;
				std::memcpy(&cmd, message, sizeof(cmd));
				for (auto& i : mode->instances)
					if (i.uid == int(cmd.id))
						i.position = cmd.position;
				return true;
			}
			case RagEffects::C_CLEAR_WORLD:
				mode->instances.clear();
				return true;
			case RagEffects::C_RENDER:
				render();
				return true;
			}
			return false;
		}

		void launchEffect(int effectId, int uid, glm::vec3 position, float*)
		{
			GameMode* mode = activeMode();
			auto it = engine->definitions.find(effectId);
			if (!mode || it == engine->definitions.end())
				return;
			Instance instance;
			instance.uid = uid;
			instance.effectId = effectId;
			instance.position = position;
			instance.startFrame = engine->frame;
			instance.definition = &it->second;
			mode->instances.push_back(instance);
		}

		int getObjectCount()
		{
			GameMode* mode = activeMode();
			return mode ? int(mode->instances.size()) : 0;
		}

		int getDefaultLifetime(int effectId)
		{
			auto it = engine->definitions.find(effectId);
			return it == engine->definitions.end() ? 100 : it->second.lifetime;
		}

		void registerEngineCallbacks(RagEffects::EngineCallbacks* callbacks) { engine->engine = callbacks; }

		void registerGameModeCallbacks(RagEffects::GameModeCallbacks* callbacks)
		{
			if (GameMode* mode = activeMode())
				mode->callbacks = callbacks;
		}

		int getResourceNames(unsigned char*) { return 0; }

		bool loadDefinitions(const std::string& file)
		{
			json j;
			try
			{
				j = util::FileIO::getJson(file);
			}
			catch (...)
			{
			}
			if (!j.is_object())
				try
				{
					std::ifstream in(file);
					if (in)
						j = json::parse(in);
				}
				catch (...)
				{
				}
			if (!j.is_object() || !j.contains("effects") || !j["effects"].is_object())
			{
				std::cerr << "Native effects: can't read " << file << std::endl;
				return false;
			}
			for (auto& [key, value] : j["effects"].items())
			{
				Definition d;
				d.lifetime = value.value("lifetime", 100);
				d.duration = value.value("duration", 0);
				for (auto& p : value.value("parts", json::array()))
				{
					Part part;
					std::string type = p.value("type", "");
					if (type != "sprite")
						continue;
					part.type = Part::Type::Sprite;
					part.file = util::utf8ToGame(p.value("file", ""));
					part.action = p.value("action", 0);
					part.lift = p.value("lift", 0.0f);
					part.scale = p.value("scale", 1.0f);
					d.parts.push_back(part);
				}
				engine->definitions[std::stoi(key)] = d;
			}
			return true;
		}
	}

	bool load(const std::string& definitionsFile)
	{
		reset();
		engine = new Engine();
		if (!loadDefinitions(definitionsFile))
		{
			delete engine;
			engine = nullptr;
			return false;
		}
		return true;
	}

	Functions functions()
	{
		return Functions{ getObjectCount, getDefaultLifetime, launchEffect, sendCommand, registerEngineCallbacks, registerGameModeCallbacks, getResourceNames };
	}

	bool install(RagEffects& ragEffects, const std::string& definitionsFile)
	{
		if (!load(definitionsFile))
			return false;
		Functions f = functions();
		ragEffects.GetObjectCount = f.GetObjectCount;
		ragEffects.GetDefaultLifetime = f.GetDefaultLifetime;
		ragEffects.LaunchEffect = f.LaunchEffect;
		ragEffects.SendCommand = f.SendCommand;
		ragEffects.RegisterEngineCallbacks = f.RegisterEngineCallbacks;
		ragEffects.RegisterGameModeCallbacks = f.RegisterGameModeCallbacks;
		ragEffects.GetResourceNames = f.GetResourceNames;
		return true;
	}

	std::vector<int> definedIds()
	{
		std::vector<int> ids;
		if (engine)
			for (auto& [id, d] : engine->definitions)
				ids.push_back(id);
		return ids;
	}

	void reset()
	{
		delete engine;
		engine = nullptr;
	}

	void setManualClock(bool manual)
	{
		if (engine)
			engine->manualClock = manual;
	}

	void stepFrames(int frames)
	{
		if (engine)
			engine->pending += frames;
	}
}
