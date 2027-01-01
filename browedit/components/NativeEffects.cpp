#include "NativeEffects.h"

#include <browedit/components/Str.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/Sprite.h>
#include <browedit/util/Util.h>

#include <json.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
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

		// A [min, max] range a particle picks from, once.
		struct Range
		{
			float min = 0, max = 0;
			float pick(float r) const { return min + (max - min) * r; }
		};

		// How a part's particles move and fade, fitted to the DLL (tools/effects-capture);
		// the act file gives only the look. All in frames (60 a second) and world units.
		struct Motion
		{
			int count = 1;                 // particles per launch
			Range startUp, startX, startZ; // where each starts, around the effect
			Range speedUp, speedX, speedZ; // per frame
			float scaleStart = 1, scaleEnd = 1;
			float fadeIn = 0, fadeOut = 1; // fractions of the duration: full alpha between them
			float alpha = 1;               // times the layer's alpha
			Range pulsePeriod;             // flicker: alpha * (1 - pulseDepth * (0.5 + 0.5 sin))
			float pulseDepth = 0;
			float wanderSpeed = 0;         // a random walk: speed per frame, heading drift per frame
			float wanderTurn = 0;
			Range orbitRadius;             // circling the effect: radius, frames a turn, height bob
			float orbitPeriod = 0;
			Range bob;
			float bobPeriod = 120;
			int trail = 0;                 // copies drawn at earlier places, fading
			float trailAlpha = 1;          // the first copy's alpha factor (later ones less)
			int directions = 0;            // actions chosen by heading (8 for 8 directions)
			float rate = 0;                // > 0: particles keep coming, this many a frame, each living the part's duration
			bool respawn = false;          // a burst's particles come back elsewhere when their life ends (lives 0.8-1.2 of it)
			Range driftRadius, driftPeriod;  // a smooth loop around the start (closed form, for long lives)
			// Blinking: a first fade in, then hold, fade out, off, fade in, again (frames).
			int blinkFirstUp = 0, blinkDown = 30, blinkUp = 25;
			Range blinkHold, blinkOff;
			int delay = 0;                 // frames before the first
			float spread = 0;              // a burst's particles start one after another over this many frames
			// Falling leaves: each falls at its speedUp (< 0) from startUp to this height, then
			// starts again at the top somewhere else (startX, startZ picked anew). Off if unset.
			bool hasFallTo = false;
			float fallTo = 0;
		};

		// A waterfall's curtain: layers of segments scrolling down a plane, textures in turn.
		struct CurtainLayer { float offset = 0, halfWidth = 10, speed = 0.5f; };

		struct Part
		{
			enum class Type { Sprite, Str, Curtain, Billboards, Beam, Rings, Plane } type = Type::Sprite;
			// Plane: one quad fixed in the world, flat on the ground or upright, as the magic
			// circles and the small waterfalls: facing, size, centre, a turn and a spin.
			enum class Facing { Up, Z, X } facing = Facing::Up;
			glm::vec2 planeSize{ 10, 10 };
			glm::vec3 planeAt{ 0 };        // its centre, from the effect (x, up, z)
			float turn = 0;                // degrees about its normal at the start
			bool flip = false;             // the texture mirrored (u reversed), as some of the DLL's are
			// Rings: cones of light rising from the ground one after another, then sinking.
			std::vector<float> ringRadii;
			float ringFlare = 2.1f;        // the top's radius grows this much at full height
			int riseStart = 110, riseFrames = 90, stagger = 30, fallStart = 709;
			float fallSpeed = 1;
			glm::vec3 beamTop{ 0, 100, 0 };   // beam: where it ends, from the effect (x, up, z)
			float beamRadius = 4;
			int beamSides = 5;
			std::vector<glm::vec2> beamTubes{ { 1, 0 } };   // nested tubes: [part of the radius, turn in degrees]
			// Curtain and billboards: textures under data\texture\ (game encoding), colour, blend.
			std::vector<std::string> textures;
			uint32_t color = 0xffffffff;   // ARGB
			uint32_t blendSrc = 5, blendDst = 6;
			bool alongX = false;           // curtain: the plane spans x (else z)
			float height = 160, segment = 40;
			std::vector<CurtainLayer> layers;
			float size = 1;                // billboards: world units at scale 1
			Range sizeRange;               // billboards: a size picked per particle, if set
			int frameTime = 0;             // billboards: > 0, the textures in turn, this many frames each (else one per particle)
			std::vector<uint32_t> colorLayers;  // billboards: each particle drawn once per colour (ARGB), added
			float spin = 0;                // billboards: degrees a frame
			float pulseSize = 0, pulseSizePeriod = 180;   // billboards: size + this * sin(2 pi t / period)
			std::vector<std::string> files;   // STR: one picked per launch (data\texture\effect\...)
			std::string file;      // game encoding, without data\ and extension: sprite\...\torch_01
			int action = 0;
			std::vector<int> actions;   // sprite: one of these picked per launch (else action)
			float lift = 0;        // world units above the effect's position
			float scale = 1;
			int duration = 0;      // frames a particle lives; 0: the instance's
			bool noDepthTest = false;
			bool hasMotion = false;
			Motion motion;
		};
		struct Definition
		{
			int lifetime = 100;    // frames between launches (GetDefaultLifetime)
			int duration = 0;      // frames an instance lives; 0: one loop of its longest animation
			// Which of the effect's params (as a map gives them, 1 to 4; 0 none) size and turn
			// its planes, as the DLL reads them: a size of `sizeParam` / sizeBase (0: as
			// defined), a turn about the vertical of param `turnParam` degrees.
			int sizeParam = 0, turnParam = 0;
			float sizeBase = 1;
			std::vector<Part> parts;
		};

		struct Sprite
		{
			bool loaded = false;
			util::SprFile spr;
			util::ActFile act;
			std::map<std::pair<int, int>, int> textures;   // (type, image) -> texture id from the game mode
		};

		struct StrAsset
		{
			std::unique_ptr<Str> str;
			struct Texture { int id = -1; float u = 1, v = 1; };   // u, v: the image's share of its power-of-two texture
			std::vector<std::vector<Texture>> textures;            // per layer
		};

		struct Instance
		{
			int uid = 0;
			int effectId = 0;
			glm::vec3 position{ 0 };
			long long startFrame = 0;
			uint32_t seed = 0;
			float params[4] = {};
			const Definition* definition = nullptr;
		};

		// A stable random number in [0, 1) for (seed, particle, what).
		float random(uint32_t seed, int particle, int what)
		{
			uint32_t h = seed * 0x9E3779B1u ^ uint32_t(particle) * 0x85EBCA77u ^ uint32_t(what) * 0xC2B2AE3Du;
			h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
			return (h & 0xFFFFFF) / float(0x1000000);
		}

		struct GameMode
		{
			RagEffects::GameModeCallbacks* callbacks = nullptr;
			glm::vec3 centre{ 0 };
			glm::mat4 viewProjection{ 1 };
			int viewport[2] = { 1, 1 };
			std::vector<Instance> instances;
			std::map<std::string, std::unique_ptr<Sprite>> sprites;
			std::map<std::string, std::unique_ptr<StrAsset>> strs;
			std::map<std::string, int> fileTextures;   // data\texture\ path -> id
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
		StrAsset& strAsset(GameMode& mode, const std::string& file);

		int animationFrames(GameMode& mode, const Part& part)
		{
			if (part.type == Part::Type::Str)
			{
				int longest = 0;
				for (auto& f : part.files)
					longest = std::max(longest, strAsset(mode, f).str->maxKeyFrame + 1);
				return longest;
			}
			if (part.type != Part::Type::Sprite)
				return 0;   // procedural parts last as long as the effect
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

		int instanceDuration(GameMode& mode, const Instance& instance);
		float particleAlpha(const Motion& m, uint32_t seed, int i, float t, float life);

		// Draws one frame of a sprite's action at a place (RSW coordinates, up positive).
		void drawSpriteAt(GameMode& mode, Sprite& s, const util::ActFile::Frame& frame, glm::vec3 place, float scale, float alphaFactor, Queue& queue)
		{
			// The effect's place as RagEffects.dll takes it: RSW position around the map's centre,
			// y down; the matrix the editor sends flips y back.
			glm::vec4 world(mode.centre.x + place.x, -place.y, mode.centre.z - place.z, 1);
			glm::vec4 clip = mode.viewProjection * world;
			if (clip.w <= 0.1f || alphaFactor <= 0)
				return;   // behind the camera, or clear
			float halfW = mode.viewport[0] / 2.0f, halfH = mode.viewport[1] / 2.0f;
			float sx = (clip.x / clip.w + 1) * halfW, sy = (1 - clip.y / clip.w) * halfH;
			float sz = (clip.z / clip.w + 1) / 2, rhw = 1 / clip.w;
			// Screen pixels per world unit at this depth, from the projection's vertical scale.
			float pixelsPerUnit = glm::length(glm::vec3(mode.viewProjection[0][1], mode.viewProjection[1][1], mode.viewProjection[2][1])) * halfH / clip.w;
			float pixelsPerSpritePixel = pixelsPerUnit * WorldPerSpritePixel * scale;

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
				uint8_t rgba[4] = { layer.color[0], layer.color[1], layer.color[2], uint8_t(std::clamp(layer.color[3] * alphaFactor, 0.0f, 255.0f)) };
				uint32_t color = argb(rgba);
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

		// Where a moving particle is after `age` frames, and which way it heads (radians).
		float paramSize(const Instance& instance);

		glm::vec3 particlePlace(const Motion& m, uint32_t seed, int i, float age, float& heading)
		{
			// Falling to fallTo and starting again at the top: which fall this is, and how far
			// into it (closed form, so any frame can be drawn on its own).
			uint32_t placeSeed = seed;
			float moving = age;
			if (m.hasFallTo)
			{
				float top = m.startUp.pick(random(seed, i, 2)), speed = -m.speedUp.pick(random(seed, i, 5));
				float span = std::max(1.0f, top - m.fallTo);
				if (speed > 0)
				{
					float fall = std::floor(speed * age / span);
					moving = age - fall * span / speed;
					placeSeed = seed ^ (uint32_t(fall + 1) * 0x9E3779B1u);
				}
			}
			glm::vec3 p(m.startX.pick(random(placeSeed, i, 1)), m.startUp.pick(random(seed, i, 2)), m.startZ.pick(random(placeSeed, i, 3)));
			glm::vec3 v(m.speedX.pick(random(seed, i, 4)), m.speedUp.pick(random(seed, i, 5)), m.speedZ.pick(random(seed, i, 6)));
			p += v * moving;
			heading = std::atan2(v.z, v.x);
			if (m.wanderSpeed > 0)
			{
				// A random walk whose heading drifts smoothly: stepped, so it's the same every frame.
				float h = random(seed, i, 7) * 6.2832f, phase = random(seed, i, 8) * 6.2832f;
				float period = 60 + random(seed, i, 9) * 120;
				for (int t = 0; t < int(age); t++)
				{
					h += m.wanderTurn * std::sin(phase + t * 6.2832f / period);
					p.x += std::cos(h) * m.wanderSpeed;
					p.z += std::sin(h) * m.wanderSpeed;
				}
				heading = h;
			}
			if (m.orbitPeriod > 0)
			{
				float r = m.orbitRadius.pick(random(seed, i, 10));
				float a = random(seed, i, 11) * 6.2832f + age * 6.2832f / m.orbitPeriod;
				p.x += r * std::cos(a);
				p.z += r * std::sin(a);
				heading = a + 1.5708f;
			}
			if (m.driftPeriod.max > 0)
			{
				float r = m.driftRadius.pick(random(seed, i, 23));
				float px = std::max(1.0f, m.driftPeriod.pick(random(seed, i, 24))), pz = std::max(1.0f, m.driftPeriod.pick(random(seed, i, 25)));
				float ax = random(seed, i, 26) * 6.2832f, az = random(seed, i, 27) * 6.2832f;
				p.x += r * (std::sin(ax + age * 6.2832f / px) - std::sin(ax));
				p.z += r * (std::cos(az + age * 6.2832f / pz) - std::cos(az));
			}
			if (m.bob.max > m.bob.min)
				p.y += m.bob.pick(0.5f + 0.5f * std::sin(random(seed, i, 12) * 6.2832f + age * 6.2832f / m.bobPeriod)) - m.bob.min;
			return p;
		}

		void drawSprite(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			Sprite& s = sprite(mode, part.file);
			if (!s.loaded || s.act.actions.empty())
				return;
			auto frameOf = [&](int actionIndex, float frames) -> const util::ActFile::Frame* {
				const auto& action = s.act.actions[std::clamp<size_t>(actionIndex, 0, s.act.actions.size() - 1)];
				if (action.frames.empty())
					return nullptr;
				float msPerFrame = std::max(1.0f, action.delay * 25.0f);
				return &action.frames[size_t(frames * 1000.0f / FramesPerSecond / msPerFrame) % action.frames.size()];
			};
			glm::vec3 base = instance.position;
			base.y = -instance.position.y;   // RSW y is down
			int launchAction = part.actions.empty() ? part.action
				: part.actions[std::min(part.actions.size() - 1, size_t(random(instance.seed, 0, 40) * part.actions.size()))];
			if (!part.hasMotion)
			{
				if (auto frame = frameOf(launchAction, float(age)))
					drawSpriteAt(mode, s, *frame, base + glm::vec3(0, part.lift, 0), part.scale * paramSize(instance), 1, queue);
				return;
			}
			const Motion& m = part.motion;
			int duration = part.duration > 0 ? part.duration : instanceDuration(mode, instance);
			for (int i = 0; i < m.count; i++)
			{
				float t = float(age) - m.delay - (m.count > 0 ? m.spread * i / m.count : 0), life = float(std::max(1, duration));
				if (t < 0 || t > life)
					continue;
				float f = t / life;
				float alpha = particleAlpha(m, instance.seed, i, t, life);
				float scale = part.scale * paramSize(instance) * (m.scaleStart + (m.scaleEnd - m.scaleStart) * f);
				for (int k = m.trail; k >= 0; k--)
				{
					float tk = t - k;
					if (tk < 0)
						continue;
					float heading;
					glm::vec3 place = base + glm::vec3(0, part.lift, 0) + particlePlace(m, instance.seed, i, tk, heading);
					int action = part.actions.empty() ? launchAction   // moving sprites: one of actions each
						: part.actions[std::min(part.actions.size() - 1, size_t(random(instance.seed, i, 40) * part.actions.size()))];
					if (m.directions > 0)
						action = int(std::floor((heading / 6.2832f + 1.0f / (2 * m.directions)) * m.directions)) % m.directions;
					if (action < 0)
						action += m.directions;
					float a = m.trail > 0 ? alpha * m.trailAlpha * (1 - float(k) / (m.trail + 1)) : alpha;
					if (auto frame = frameOf(action, tk))
						drawSpriteAt(mode, s, *frame, place, scale, a, queue);
				}
			}
		}

		StrAsset& strAsset(GameMode& mode, const std::string& file)
		{
			auto& slot = mode.strs[file];
			if (!slot)
			{
				slot = std::make_unique<StrAsset>();
				slot->str = std::make_unique<Str>("data\\texture\\effect\\" + file);
				for (auto& layer : slot->str->layers)
				{
					std::vector<StrAsset::Texture> list;
					for (auto& name : layer->textures)
					{
						StrAsset::Texture t;
						uint32_t w = 0, h = 0, tw = 0, th = 0;
						std::string path = "effect\\" + name;
						if (mode.callbacks && mode.callbacks->CreateTexture)
							t.id = mode.callbacks->CreateTexture(path.c_str(), &w, &h, &tw, &th);
						if (tw > 0 && th > 0)
						{
							t.u = float(w) / tw;
							t.v = float(h) / th;
						}
						list.push_back(t);
					}
					slot->textures.push_back(std::move(list));
				}
			}
			return *slot;
		}

		// A STR animation at the effect's place, facing the camera: its 640 x 480 stage
		// centred there, 0.14 world units a pixel (as StrRenderer), keyframes as it reads them.
		void drawStr(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			if (part.files.empty())
				return;
			const std::string& file = part.files[size_t(random(instance.seed, 0, 99) * part.files.size()) % part.files.size()];
			StrAsset& asset = strAsset(mode, file);
			Str& str = *asset.str;
			if (str.layers.empty())
				return;
			int time = int(age % (str.maxKeyFrame + 1));

			glm::vec4 world(mode.centre.x + instance.position.x, instance.position.y - part.lift, mode.centre.z - instance.position.z, 1);
			glm::vec4 clip = mode.viewProjection * world;
			if (clip.w <= 0.1f)
				return;
			float halfW = mode.viewport[0] / 2.0f, halfH = mode.viewport[1] / 2.0f;
			float sx = (clip.x / clip.w + 1) * halfW, sy = (1 - clip.y / clip.w) * halfH;
			float rhw = 1 / clip.w;
			float pixelsPerUnit = glm::length(glm::vec3(mode.viewProjection[0][1], mode.viewProjection[1][1], mode.viewProjection[2][1])) * halfH / clip.w;
			float k = pixelsPerUnit * 0.14f * part.scale;

			for (size_t li = 0; li < str.layers.size(); li++)
			{
				auto& layer = *str.layers[li];
				if (layer.frames.empty() || layer.textures.empty())
					continue;
				Str::Layer::Frame* f0 = nullptr;
				Str::Layer::Frame* f1 = nullptr;
				for (size_t i = 0; i < layer.frames.size(); i++)
				{
					if (time < layer.frames[i].time)
						break;
					if (layer.frames[i].time == time || (i + 1 < layer.frames.size() && time < layer.frames[i + 1].time))
					{
						f0 = &layer.frames[i];
						f1 = i + 1 < layer.frames.size() ? &layer.frames[i + 1] : f0;
						break;
					}
				}
				if (!f0)
					continue;
				float t = 0;
				if (f1->time > f0->time && f0->isInterpolated)
					t = float(time - f0->time) / float(f1->time - f0->time);
				auto ease = [t](float a, float b) { return a + (b - a) * t; };
				float angle = ease(f0->angle, f1->angle);
				glm::vec4 color(ease(f0->color.x, f1->color.x), ease(f0->color.y, f1->color.y), ease(f0->color.z, f1->color.z), ease(f0->color.w, f1->color.w));
				float pos[8], uv[8];
				for (int i = 0; i < 8; i++)
				{
					pos[i] = ease(f0->positions[i], f1->positions[i]);
					uv[i] = ease(f0->uvs[i], f1->uvs[i]);
				}
				glm::vec2 offset(ease(f0->offset.x, f1->offset.x), ease(f0->offset.y, f1->offset.y));
				int count = int(layer.textures.size()), index = 0;
				using A = Str::Layer::Frame::AnimationType;
				int stepped = int(f0->delay * (time - f0->time) + f0->textureIndex);
				switch (f0->animationType)
				{
				default:
				case A::ANIM_STOP: index = int(f0->textureIndex); break;
				case A::ANIM_INTERPOLATION: index = int(ease(f0->textureIndex, f1->textureIndex)); break;
				case A::ANIM_ONCE: index = std::min(stepped, count - 1); break;
				case A::ANIM_LOOP: index = stepped % count; break;
				case A::ANIM_REVERSE_LOOP: index = ((int(f0->textureIndex - f0->delay * (time - f0->time)) % count) + count) % count; break;
				case A::ANIM_BI_LOOP:
					if (count > 1)
					{
						int cycle = (count - 1) * 2, ping = stepped % cycle;
						index = ping >= count ? cycle - ping : ping;
					}
					break;
				}
				if (li >= asset.textures.size() || index < 0 || index >= int(asset.textures[li].size()))
					continue;
				const auto& tex = asset.textures[li][index];
				if (tex.id < 0)
					continue;
				float u0 = uv[0] * tex.u, v0 = uv[1] * tex.v, u1 = uv[2] * tex.u, v1 = uv[3] * tex.v;
				float a = glm::radians(angle), c = std::cos(a), sn = std::sin(a);
				// Corners as StrRenderer orders them: positions 2, 1, 0, 3.
				const int order[4] = { 2, 1, 0, 3 };
				const float uvs[4][2] = { { u0 + u1, v1 + v0 }, { u0 + u1, v0 }, { u0, v0 }, { u0, v1 + v0 } };
				uint8_t rgba[4] = { uint8_t(std::clamp(color.x, 0.0f, 1.0f) * 255), uint8_t(std::clamp(color.y, 0.0f, 1.0f) * 255),
					uint8_t(std::clamp(color.z, 0.0f, 1.0f) * 255), uint8_t(std::clamp(color.w, 0.0f, 1.0f) * 255) };
				uint32_t diffuse = argb(rgba);
				for (int n = 0; n < 4; n++)
				{
					float px = pos[order[n]], py = pos[4 + order[n]];
					float ox = offset.x - 320 + px * c - py * sn;
					float oy = offset.y - 240 + px * sn + py * c;
					RagEffects::RenderVertex v{};
					v.x = sx + ox * k;
					v.y = sy + oy * k;
					v.z = 0;   // as the DLL: STR animations draw over everything
					v.rhw = rhw;
					v.diffuse = diffuse;
					v.u = uvs[n][0];
					v.v = uvs[n][1];
					queue.vertices.push_back(v);
				}
				RagEffects::RenderCommandData command{};
				command.vertexCount = 4;
				command.depthFlags = 1;
				command.sourceBlend = uint32_t(f0->blendSrc);
				command.destinationBlend = uint32_t(f0->blendDst);
				command.textureId = uint32_t(tex.id);
				command.primitiveType = 5;
				queue.commands.push_back(command);
			}
		}

		int fileTexture(GameMode& mode, const std::string& path)
		{
			auto it = mode.fileTextures.find(path);
			if (it != mode.fileTextures.end())
				return it->second;
			int id = -1;
			uint32_t w = 0, h = 0, tw = 0, th = 0;
			if (mode.callbacks && mode.callbacks->CreateTexture)
				id = mode.callbacks->CreateTexture(path.c_str(), &w, &h, &tw, &th);
			mode.fileTextures[path] = id;
			return id;
		}

		// A point in RSW coordinates (up positive) on screen: false if behind the camera.
		bool project(GameMode& mode, glm::vec3 p, RagEffects::RenderVertex& v)
		{
			glm::vec4 clip = mode.viewProjection * glm::vec4(mode.centre.x + p.x, -p.y, mode.centre.z - p.z, 1);
			if (clip.w <= 0.1f)
				return false;
			v.x = (clip.x / clip.w + 1) * mode.viewport[0] / 2.0f;
			v.y = (1 - clip.y / clip.w) * mode.viewport[1] / 2.0f;
			v.z = (clip.z / clip.w + 1) / 2;
			v.rhw = 1 / clip.w;
			return true;
		}

		void addTriangles(Queue& queue, const RagEffects::RenderVertex q[4], int texture, uint32_t src, uint32_t dst)
		{
			// Two triangles, as the DLL sends world-space quads.
			const int order[2][3] = { { 0, 1, 2 }, { 2, 3, 0 } };
			for (const auto& t : order)
			{
				for (int k : t)
					queue.vertices.push_back(q[k]);
				RagEffects::RenderCommandData command{};
				command.vertexCount = 3;
				command.depthFlags = 1;
				command.sourceBlend = src;
				command.destinationBlend = dst;
				command.textureId = uint32_t(texture);
				command.primitiveType = 4;
				queue.commands.push_back(command);
			}
		}

		void drawCurtain(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			if (part.textures.empty())
				return;
			glm::vec3 base(instance.position.x, -instance.position.y, instance.position.z);
			for (const auto& layer : part.layers)
			{
				float shift = std::fmod(layer.speed * float(age), part.segment * part.textures.size() * 1000.0f);
				int first = int(std::floor(shift / part.segment)) - 1;
				for (int k = std::max(0, first); ; k++)
				{
					float bottom = k * part.segment - shift, top = bottom + part.segment;
					if (bottom >= part.height)
						break;
					if (top <= 0)
						continue;
					float b = std::max(bottom, 0.0f), t = std::min(top, part.height);
					float vb = (b - bottom) / part.segment, vt = (t - bottom) / part.segment;
					int tex = fileTexture(mode, part.textures[size_t(k) % part.textures.size()]);
					if (tex < 0)
						continue;
					auto at = [&](float across, float up) {
						return part.alongX ? base + glm::vec3(across, up, layer.offset) : base + glm::vec3(layer.offset, up, across);
					};
					RagEffects::RenderVertex q[4]{};
					glm::vec3 corners[4] = { at(-layer.halfWidth, t), at(layer.halfWidth, t), at(layer.halfWidth, b), at(-layer.halfWidth, b) };
					float uvs[4][2] = { { 0, vt }, { 1, vt }, { 1, vb }, { 0, vb } };
					bool visible = true;
					for (int n = 0; n < 4; n++)
					{
						visible = visible && project(mode, corners[n], q[n]);
						q[n].diffuse = part.color;
						q[n].u = uvs[n][0];
						q[n].v = uvs[n][1];
					}
					if (visible)
						addTriangles(queue, q, tex, part.blendSrc, part.blendDst);
				}
			}
		}

		// A beam of light: a tube of quads from the effect to a point, as the forest lights.
		void drawBeam(GameMode& mode, const Instance& instance, const Part& part, Queue& queue)
		{
			if (part.textures.empty())
				return;
			int tex = fileTexture(mode, part.textures[0]);
			if (tex < 0)
				return;
			glm::vec3 base(instance.position.x, -instance.position.y + part.lift, instance.position.z);
			for (const auto& tube : part.beamTubes)
			for (int k = 0; k < part.beamSides; k++)
			{
				float turn = glm::radians(tube.y), radius = part.beamRadius * tube.x;
				float a0 = turn + 6.2832f * k / part.beamSides, a1 = turn + 6.2832f * (k + 1) / part.beamSides;
				glm::vec3 r0(std::cos(a0) * radius, 0, std::sin(a0) * radius);
				glm::vec3 r1(std::cos(a1) * radius, 0, std::sin(a1) * radius);
				glm::vec3 corners[4] = { base + r0, base + r1, base + part.beamTop + r1, base + part.beamTop + r0 };
				const float uvs[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
				RagEffects::RenderVertex q[4]{};
				bool visible = true;
				for (int n = 0; n < 4; n++)
				{
					visible = visible && project(mode, corners[n], q[n]);
					q[n].diffuse = part.color;
					q[n].u = uvs[n][0];
					q[n].v = uvs[n][1];
				}
				if (visible)
					addTriangles(queue, q, tex, part.blendSrc, part.blendDst);
			}
		}

		void drawRings(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			if (part.textures.empty())
				return;
			int tex = fileTexture(mode, part.textures[0]);
			if (tex < 0)
				return;
			glm::vec3 base(instance.position.x, -instance.position.y + part.lift, instance.position.z);
			for (size_t i = 0; i < part.ringRadii.size(); i++)
			{
				float t = float(age - part.riseStart - part.stagger * (long long)i);
				float h = t <= 0 ? 0 : t >= part.riseFrames ? part.height : part.height * std::sin(1.5708f * t / part.riseFrames);
				float fall = float(age - part.fallStart - part.stagger * (long long)i);
				if (fall > 0)
					h = std::max(0.0f, std::min(h, part.height - fall * part.fallSpeed));
				float bottom = part.ringRadii[i], top = bottom + part.ringFlare * h / part.height;
				for (int k = 0; k < part.beamSides; k++)
				{
					float a0 = 6.2832f * k / part.beamSides, a1 = 6.2832f * (k + 1) / part.beamSides;
					glm::vec3 d0(std::cos(a0), 0, std::sin(a0)), d1(std::cos(a1), 0, std::sin(a1));
					glm::vec3 corners[4] = { base + d0 * bottom, base + d1 * bottom, base + d1 * top + glm::vec3(0, h, 0), base + d0 * top + glm::vec3(0, h, 0) };
					float u0 = float(k) / (part.beamSides + 1), u1 = float(k + 1) / (part.beamSides + 1);
					const float uvs[4][2] = { { u0, 1 }, { u1, 1 }, { u1, 0 }, { u0, 0 } };
					RagEffects::RenderVertex q[4]{};
					bool visible = true;
					for (int n = 0; n < 4; n++)
					{
						visible = visible && project(mode, corners[n], q[n]);
						q[n].diffuse = part.color;
						q[n].u = uvs[n][0];
						q[n].v = uvs[n][1];
					}
					if (visible)
						addTriangles(queue, q, tex, part.blendSrc, part.blendDst);
				}
			}
		}

		float particleAlpha(const Motion& m, uint32_t seed, int i, float t, float life)
		{
			if (m.blinkFirstUp > 0)
			{
				if (t < m.blinkFirstUp)
					return m.alpha * t / m.blinkFirstUp;
				float hold = m.blinkHold.pick(random(seed, i, 28)), off = m.blinkOff.pick(random(seed, i, 29));
				float cycle = hold + m.blinkDown + off + m.blinkUp;
				float c = std::fmod(t - m.blinkFirstUp, std::max(1.0f, cycle));
				if (c < hold)
					return m.alpha;
				c -= hold;
				if (c < m.blinkDown)
					return m.alpha * (1 - c / m.blinkDown);
				c -= m.blinkDown;
				if (c < off)
					return 0;
				return m.alpha * (c - off) / std::max(1, m.blinkUp);
			}
			float f = t / life, alpha = m.alpha;
			if (m.fadeIn > 0 && f < m.fadeIn)
				alpha *= f / m.fadeIn;
			if (f > m.fadeOut)
				alpha *= std::max(0.0f, 1 - (f - m.fadeOut) / std::max(0.001f, 1 - m.fadeOut));
			if (m.pulseDepth > 0)
			{
				float period = std::max(1.0f, m.pulsePeriod.pick(random(seed, i, 13)));
				alpha *= 1 - m.pulseDepth * (0.5f + 0.5f * std::sin(random(seed, i, 14) * 6.2832f + t * 6.2832f / period));
			}
			return alpha;
		}

		glm::vec3 particlePlace(const Motion& m, uint32_t seed, int i, float age, float& heading);

		// The size a map's params give an instance (1: as defined).
		float paramSize(const Instance& instance)
		{
			const Definition& def = *instance.definition;
			if (def.sizeParam > 0 && instance.params[def.sizeParam - 1] > 0)
				return instance.params[def.sizeParam - 1] / def.sizeBase;
			return 1;
		}

		void drawBillboards(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			if (part.textures.empty())
				return;
			const Motion& m = part.motion;
			float life = part.duration > 0 ? float(part.duration) : 1e9f;   // no duration: as long as the effect
			glm::vec3 base(instance.position.x, -instance.position.y + part.lift, instance.position.z);
			// Which particles are alive: a burst of `count` at the start, or a stream at `rate`.
			int firstParticle = 0, lastParticle = m.count - 1;
			if (m.rate > 0)
			{
				float t = float(age - m.delay);
				if (t < 0)
					return;
				firstParticle = std::max(0, int(std::floor((t - life) * m.rate)));
				lastParticle = int(std::floor(t * m.rate));
			}
			float halfW = mode.viewport[0] / 2.0f, halfH = mode.viewport[1] / 2.0f;
			for (int i = firstParticle; i <= lastParticle; i++)
			{
				float born = m.rate > 0 ? m.delay + i / m.rate : m.spread * i / std::max(1, m.count);
				float t = float(age) - born, myLife = life;
				uint32_t seed = instance.seed;
				if (m.respawn && m.rate <= 0)
				{
					myLife = life * (0.8f + 0.4f * random(seed, i, 20));
					long long generation = (long long)(t / myLife);
					t -= generation * myLife;
					seed ^= uint32_t(generation) * 0x9E3779B1u;
				}
				if (t < 0 || t > myLife)
					continue;
				float f = t / myLife, heading;
				float alpha = particleAlpha(m, seed, i, t, myLife);
				glm::vec3 place = base + particlePlace(m, seed, i, t, heading);
				size_t textureIndex = part.frameTime > 0 ? size_t(age / part.frameTime) % part.textures.size()
					: std::min(part.textures.size() - 1, size_t(random(seed, i, 22) * part.textures.size()));
				int tex = fileTexture(mode, part.textures[textureIndex]);
				if (tex < 0)
					continue;
				float size = part.sizeRange.max > 0 ? part.sizeRange.pick(random(seed, i, 21)) : part.size;
				if (part.pulseSize != 0)
					size += part.pulseSize * std::sin(6.2832f * t / part.pulseSizePeriod);
				size *= paramSize(instance);
				RagEffects::RenderVertex centre{};
				if (!project(mode, place, centre) || alpha <= 0)
					continue;
				float pixelsPerUnit = glm::length(glm::vec3(mode.viewProjection[0][1], mode.viewProjection[1][1], mode.viewProjection[2][1])) * halfH * centre.rhw;
				float half = size * part.scale * (m.scaleStart + (m.scaleEnd - m.scaleStart) * f) * pixelsPerUnit / 2;
				float angle = glm::radians(part.spin * t + random(seed, i, 30) * (part.spin != 0 ? 360.0f : 0.0f));
				float cs = std::cos(angle), sn = std::sin(angle);
				const float corners[4][4] = { { -half, -half, 0, 0 }, { -half, half, 0, 1 }, { half, half, 1, 1 }, { half, -half, 1, 0 } };
				const std::vector<uint32_t> single{ part.color };
				for (uint32_t layer : part.colorLayers.empty() ? single : part.colorLayers)
				{
					uint32_t a = uint32_t(std::clamp(float(layer >> 24) * alpha, 0.0f, 255.0f));
					uint32_t color = (a << 24) | (layer & 0xffffff);
					for (const auto& k : corners)
					{
						RagEffects::RenderVertex v = centre;
						v.x += k[0] * cs - k[1] * sn;
						v.y += k[0] * sn + k[1] * cs;
						v.diffuse = color;
						v.u = k[2];
						v.v = k[3];
						queue.vertices.push_back(v);
					}
					RagEffects::RenderCommandData command{};
					command.vertexCount = 4;
					command.depthFlags = 1;
					command.sourceBlend = part.blendSrc;
					command.destinationBlend = part.blendDst;
					command.textureId = uint32_t(tex);
					command.primitiveType = 5;
					queue.commands.push_back(command);
				}
			}
		}

		// A quad fixed in the world: flat (facing up), or upright across x (facing z) or
		// across z (facing x); turning about its normal, its textures in turn.
		void drawPlane(GameMode& mode, const Instance& instance, const Part& part, long long age, Queue& queue)
		{
			if (part.textures.empty())
				return;
			size_t textureIndex = part.frameTime > 0 ? size_t(age / part.frameTime) % part.textures.size() : 0;
			int tex = fileTexture(mode, part.textures[textureIndex]);
			if (tex < 0)
				return;
			const Definition& def = *instance.definition;
			float bySize = paramSize(instance), byTurn = 0;
			if (def.turnParam > 0)
				byTurn = glm::radians(instance.params[def.turnParam - 1]);
			float yc = std::cos(byTurn), ys = std::sin(byTurn);
			auto turned = [&](glm::vec3 v) { return glm::vec3(v.x * yc - v.z * ys, v.y, v.x * ys + v.z * yc); };
			glm::vec3 centre = glm::vec3(instance.position.x, -instance.position.y + part.lift, instance.position.z) + turned(part.planeAt * bySize);
			float grow = part.pulseSize != 0 ? part.pulseSize * std::sin(6.2832f * float(age) / part.pulseSizePeriod) : 0;
			float w = (part.planeSize.x + grow) * part.scale * bySize / 2, h = (part.planeSize.y + grow) * part.scale * bySize / 2;
			float angle = glm::radians(part.turn + part.spin * float(age));
			float cs = std::cos(angle), sn = std::sin(angle);
			const float corners[4][4] = { { -1, 1, 0, 0 }, { 1, 1, 1, 0 }, { 1, -1, 1, 1 }, { -1, -1, 0, 1 } };
			RagEffects::RenderVertex q[4]{};
			for (int n = 0; n < 4; n++)
			{
				float a = corners[n][0] * w, b = corners[n][1] * h;
				float ra = a * cs - b * sn, rb = a * sn + b * cs;
				glm::vec3 offset = part.facing == Part::Facing::Up ? glm::vec3(ra, 0, rb)
					: part.facing == Part::Facing::Z ? glm::vec3(ra, rb, 0) : glm::vec3(0, rb, ra);
				if (!project(mode, centre + turned(offset), q[n]))
					return;
				q[n].diffuse = part.color;
				q[n].u = part.flip ? 1 - corners[n][2] : corners[n][2];
				q[n].v = corners[n][3];
			}
			addTriangles(queue, q, tex, part.blendSrc, part.blendDst);
		}

		int instanceDuration(GameMode& mode, const Instance& instance)
		{
			if (instance.definition->duration > 0)
				return instance.definition->duration;
			int longest = 0;
			for (const auto& part : instance.definition->parts)
				longest = std::max(longest, part.duration > 0 ? part.duration : animationFrames(mode, part));
			return std::max(longest, instance.definition->lifetime);
		}

		void submit(GameMode& mode, Queue& queue, uint32_t type, uint32_t flags)
		{
			if (queue.commands.empty())
				return;
			RagEffects::RenderQueue header{};
			header.type = type;
			header.flags = flags;
			header.discardValue = 1.0f / 255.0f;
			header.comparisonFunc = 0;
			header.commandCount = uint32_t(queue.commands.size());
			header.numVertices = uint32_t(queue.vertices.size());
			mode.callbacks->RenderCompleted(&header, queue.commands.data(), queue.vertices.data());
		}

		void render()
		{
			GameMode* mode = activeMode();
			if (!mode || !mode->callbacks || !mode->callbacks->RenderCompleted)
				return;
			Queue depthTested, overAll, strs;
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
						drawSprite(*mode, *it, part, age, part.noDepthTest ? overAll : depthTested);
					else if (part.type == Part::Type::Str)
						drawStr(*mode, *it, part, age, strs);
					else if (part.type == Part::Type::Curtain)
						drawCurtain(*mode, *it, part, age, strs);
					else if (part.type == Part::Type::Billboards)
						drawBillboards(*mode, *it, part, age, strs);
					else if (part.type == Part::Type::Beam)
						drawBeam(*mode, *it, part, strs);
					else if (part.type == Part::Type::Rings)
						drawRings(*mode, *it, part, age, strs);
					else if (part.type == Part::Type::Plane)
						drawPlane(*mode, *it, part, age, strs);
				++it;
			}
			using R = RagEffects::GL_RenderFlags;
			submit(*mode, depthTested, 60, R::SrcAlpha_OneMinusSrcAlpha | R::AlphaBlend);
			submit(*mode, overAll, 110, R::SrcAlpha_OneMinusSrcAlpha | R::AlphaBlend | R::DisableDepthTest);
			// STR animations, as the DLL queues them: their own blend modes per command.
			submit(*mode, strs, 90, R::Wrap | R::Blend | R::DiscardBlack | R::AlphaBlend);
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

		void launchEffect(int effectId, int uid, glm::vec3 position, float* params)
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
			instance.seed = uint32_t(uid) * 7919u + uint32_t(engine->frame) * 104729u + uint32_t(mode->instances.size());
			instance.definition = &it->second;
			if (params)
				std::copy(params, params + 4, instance.params);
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
			try
			{
				Definition d;
				d.lifetime = value.value("lifetime", 100);
				if (value.contains("params") && value["params"].is_object())
				{
					const json& pm = value["params"];
					if (pm.contains("size") && pm["size"].is_array() && pm["size"].size() == 2)
					{
						d.sizeParam = std::clamp(pm["size"][0].get<int>(), 0, 4);
						d.sizeBase = std::max(0.001f, pm["size"][1].get<float>());
					}
					d.turnParam = std::clamp(pm.value("turn", 0), 0, 4);
				}
				d.duration = value.value("duration", 0);
				for (auto& p : value.value("parts", json::array()))
				{
					Part part;
					std::string type = p.value("type", "");
					if (type == "str")
					{
						part.type = Part::Type::Str;
						for (auto& f : p.value("files", json::array()))
							part.files.push_back(util::utf8ToGame(f.get<std::string>()));
						part.lift = p.value("lift", 0.0f);
						part.scale = p.value("scale", 1.0f);
						part.duration = p.value("duration", 0);
						d.parts.push_back(part);
						continue;
					}
					auto readCommon = [&]() {
						for (auto& f : p.value("textures", json::array()))
							part.textures.push_back(util::utf8ToGame(f.get<std::string>()));
						std::string color = p.value("color", "ffffffff");
						part.color = uint32_t(std::stoul(color, nullptr, 16));
						if (p.contains("blend") && p["blend"].is_array() && p["blend"].size() == 2)
						{
							part.blendSrc = p["blend"][0].get<uint32_t>();
							part.blendDst = p["blend"][1].get<uint32_t>();
						}
						part.lift = p.value("lift", 0.0f);
						part.scale = p.value("scale", 1.0f);
						part.duration = p.value("duration", 0);
					};
					if (type == "curtain")
					{
						part.type = Part::Type::Curtain;
						readCommon();
						part.alongX = p.value("along", "z") == "x";
						part.height = p.value("height", 160.0f);
						part.segment = std::max(1.0f, p.value("segment", 40.0f));
						for (auto& l : p.value("layers", json::array()))
							if (l.is_array() && l.size() == 3)
								part.layers.push_back({ l[0].get<float>(), l[1].get<float>(), l[2].get<float>() });
						d.parts.push_back(part);
						continue;
					}
					if (type == "beam")
					{
						part.type = Part::Type::Beam;
						readCommon();
						if (p.contains("top") && p["top"].is_array() && p["top"].size() == 3)
							part.beamTop = { p["top"][0].get<float>(), p["top"][1].get<float>(), p["top"][2].get<float>() };
						part.beamRadius = p.value("radius", 4.0f);
						part.beamSides = std::clamp(p.value("sides", 5), 3, 64);
						if (p.contains("tubes") && p["tubes"].is_array())
						{
							part.beamTubes.clear();
							for (auto& t : p["tubes"])
								if (t.is_array() && t.size() == 2)
									part.beamTubes.push_back({ t[0].get<float>(), t[1].get<float>() });
						}
						d.parts.push_back(part);
						continue;
					}
					if (type == "rings")
					{
						part.type = Part::Type::Rings;
						readCommon();
						for (auto& r : p.value("radii", json::array()))
							part.ringRadii.push_back(r.get<float>());
						part.height = p.value("height", 120.0f);
						part.ringFlare = p.value("flare", 2.1f);
						part.beamSides = std::clamp(p.value("sides", 20), 3, 64);
						part.riseStart = p.value("riseStart", 110);
						part.riseFrames = std::max(1, p.value("riseFrames", 90));
						part.stagger = p.value("stagger", 30);
						part.fallStart = p.value("fallStart", 709);
						part.fallSpeed = p.value("fallSpeed", 1.0f);
						d.parts.push_back(part);
						continue;
					}
					if (type == "plane")
					{
						part.type = Part::Type::Plane;
						readCommon();
						std::string facing = p.value("facing", "up");
						part.facing = facing == "z" ? Part::Facing::Z : facing == "x" ? Part::Facing::X : Part::Facing::Up;
						if (p.contains("size") && p["size"].is_array() && p["size"].size() == 2)
							part.planeSize = { p["size"][0].get<float>(), p["size"][1].get<float>() };
						else
							part.planeSize = glm::vec2(p.value("size", 10.0f));
						if (p.contains("at") && p["at"].is_array() && p["at"].size() == 3)
							part.planeAt = { p["at"][0].get<float>(), p["at"][1].get<float>(), p["at"][2].get<float>() };
						part.turn = p.value("turn", 0.0f);
						part.flip = p.value("flip", false);
						part.spin = p.value("spin", 0.0f);
						part.frameTime = p.value("frameTime", 0);
						if (p.contains("pulse") && p["pulse"].is_array() && p["pulse"].size() == 2)
						{
							part.pulseSize = p["pulse"][0].get<float>();
							part.pulseSizePeriod = std::max(1.0f, p["pulse"][1].get<float>());
						}
						d.parts.push_back(part);
						continue;
					}
					bool billboards = type == "billboards";
					if (billboards)
					{
						part.type = Part::Type::Billboards;
						readCommon();
						part.frameTime = p.value("frameTime", 0);
						for (auto& l : p.value("layers", json::array()))
							part.colorLayers.push_back(uint32_t(std::stoul(l.get<std::string>(), nullptr, 16)));
						part.spin = p.value("spin", 0.0f);
						if (p.contains("pulse") && p["pulse"].is_array() && p["pulse"].size() == 2)
						{
							part.pulseSize = p["pulse"][0].get<float>();
							part.pulseSizePeriod = std::max(1.0f, p["pulse"][1].get<float>());
						}
						if (p.contains("size") && p["size"].is_array() && p["size"].size() == 2)
							part.sizeRange = { p["size"][0].get<float>(), p["size"][1].get<float>() };
						else
							part.size = p.value("size", 1.0f);
					}
					else if (type != "sprite")
						continue;
					else
						part.type = Part::Type::Sprite;
					part.file = util::utf8ToGame(p.value("file", ""));
					part.action = p.value("action", 0);
					for (auto& a : p.value("actions", json::array()))
						if (a.is_number_integer())
							part.actions.push_back(a.get<int>());
					part.lift = p.value("lift", 0.0f);
					part.scale = p.value("scale", 1.0f);
					part.duration = p.value("duration", 0);
					part.noDepthTest = p.value("noDepthTest", false);
					if (p.contains("motion") && p["motion"].is_object())
					{
						const json& m = p["motion"];
						auto range = [&](const char* name) {
							Range r;
							if (m.contains(name) && m[name].is_array() && m[name].size() == 2)
								r = { m[name][0].get<float>(), m[name][1].get<float>() };
							else if (m.contains(name) && m[name].is_number())
								r = { m[name].get<float>(), m[name].get<float>() };
							return r;
						};
						Motion& mo = part.motion;
						part.hasMotion = true;
						mo.count = m.value("count", 1);
						mo.startUp = range("startUp"); mo.startX = range("startX"); mo.startZ = range("startZ");
						mo.speedUp = range("speedUp"); mo.speedX = range("speedX"); mo.speedZ = range("speedZ");
						Range scale = range("scale");
						if (m.contains("scale")) { mo.scaleStart = scale.min; mo.scaleEnd = scale.max; }
						mo.fadeIn = m.value("fadeIn", 0.0f);
						mo.fadeOut = m.value("fadeOut", 1.0f);
						mo.alpha = m.value("alpha", 1.0f);
						mo.pulsePeriod = range("pulsePeriod");
						mo.pulseDepth = m.value("pulseDepth", 0.0f);
						mo.wanderSpeed = m.value("wanderSpeed", 0.0f);
						mo.wanderTurn = m.value("wanderTurn", 0.0f);
						mo.orbitRadius = range("orbitRadius");
						mo.orbitPeriod = m.value("orbitPeriod", 0.0f);
						mo.bob = range("bob");
						mo.bobPeriod = m.value("bobPeriod", 120.0f);
						mo.trail = m.value("trail", 0);
						mo.trailAlpha = m.value("trailAlpha", 1.0f);
						mo.directions = m.value("directions", 0);
						mo.rate = m.value("rate", 0.0f);
						mo.respawn = m.value("respawn", false);
						auto pair = [&](const char* name, Range& r) {
							if (m.contains(name) && m[name].is_array() && m[name].size() == 2)
								r = { m[name][0].get<float>(), m[name][1].get<float>() };
						};
						pair("driftRadius", mo.driftRadius);
						pair("driftPeriod", mo.driftPeriod);
						if (m.contains("blink") && m["blink"].is_object())
						{
							auto& b = m["blink"];
							mo.blinkFirstUp = std::max(1, b.value("firstUp", 120));
							mo.blinkDown = std::max(1, b.value("down", 30));
							mo.blinkUp = std::max(1, b.value("up", 25));
							if (b.contains("hold") && b["hold"].is_array() && b["hold"].size() == 2)
								mo.blinkHold = { b["hold"][0].get<float>(), b["hold"][1].get<float>() };
							if (b.contains("off") && b["off"].is_array() && b["off"].size() == 2)
								mo.blinkOff = { b["off"][0].get<float>(), b["off"][1].get<float>() };
						}
						mo.delay = m.value("delay", 0);
						mo.spread = m.value("spread", 0.0f);
						if (m.contains("fallTo") && m["fallTo"].is_number())
						{
							mo.hasFallTo = true;
							mo.fallTo = m["fallTo"].get<float>();
						}
					}
					if (billboards)
					{
						d.parts.push_back(part);
						continue;
					}
					d.parts.push_back(part);
				}
				engine->definitions[std::stoi(key)] = d;
			}
			catch (const std::exception& e)
			{
				// One bad definition (a wrong type, a bad colour) leaves that effect a marker.
				std::cerr << "Native effects: effect " << key << " in " << file << " not read: " << e.what() << std::endl;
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
