// Remote commands for cinematic mode: the camera shot (its path and what it looks at),
// pictures at a time, a check of the path, and recording it (docs/Roadmap.md, M12).
#include "EditorAccess.h"
#include "Coordinates.h"

#include <browedit/BrowEdit.h>
#include <browedit/Cinematic.h>
#include <browedit/CinematicRecorder.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/actions/CinematicChangeAction.h>
#include <browedit/components/Gnd.h>
#include <browedit/components/Rsw.h>
#include <browedit/math/Ray.h>
#include <browedit/platform/Paths.h>

#include <algorithm>
#include <cmath>
#include <map>

using nlohmann::json;

extern float timeSelected;

namespace remote
{
	namespace
	{
		float round2(float f) { return std::round(f * 100) / 100; }

		Gnd* groundOf(Map* map)
		{
			auto gnd = map->rootNode->getComponent<Gnd>();
			if (!gnd)
				throw Error("editor", "the map has no ground");
			return gnd;
		}

		json cellJson(const glm::vec3& world, const Gnd* gnd)
		{
			glm::vec2 cell = coordinates::worldToCell(world, gnd->width, gnd->height);
			return { { "x", round2(cell.x) }, { "y", round2(cell.y) }, { "height", round2(world.y) } };
		}

		// A curve handle (world units) in cells and height, and back.
		json handleJson(const glm::vec3& h)
		{
			return { { "x", round2(h.x / coordinates::cellSize) }, { "y", round2(-h.z / coordinates::cellSize) }, { "height", round2(h.y) } };
		}
		glm::vec3 handleFrom(const json& j)
		{
			return glm::vec3(j.value("x", 0.0f) * coordinates::cellSize, j.value("height", 0.0f), -j.value("y", 0.0f) * coordinates::cellSize);
		}

		const char* focusName(Rsw::CameraTarget::LookAt lookAt)
		{
			switch (lookAt)
			{
			case Rsw::CameraTarget::LookAt::Point: return "point";
			case Rsw::CameraTarget::LookAt::Direction: return "movement";
			default: return "fixed";
			}
		}

		json shotJson(Rsw* rsw, const Gnd* gnd)
		{
			json positions = json::array(), rotations = json::array();
			if (rsw->cinematicTracks.size() > 0)
				for (auto f : rsw->cinematicTracks[0].frames)
					if (auto p = dynamic_cast<cinematic::PositionFrame*>(f))
					{
						json j = cellJson(p->data.first, gnd);
						j["time"] = round2(p->time);
						j["curve"] = handleJson(p->data.second);
						positions.push_back(j);
					}
			if (rsw->cinematicTracks.size() > 1)
				for (auto f : rsw->cinematicTracks[1].frames)
					if (auto r = dynamic_cast<cinematic::RotationFrame*>(f))
					{
						json j = { { "time", round2(r->time) }, { "focus", focusName(r->data.lookAt) }, { "turn_speed", round2(r->data.turnSpeed) } };
						if (r->data.lookAt == Rsw::CameraTarget::LookAt::Point)
							j["point"] = cellJson(r->data.point, gnd);
						else
						{
							glm::vec2 yp = cinematic::yawPitchOfAngle(r->data.angle);
							j["yaw"] = round2(yp.x);
							j["pitch"] = round2(yp.y);
						}
						rotations.push_back(j);
					}
			return { { "length", round2(rsw->cinematicLength) }, { "positions", positions }, { "rotations", rotations } };
		}

		json cellArg(const std::string& what)
		{
			return { { "type", "object" },
				{ "properties", { { "x", numberArg("Cell x") }, { "y", numberArg("Cell y") }, { "height", numberArg("Height, up positive") } } },
				{ "description", what } };
		}

		void sortTrack(Rsw::Track& track)
		{
			std::stable_sort(track.frames.begin(), track.frames.end(), [](Rsw::KeyFrame* a, Rsw::KeyFrame* b) { return a->time < b->time; });
		}

		Rsw::Track positionsFrom(Map* map, const Gnd* gnd, const json& list)
		{
			if (list.empty())
				throw Error("arguments", "args.positions: at least one");
			std::vector<const json*> sorted;
			for (const auto& j : list)
				sorted.push_back(&j);
			std::stable_sort(sorted.begin(), sorted.end(), [](const json* a, const json* b) { return (*a)["time"].get<float>() < (*b)["time"].get<float>(); });
			std::vector<glm::vec3> points;
			for (auto j : sorted)
				points.push_back(coordinates::cellToWorld(glm::vec2((*j)["x"].get<float>(), (*j)["y"].get<float>()), (*j)["height"].get<float>(), gnd->width, gnd->height));
			auto smooth = cinematic::smoothHandles(points);
			Rsw::Track track{ "Camera Position" };
			for (size_t i = 0; i < sorted.size(); i++)
			{
				const json& j = *sorted[i];
				glm::vec3 handle = j.contains("curve") ? handleFrom(j["curve"]) : smooth[i];
				track.frames.push_back(new cinematic::PositionFrame(j["time"].get<float>(), { points[i], handle }));
			}
			return track;
		}

