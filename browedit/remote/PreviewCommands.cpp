// Remote commands that show what textures and models look like, as one picture for a
// list of names: a grid read left to right, top to bottom, in the order given.
// Textures come straight from their image files; models are drawn as the object
// picker draws its thumbnails.
#include "EditorAccess.h"

#include <browedit/BrowEdit.h>
#include <browedit/Node.h>
#include <browedit/NodeRenderer.h>
#include <browedit/components/Rsm.h>
#include <browedit/components/RsmRenderer.h>
#include <browedit/components/Rsw.h>
#include <browedit/components/RswEffectRenderer.h>
#include <browedit/components/LubRenderer.h>
#include <browedit/components/RagEffects.h>
#include <browedit/gl/FBO.h>
#include <browedit/util/FileIO.h>
#include <browedit/util/ResourceManager.h>
#include <browedit/util/Util.h>

#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <stb/stb_image.h>
#include <stb/stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using nlohmann::json;

namespace remote
{
	namespace
	{
		// One cell of the sheet: RGB, cell x cell pixels.
		using Cell = std::vector<unsigned char>;

		const unsigned char background[3] = { 32, 32, 40 };

		Cell emptyCell(int size)
		{
			Cell cell(size * size * 3);
			for (int i = 0; i < size * size; i++)
				std::copy(background, background + 3, cell.begin() + i * 3);
			return cell;
		}

		// An RGBA image, scaled to fit the cell (box filter when shrinking), centred.
		Cell fitImage(const unsigned char* rgba, int width, int height, int size)
		{
			Cell cell = emptyCell(size);
			float scale = std::min(size / (float)width, size / (float)height);
			int w = std::max(1, (int)(width * scale)), h = std::max(1, (int)(height * scale));
			int ox = (size - w) / 2, oy = (size - h) / 2;
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
				{
					int sx1 = (int)(x / scale), sx2 = std::max(sx1 + 1, std::min(width, (int)((x + 1) / scale)));
					int sy1 = (int)(y / scale), sy2 = std::max(sy1 + 1, std::min(height, (int)((y + 1) / scale)));
					float sum[3] = { 0, 0, 0 };
					int n = 0;
					for (int yy = sy1; yy < sy2 && yy < height; yy++)
						for (int xx = sx1; xx < sx2 && xx < width; xx++, n++)
							for (int c = 0; c < 3; c++)
								sum[c] += rgba[(xx + yy * width) * 4 + c];
					for (int c = 0; c < 3; c++)
						cell[((ox + x) + (oy + y) * size) * 3 + c] = (unsigned char)(n ? sum[c] / n : 0);
				}
			return cell;
		}

		std::string sheet(const std::vector<Cell>& cells, int size, int columns, bool png, int& width, int& height)
		{
			return contactSheet(cells, size, size, columns, png, width, height);
		}