		Rsw::Track rotationsFrom(Map* map, const Gnd* gnd, const json& list)
		{
			Rsw::Track track{ "Camera Rotation" };
			for (const auto& j : list)
			{
				std::string focus = j["focus"];
				float speed = j.value("turn_speed", 1.0f);
				Rsw::CameraTarget target;
				if (focus == "point")
				{
					if (!j.contains("point"))
						throw Error("arguments", "args.rotations: focus point needs a point");
					const json& p = j["point"];
					float x = p["x"], y = p["y"];
					float height = p.contains("height") ? p["height"].get<float>() : groundHeight(map, x, y);
					target = Rsw::CameraTarget(coordinates::cellToWorld(glm::vec2(x, y), height, gnd->width, gnd->height), speed);
				}
				else
				{
					target = Rsw::CameraTarget(cinematic::angleFromYawPitch(j.value("yaw", 0.0f), j.value("pitch", 0.0f)), speed);
					if (focus == "fixed")
						target.lookAt = Rsw::CameraTarget::LookAt::FixedDirection;
				}
				track.frames.push_back(new cinematic::RotationFrame(j["time"].get<float>(), target));
			}
			sortTrack(track);
			return track;
		}

		Rsw* shotOf(Map* map)
		{
			auto rsw = map->rootNode->getComponent<Rsw>();
			if (!rsw)
				throw Error("editor", "the map has no .rsw");
			return rsw;
		}

		void needPath(Rsw* rsw)
		{
			if (rsw->cinematicTracks.size() < 2 || rsw->cinematicTracks[0].frames.empty())
				throw Error("editor", "the map has no camera path: cinematic.set");
		}

		json recorderStatus(cinematic::Recorder* recorder)
		{
			if (!recorder)
				return { { "running", false }, { "message", "" } };
			return { { "running", recorder->running() }, { "frame", recorder->frame }, { "frames", recorder->frames },
				{ "progress", recorder->frames > 0 ? round2(recorder->frame / (float)recorder->frames) : 0.0f },
				{ "file", recorder->settings.file }, { "message", recorder->message }, { "failed", recorder->failed } };
		}
	}

	void addCinematicCommands(Commands& commands)
	{
		commands.add("cinematic.get", "The active map's camera shot (cinematic mode): its length in seconds, the camera's positions (time, cell x, y, height, and the curve handle in cells: which way the path goes through the point, the longer the wider it swings) and rotations (time; focus point: looks at a point, movement: where it's going, turned by yaw and pitch, fixed: one way, yaw and pitch as view.look_at's; turn_speed in radians a second, how fast it turns to this keyframe's target).",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				Map* map = activeMap(browEdit);
				return shotJson(shotOf(map), groundOf(map));
			});