		json previewArgs(const std::string& what, const std::string& example, int defaultSize)
		{
			return { { "type", "object" },
				{ "properties", {
					{ what, { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Names as " + what + "_find gives them, at most 64, e.g. " + example } } },
					{ "size", integerArg("Pixels a picture (default " + std::to_string(defaultSize) + ")", 32, 512) },
					{ "columns", integerArg("Pictures a row (default: up to 8)", 1, 16) },
					{ "format", { { "type", "string" }, { "enum", { "jpeg", "png" } }, { "description", "jpeg (default) or png" } } } } },
				{ "required", { what } } };
		}

		json answer(const std::vector<Cell>& cells, const json& order, const json& args, int size)
		{
			int columns = args.value("columns", std::min(8, (int)cells.size()));
			bool png = args.value("format", std::string("jpeg")) == "png";
			int width = 0, height = 0;
			std::string data = sheet(cells, size, columns, png, width, height);
			json items = json::array();
			for (size_t i = 0; i < order.size(); i++)
			{
				json item = order[i];
				item["row"] = (int)i / columns;
				item["column"] = (int)i % columns;
				items.push_back(item);
			}
			return { { "format", png ? "png" : "jpeg" }, { "width", width }, { "height", height }, { "columns", columns },
				{ "items", items }, { "data", base64((const unsigned char*)data.data(), (int)data.size()) } };
		}

		std::vector<std::string> names(const json& args, const std::string& what)
		{
			std::vector<std::string> list = args[what];
			if (list.empty() || list.size() > 64)
				throw Error("arguments", "args." + what + ": 1 to 64 names");
			return list;
		}
	}

	std::string contactSheet(const std::vector<std::vector<unsigned char>>& cells, int cellWidth, int cellHeight, int columns, bool png, int& width, int& height)
	{
		const int gap = 4;
		int rows = ((int)cells.size() + columns - 1) / columns;
		width = columns * cellWidth + (columns + 1) * gap;
		height = rows * cellHeight + (rows + 1) * gap;
		std::vector<unsigned char> image(width * height * 3, 12);
		for (size_t i = 0; i < cells.size(); i++)
		{
			int cx = gap + (int)(i % columns) * (cellWidth + gap), cy = gap + (int)(i / columns) * (cellHeight + gap);
			for (int y = 0; y < cellHeight; y++)
				std::copy(cells[i].begin() + y * cellWidth * 3, cells[i].begin() + (y + 1) * cellWidth * 3, image.begin() + ((cy + y) * width + cx) * 3);
		}
		std::string out;
		auto write = [](void* context, void* data, int length) { ((std::string*)context)->append((const char*)data, length); };
		if (png)
			stbi_write_png_to_func(write, &out, width, height, 3, image.data(), width * 3);
		else
			stbi_write_jpg_to_func(write, &out, width, height, 3, image.data(), 90);
		return out;
	}

	void addPreviewCommands(Commands& commands)
	{
		commands.add("effects.preview", "A contact sheet of one effect over time, to see what an id looks like before placing it: frames read left to right, top to bottom (items gives each one's time). Drawn as the editor draws it on a map (native, emitter or RagEffects.dll; a marker-only effect comes out empty), on its own, from above at an angle. A particle emitter (974) is drawn with the emitter settings given. Takes the length of the preview to answer: the effect runs in real time.",
			{ { "type", "object" },
				{ "properties", {
					{ "effect_id", integerArg("Effect id (effects_find), e.g. 47", 0, 100000) },
					{ "emitter", { { "type", "object" }, { "additionalProperties", true }, { "description", "A particle emitter's settings, as objects_add_effect takes them (effect 974)" } } },
					{ "frames", integerArg("Pictures (default 8)", 1, 36) },
					{ "seconds", numberArg("How long the pictures span (default 2, at most 10)") },
					{ "distance", numberArg("Camera distance (default 200; the view is about a quarter of it across; 600 for a waterfall)") },
					{ "pitch", numberArg("Degrees above the horizon (default 30)") },
					{ "yaw", numberArg("Degrees around (default 30, so flat effects such as waterfalls aren't seen edge on)") },
					{ "look_height", numberArg("Height the camera looks at (default 20)") },
					{ "size", integerArg("Pixels a picture (default 200)", 64, 512) },
					{ "columns", integerArg("Pictures a row (default: up to 8)", 1, 16) },
					{ "format", { { "type", "string" }, { "enum", { "jpeg", "png" } }, { "description", "jpeg (default) or png" } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				bool emitter = args.contains("emitter");
				if (!emitter && !args.contains("effect_id"))
					throw Error("arguments", "args: effect_id, or emitter settings");
				int id = emitter ? RswEffect::EffectType::Emitter : args["effect_id"].get<int>();
				if (emitter && args.contains("effect_id") && args["effect_id"] != RswEffect::EffectType::Emitter)
					throw Error("arguments", "args.emitter: only for a particle emitter (effect_id 974)");
				int frames = args.value("frames", 8), size = args.value("size", 200);
				float seconds = std::clamp(args.value("seconds", 2.0f), 0.05f, 10.0f);
				float distance = std::max(1.0f, args.value("distance", 200.0f));
				float pitch = args.value("pitch", 30.0f), yaw = args.value("yaw", 30.0f), lookHeight = args.value("look_height", 20.0f);

				// The effect on a node of its own: its renderer has its own game mode, so maps
				// and the object picker don't see it.
				Node node("effectpreview");
				node.addComponent(new RswObject());
				auto effect = new RswEffect();
				effect->id = id;
				node.addComponent(effect);
				if (id == RswEffect::EffectType::Emitter)
				{
					auto lub = new LubEffect();
					node.addComponent(lub);
					if (emitter)
						setEmitter(nullptr, &node, lub, args["emitter"]);
					node.addComponent(new LubRenderer());
				}
				else
				{
					auto renderer = new RswEffectRenderer();
					renderer->pickerMode = true;   // launched at the origin, again when it ends
					node.addComponent(renderer);
					renderer->registerEffect(effect);
				}

				gl::FBO fbo(size, size, true);
				NodeRenderContext context;
				glm::vec2 cameraRot(pitch, yaw);
				context.projectionMatrix = glm::perspective(glm::radians(15.0f), 1.0f, 0.1f, 5000.0f);
				context.viewMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, -distance));
				context.viewMatrix = glm::rotate(context.viewMatrix, glm::radians(pitch), glm::vec3(1, 0, 0));
				context.viewMatrix = glm::rotate(context.viewMatrix, glm::radians(yaw), glm::vec3(0, 1, 0));
				context.viewMatrix = glm::translate(context.viewMatrix, glm::vec3(0, -lookHeight, 0));
				context.mapView = nullptr;
				context.data = &cameraRot;
				context.fbo = &fbo;

				// Real time, a frame every 1/60 s: the effects' clock steps one frame per 16 ms.
				int total = std::max(frames, (int)std::round(seconds * 60));
				std::vector<Cell> cells;
				json order = json::array();
				bool drawn = false;
				auto start = std::chrono::steady_clock::now();
				for (int f = 0, next = 0; f < total && next < frames; f++)
				{
					std::this_thread::sleep_until(start + std::chrono::microseconds(16667 * (f + 1)));
					context.time = (f + 1) / 60.0f;
					fbo.bind();
					glViewport(0, 0, size, size);
					glClearColor(background[0] / 255.0f, background[1] / 255.0f, background[2] / 255.0f, 1.0f);
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glDisable(GL_CULL_FACE);
					glEnable(GL_DEPTH_TEST);
					glEnable(GL_BLEND);
					glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
					NodeRenderer::render(&node, context);
					fbo.unbind();
					int captureAt = frames == 1 ? total - 1 : (int)std::round((total - 1) * next / (float)(frames - 1));
					if (f < captureAt)
						continue;
					char* rgb = fbo.saveToMemoryRaw();
					Cell cell(rgb, rgb + size * size * 3);
					delete[] rgb;
					for (size_t i = 0; i < cell.size() && !drawn; i += 3)
						drawn = cell[i] != background[0] || cell[i + 1] != background[1] || cell[i + 2] != background[2];
					cells.push_back(cell);
					order.push_back({ { "frame", next }, { "time", std::round((f + 1) / 60.0f * 100) / 100 } });
					next++;
				}
				json result = answer(cells, order, args, size);
				result["effect_id"] = id;
				result["drawn"] = drawn;
				if (!drawn)
					result["note"] = "nothing drawn: the editor shows this effect as a marker only (effects_find says how each is shown), or it's out of view (try a larger distance)";
				return result;
			});

		commands.add("textures.preview", "One picture of several textures side by side, to see what they are: a grid read left to right, top to bottom, in the order given (items gives each name's row and column, counted from 0 at the top left). Ground textures are square; edge and corner pieces show which side is which. Missing or unreadable names are listed and left blank.",
			previewArgs("textures", "필드바닥\\휘겔필드05.bmp", 128),
			[](BrowEdit*, const json& args)
			{
				int size = args.value("size", 128);
				std::vector<Cell> cells;
				json order = json::array();
				for (const auto& name : names(args, "textures"))
				{
					std::string file = util::utf8ToGame(name);
					std::replace(file.begin(), file.end(), '/', '\\');
					json item = { { "texture", name } };
					Cell cell = emptyCell(size);
					if (std::istream* is = util::FileIO::open("data\\texture\\" + file))
					{
						std::string bytes((std::istreambuf_iterator<char>(*is)), std::istreambuf_iterator<char>());
						delete is;
						int w = 0, h = 0, comp = 0;
						unsigned char* rgba = stbi_load_from_memory((const stbi_uc*)bytes.data(), (int)bytes.size(), &w, &h, &comp, 4);
						if (rgba)
						{
							cell = fitImage(rgba, w, h, size);
							item["pixels"] = { w, h };
							stbi_image_free(rgba);
						}
						else
							item["missing"] = "unreadable";
					}
					else
						item["missing"] = "not found";
					cells.push_back(cell);
					order.push_back(item);
				}
				return answer(cells, order, args, size);
			});

		commands.add("models.preview", "One picture of several models side by side, each as the map shows it unturned (rotation 0), seen from the south-west and above: the side the map's camera sees first, the right way round: a grid read left to right, top to bottom, in the order given (items gives each name's row and column from the top left, and its size in cells). Each model is scaled to fill its picture, so compare sizes from items, not the picture.",
			previewArgs("models", "나무잡초꽃\\나무03.rsm", 160),
			[](BrowEdit* browEdit, const json& args)
			{
				int size = args.value("size", 160);
				std::vector<Cell> cells;
				json order = json::array();
				gl::FBO fbo(size, size, true);
				for (const auto& name : names(args, "models"))
				{
					std::string file = util::utf8ToGame(name);
					std::replace(file.begin(), file.end(), '/', '\\');
					json item = { { "model", name } };
					if (!util::FileIO::exists("data\\model\\" + file))
					{
						item["missing"] = "not found";
						cells.push_back(emptyCell(size));
						order.push_back(item);
						continue;
					}
					Node node;
					auto rsm = util::ResourceManager<Rsm>::load("data\\model\\" + file);
					node.addComponent(rsm);
					auto renderer = new RsmRenderer();
					node.addComponent(renderer);
					if (!rsm->loaded)
					{
						item["missing"] = "unreadable";
						cells.push_back(emptyCell(size));
						order.push_back(item);
						continue;
					}
					glm::vec3 extent = rsm->realbbmax - rsm->realbbmin;
					item["width"] = std::round(std::abs(extent.x) / 5 * 10) / 10;
					item["depth"] = std::round(std::abs(extent.z) / 5 * 10) / 10;
					item["height"] = std::round(std::abs(extent.y) * 10) / 10;

					// As the map shows the model unturned, seen from the south-west, above: the
					// side the map's camera sees first (it looks north), the right way round.
					NodeRenderContext context;
					// The picker's distance, from the larger of the model's two boxes (some
					// models' drawn box is much smaller than the model).
					float reach = glm::max(rsm->drawnbbrange.x, glm::max(rsm->drawnbbrange.y, rsm->drawnbbrange.z));
					reach = glm::max(reach, 0.5f * glm::max(std::abs(extent.x), glm::max(std::abs(extent.y), std::abs(extent.z))));
					float distance = 2.5f * reach;
					// World axes as the map's: x east, y up, z south. The camera 30 degrees
					// west of south, 45 above.
					float turn = glm::radians(30.0f);
					context.projectionMatrix = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 5000.0f);
					context.viewMatrix = glm::lookAt(glm::vec3(-distance * glm::sin(turn), distance, distance * glm::cos(turn)), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
					// The model's own space is y down and z north; the map turns it (RsmRenderer::
					// calculateMatrix: z flipped, then y), here half a turn about x.
					glm::mat4 mat = glm::scale(glm::mat4(1.0f), glm::vec3(1, -1, -1));
					if (rsm->version >= 0x202)
					{
						mat = glm::scale(mat, glm::vec3(1, -1, 1));
						renderer->reverseCullFace = true;
					}
					mat = glm::translate(mat, glm::vec3(-rsm->realbbrange.x, rsm->realbbrange.y, -rsm->realbbrange.z));
					renderer->matrixCache = mat;
					renderer->matrixCached = true;
					context.fbo = &fbo;

					fbo.bind();
					glViewport(0, 0, size, size);
					glClearColor(background[0] / 255.0f, background[1] / 255.0f, background[2] / 255.0f, 1.0f);
					glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
					glDisable(GL_CULL_FACE);
					glEnable(GL_DEPTH_TEST);
					glEnable(GL_BLEND);
					glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
					// The model shader's switches are shared with the map views, which set them
					// each frame: set them here (no fog: without a map it would cover all) and
					// put them back.
					auto shared = RsmRenderer::RsmRenderContext::getInstance();
					bool lighting = shared->viewLighting, textures = shared->viewTextures, fog = shared->viewFog, culling = shared->enableFaceCulling;
					shared->viewLighting = false;
					shared->viewTextures = true;
					shared->viewFog = false;
					shared->enableFaceCulling = false; // both sides: a bench's slats are single faces
					NodeRenderer::render(&node, context);
					shared->viewLighting = lighting;
					shared->viewTextures = textures;
					shared->viewFog = fog;
					shared->enableFaceCulling = culling;
					fbo.unbind();

					// saveToMemoryRaw gives the rows top first, as the picture is.
					char* rgb = fbo.saveToMemoryRaw();
					Cell cell(rgb, rgb + size * size * 3);
					delete[] rgb;
					cells.push_back(cell);
					order.push_back(item);
				}
				return answer(cells, order, args, size);
			});
	}
}