		json position = { { "type", "object" }, { "required", { "time", "x", "y", "height" } },
			{ "properties", { { "time", numberArg("Seconds") }, { "x", numberArg("Cell x") }, { "y", numberArg("Cell y") }, { "height", numberArg("Height, up positive") },
				{ "curve", cellArg("The curve handle in cells and height (default: a smooth path through the points)") } } } };
		json rotation = { { "type", "object" }, { "required", { "time", "focus" } },
			{ "properties", { { "time", numberArg("Seconds") },
				{ "focus", { { "type", "string" }, { "enum", { "point", "movement", "fixed" } }, { "description", "point: look at a point; movement: where the camera goes; fixed: one way" } } },
				{ "point", cellArg("For focus point (height default: the ground there)") },
				{ "yaw", numberArg("Degrees: fixed, the way it looks as view.look_at's yaw; movement, a turn away from it (default 0)") },
				{ "pitch", numberArg("Degrees down (default 0)") },
				{ "turn_speed", { { "type", "number" }, { "minimum", 0 }, { "maximum", 100 }, { "description", "Radians a second to turn to this target (default 1)" } } } } } };
		commands.add("cinematic.set", "Sets the active map's camera shot: the length, and the positions or rotations given replace that whole track (see cinematic.get). Positions without a curve get a smooth path through them. With no rotations yet, the camera looks where it's going. The length grows to the last keyframe if shorter. One undo step.",
			{ { "type", "object" },
			  { "properties", {
				{ "length", { { "type", "number" }, { "minimum", 0 }, { "maximum", 3600 }, { "description", "Seconds" } } },
				{ "positions", { { "type", "array" }, { "items", position } } },
				{ "rotations", { { "type", "array" }, { "items", rotation } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto rsw = shotOf(map);
				auto gnd = groundOf(map);
				if (!args.contains("length") && !args.contains("positions") && !args.contains("rotations"))
					throw Error("arguments", "args: nothing to change");
				for (const char* list : { "positions", "rotations" })
					if (args.contains(list))
						for (const auto& f : args[list])
							if (f["time"].get<float>() < 0)
								throw Error("arguments", std::string("args.") + list + ": times from 0");

				auto tracks = cinematic::copyTracks(rsw->cinematicTracks);
				while (tracks.size() < 2)
					tracks.push_back(Rsw::Track{ tracks.empty() ? "Camera Position" : "Camera Rotation" });
				try
				{
					if (args.contains("positions"))
					{
						auto track = positionsFrom(map, gnd, args["positions"]);
						for (auto f : tracks[0].frames)
							delete f;
						tracks[0] = track;
					}
					if (args.contains("rotations"))
					{
						auto track = rotationsFrom(map, gnd, args["rotations"]);
						for (auto f : tracks[1].frames)
							delete f;
						tracks[1] = track;
					}
					if (tracks[1].frames.empty())
						tracks[1].frames.push_back(new cinematic::RotationFrame(0, Rsw::CameraTarget(glm::quat(-1, 0, 0, 0), 1.0f)));
				}
				catch (...)
				{
					cinematic::freeTracks(tracks);
					throw;
				}
				float length = args.value("length", rsw->cinematicLength);
				for (auto& t : tracks)
					if (!t.frames.empty())
						length = std::max(length, t.frames.back()->time);
				map->doAction(new CinematicChangeAction(rsw, length, tracks), browEdit);
				cinematic::freeTracks(tracks);
				return shotJson(rsw, gnd);
			});

		json frameProperties = pictureProperties();
		frameProperties["time"] = numberArg("Seconds into the shot");
		commands.add("cinematic.frame", "A picture of what the shot's camera sees at a time, without recording: the same switches as view.screenshot. Also where the camera is then and which way it looks.",
			{ { "type", "object" }, { "required", { "time" } }, { "properties", frameProperties } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				auto rsw = shotOf(view->map);
				auto gnd = groundOf(view->map);
				needPath(rsw);
				float time = args["time"];
				float savedTime = timeSelected;
				bool savedPlay = view->cinematicPlay;
				timeSelected = time;
				view->cinematicPlay = true;
				json result;
				try
				{
					result = picture(browEdit, view, args);
				}
				catch (...)
				{
					timeSelected = savedTime;
					view->cinematicPlay = savedPlay;
					throw;
				}
				timeSelected = savedTime;
				view->cinematicPlay = savedPlay;
				glm::vec3 forward = cinematic::forwardAt(rsw->cinematicTracks[0], rsw->cinematicTracks[1], time);
				auto orbit = cinematic::orbitFrom(glm::vec3(0), forward, 1);
				result["time"] = time;
				result["camera"] = cellJson(cinematic::positionAt(rsw->cinematicTracks[0], time), gnd);
				result["camera"]["yaw"] = round2(orbit.yaw);
				result["camera"]["pitch"] = round2(orbit.pitch);
				return result;
			});

		commands.add("cinematic.check", "Checks the shot's path, every step seconds (default 0.1): where the camera goes through a model (a tree over a road, a roof) or under the ground. Each problem with the time it starts and ends.",
			{ { "type", "object" },
			  { "properties", { { "step", { { "type", "number" }, { "minimum", 0.01 }, { "maximum", 10 }, { "description", "Seconds between samples (default 0.1)" } } } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				Map* map = activeMap(browEdit);
				auto rsw = shotOf(map);
				auto gnd = groundOf(map);
				needPath(rsw);
				const auto& positions = rsw->cinematicTracks[0];
				float step = args.value("step", 0.1f);
				float length = std::max(rsw->cinematicLength, positions.frames.back()->time);

				std::map<Node*, int> ids;
				for (const auto& ref : listObjects(map))
					ids[ref.node] = ref.id;
				// Problems as time ranges: the same model (or the ground) at samples next to
				// each other is one problem.
				struct Range { float from, to; };
				std::map<Node*, std::vector<Range>> through;   // nullptr: under the ground
				auto note = [&](Node* node, float t0, float t1)
				{
					auto& ranges = through[node];
					if (!ranges.empty() && ranges.back().to >= t0 - step * 0.5f)
						ranges.back().to = t1;
					else
						ranges.push_back({ t0, t1 });
				};
				int samples = 0;
				for (float t = 0; t < length; t += step)
				{
					float t1 = std::min(t + step, length);
					glm::vec3 a = cinematic::positionAt(positions, t), b = cinematic::positionAt(positions, t1);
					samples++;
					glm::vec2 cell = coordinates::worldToCell(a, gnd->width, gnd->height);
					if (a.y < groundHeight(map, cell.x, cell.y) + 1)
						note(nullptr, t, t1);
					float d = glm::distance(a, b);
					if (d < 1e-4f)
						continue;
					math::Ray ray(a, (b - a) / d);
					for (auto& hit : map->rootNode->getCollisions(ray))
					{
						bool onSegment = false;
						for (auto& p : hit.second)
							if (glm::dot(p - a, b - a) >= 0 && glm::distance(a, p) <= d)
								onSegment = true;
						if (onSegment && ids.count(hit.first))
							note(hit.first, t, t1);
					}
				}
				json problems = json::array();
				for (auto& [node, ranges] : through)
					for (auto& r : ranges)
					{
						json p = { { "from", round2(r.from) }, { "to", round2(r.to) } };
						glm::vec3 where = cinematic::positionAt(positions, r.from);
						p["at"] = cellJson(where, gnd);
						if (node)
						{
							auto summary = objectSummary(map, findObject(map, ids[node]));
							p["what"] = "model";
							p["object"] = summary["id"];
							p["name"] = summary["name"];
							if (summary.contains("model"))
								p["model"] = summary["model"];
						}
						else
							p["what"] = "ground";
						problems.push_back(p);
					}
				std::stable_sort(problems.begin(), problems.end(), [](const json& a, const json& b) { return a["from"].get<float>() < b["from"].get<float>(); });
				return json{ { "ok", problems.empty() }, { "samples", samples }, { "problems", problems } };
			});

		commands.add("cinematic.record", "Records the active map's shot to a video with ffmpeg (on the PATH or set in the configuration). Starts it and answers at once; cinematic.status reports progress until running is false; cinematic.cancel stops it. file: default the map's name with .mp4 next to the map in the RO folder; codec h264 (default, plays everywhere) or h265; quality is ffmpeg's crf, lower is better (default 23); from and to in seconds (default the whole shot).",
			{ { "type", "object" },
			  { "properties", {
				{ "file", stringArg("Where to save the video (a path on this computer)") },
				{ "fps", { { "type", "number" }, { "minimum", 1 }, { "maximum", 120 }, { "description", "Frames a second (default 30)" } } },
				{ "width", integerArg("Pixels (default 1920)", 64, 7680) },
				{ "height", integerArg("Pixels (default 1080)", 64, 4320) },
				{ "codec", { { "type", "string" }, { "enum", { "h264", "h265" } }, { "description", "h264 (default) or h265" } } },
				{ "quality", integerArg("ffmpeg's crf (default 23; lower is better)", 0, 51) },
				{ "from", numberArg("Seconds (default 0)") },
				{ "to", numberArg("Seconds (default the shot's length)") } } } },
			[](BrowEdit* browEdit, const json& args)
			{
				MapView* view = activeView(browEdit);
				if (browEdit->recorder && browEdit->recorder->running())
					throw Error("editor", "a recording is already running: cinematic.status");
				cinematic::RecordSettings s;
				std::string codec = args.value("codec", std::string("h264"));
				s.codec = codec;
				if (args.contains("file"))
					s.file = args["file"];
				else
				{
					std::string base = view->map->name;
					if (base.size() > 4 && base.substr(base.size() - 4) == ".rsw")
						base = base.substr(0, base.size() - 4);
					s.file = platform::diskPath(browEdit->config.ropath + base) + ".mp4";
				}
				s.fps = args.value("fps", 30.0f);
				s.width = args.value("width", 1920);
				s.height = args.value("height", 1080);
				s.quality = args.value("quality", 23);
				s.from = args.value("from", 0.0f);
				s.to = args.value("to", -1.0f);
				if (!browEdit->recorder)
					browEdit->recorder = new cinematic::Recorder();
				std::string error;
				if (!browEdit->recorder->start(browEdit, view, s, error))
					throw Error("editor", error);
				return recorderStatus(browEdit->recorder);
			});

		commands.add("cinematic.status", "Whether a recording is running, the frame it's at, and after it ends what happened: message (Saved <file>, or why it failed, with ffmpeg's last output) and failed.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&) { return recorderStatus(browEdit->recorder); });

		commands.add("cinematic.cancel", "Stops a recording that is running; the video so far may be unplayable.",
			{ { "type", "object" } },
			[](BrowEdit* browEdit, const json&)
			{
				if (!browEdit->recorder || !browEdit->recorder->running())
					throw Error("editor", "no recording is running");
				browEdit->recorder->cancel();
				return recorderStatus(browEdit->recorder);
			});
	}
}
