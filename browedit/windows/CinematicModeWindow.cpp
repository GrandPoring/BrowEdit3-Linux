#define IMGUI_DEFINE_MATH_OPERATORS
#include <browedit/BrowEdit.h>
#include <browedit/Icons.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/gl/Texture.h>
#include <browedit/gl/FBO.h>
#include <browedit/components/Rsw.h>
#include <browedit/components/Gnd.h>
#include <browedit/Cinematic.h>
#include <browedit/remote/Coordinates.h>
#include <browedit/util/Util.h>
#include <imGuIZMOquat.h>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>
#include <stb/stb_image_write.h>
#include <browedit/platform/Paths.h>
#include <browedit/platform/Process.h>
#include <chrono>
#include <iostream>
#include <thread>

float timelineScale = 100;
float rowHeight = 25;
float leftAreaSize = 200;
float timeSelected = 1;
int selectedKeyFrame = -1;
int selectedTrack = -1;
bool playing = true;

namespace
{
	cinematic::Orbit orbitOf(const MapView& view)
	{
		return { view.cameraCenter, view.cameraDistance, view.cameraRot.x, view.cameraRot.y };
	}

	void sortAndSelect(Rsw::Track& track, int trackIndex, Rsw::KeyFrame* keyframe)
	{
		std::sort(track.frames.begin(), track.frames.end(), [](Rsw::KeyFrame* a, Rsw::KeyFrame* b) { return a->time < b->time; });
		for (int i = 0; i < (int)track.frames.size(); i++)
			if (track.frames[i] == keyframe)
			{
				selectedTrack = trackIndex;
				selectedKeyFrame = i;
			}
	}

	// A keyframe at this time on a track: the one already there (within 0.05 s), or a new one.
	template<class Frame, class Data>
	Frame* keyframeAt(Rsw::Track& track, float time, const Data& data)
	{
		for (auto f : track.frames)
			if (std::abs(f->time - time) < 0.05f)
				if (auto frame = dynamic_cast<Frame*>(f))
				{
					frame->data = data;
					return frame;
				}
		auto frame = new Frame(time, data);
		track.frames.push_back(frame);
		return frame;
	}

	// The editor camera as keyframes: where it is, and the point it looks at.
	void keyframesFromCamera(Rsw* rsw, const MapView& view, float time)
	{
		auto orbit = orbitOf(view);
		glm::vec3 eye = cinematic::eyeOf(orbit), forward = cinematic::forwardOf(orbit);
		auto position = keyframeAt<cinematic::PositionFrame>(rsw->cinematicTracks[0], time, std::pair<glm::vec3, glm::vec3>(eye, forward * 50.0f));
		keyframeAt<cinematic::RotationFrame>(rsw->cinematicTracks[1], time, Rsw::CameraTarget(view.cameraCenter, 1.0f));
		sortAndSelect(rsw->cinematicTracks[1], 1, nullptr);
		sortAndSelect(rsw->cinematicTracks[0], 0, position);
	}

	bool endsWith(const std::string& s, const std::string& end)
	{
		return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
	}

	// Keyframe properties in cells and height, as the rest of the editor; world units in the
	// tooltips (upstream showed world units, with z running north to south).
	void cellEditor(const char* label, glm::vec3& world, const Gnd* gnd, const char* tooltip)
	{
		glm::vec2 cell = remote::coordinates::worldToCell(world, gnd->width, gnd->height);
		float v[3] = { cell.x, cell.y, world.y };
		if (ImGui::DragFloat3(label, v, 0.1f))
			world = remote::coordinates::cellToWorld(glm::vec2(v[0], v[1]), v[2], gnd->width, gnd->height);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("%s\nWorld: %.1f, %.1f, %.1f", tooltip, world.x, world.y, world.z);
	}

	void positionEditor(cinematic::PositionFrame* frame, const Gnd* gnd)
	{
		ImGui::DragFloat("Time", &frame->time, 0.1f, 0.0f, 1000.0f);
		cellEditor("Cell x, y, height", frame->data.first, gnd, "Where the camera is at this time.");
		glm::vec3& handle = frame->data.second;
		float c[3] = { handle.x / remote::coordinates::cellSize, -handle.z / remote::coordinates::cellSize, handle.y };
		if (ImGui::DragFloat3("Curve (cells x, y, height)", c, 0.1f))
			handle = glm::vec3(c[0] * remote::coordinates::cellSize, c[2], -c[1] * remote::coordinates::cellSize);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("Which way the path goes through this point; the longer, the wider it swings.");
		ImGui::gizmo3D("Curve direction", handle);
	}

	void rotationEditor(cinematic::RotationFrame* frame, const Gnd* gnd)
	{
		ImGui::DragFloat("Time", &frame->time, 0.1f, 0.0f, 1000.0f);
		auto& data = frame->data;
		ImGui::Combo("Focus", (int*)&data.lookAt, "Look at a point\0Look where it's going\0Fixed direction\0");
		if (data.lookAt == Rsw::CameraTarget::LookAt::Point)
			cellEditor("Look at (cell x, y, height)", data.point, gnd, "The point the camera turns to.");
		else
		{
			ImGui::gizmo3D(data.lookAt == Rsw::CameraTarget::LookAt::Direction ? "Turn from the movement" : "Direction", data.angle);
			ImGui::DragFloat4("Quaternion", glm::value_ptr(data.angle), 0.01f, -1.0f, 1.0f);
		}
		ImGui::DragFloat("Turn speed", &data.turnSpeed, 0.01f, 0.0f, 10.0f);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("How fast the camera turns to this keyframe's target, in radians a second\n(about 1.6 is a quarter turn in a second).");
	}
}


void BrowEdit::showCinematicModeWindow()
{
	if (!activeMapView)
		return;
	auto rsw = activeMapView->map->rootNode->getComponent<Rsw>();

	// With no length, upstream's fmod by 0 made the time NaN, and it stayed NaN: the camera
	// and its path didn't show even after a length was set.
	if (playing && rsw->cinematicLength > 0)
		timeSelected = (float)std::fmod(timeSelected + ImGui::GetIO().DeltaTime, rsw->cinematicLength);
	if (!std::isfinite(timeSelected))
		timeSelected = 0;
	if (rsw->cinematicTracks.size() < 2) // a first keyframe where the editor's camera is (upstream: a corner of the map)
	{
		rsw->cinematicTracks.clear();
		rsw->cinematicTracks.push_back(Rsw::Track{ "Camera Position" });
		rsw->cinematicTracks.push_back(Rsw::Track{ "Camera Rotation" });
		if (rsw->cinematicLength <= 0)
			rsw->cinematicLength = 10;
		keyframesFromCamera(rsw, *activeMapView, 0);
	}
	auto gnd = activeMapView->map->rootNode->getComponent<Gnd>();
	static std::string recordMessage;
	static bool recordFailed = false;

	// A size and place for a first run (with nothing in it, upstream's properties window came up
	// 32 pixels wide, under this one).
	ImGui::SetNextWindowPos(ImVec2(60, 60), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(760, 280), ImGuiCond_FirstUseEver);
	ImGui::Begin("Cinematic Mode");
	if (!activeMapView)
	{
		ImGui::End();
		return;
	}

	ImGui::SetNextItemWidth(150);
	ImGui::DragFloat("##CurrentTime", &timeSelected, 0.1f, 0, 10000.0f);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Animation time");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(150);
	ImGui::DragFloat("##Length", &rsw->cinematicLength, 0.1f, 0, 10000.0f);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Animation length");
	ImGui::SameLine();
	if (toolBarButton("Prev", ICON_PREV, "Previous Keyframe", ImVec4(1,1,1,1)))
	{
		if (selectedTrack >= 0 && selectedTrack < rsw->cinematicTracks.size() && selectedKeyFrame > 0)
			selectedKeyFrame--;
	}
	ImGui::SameLine();
	if (toolBarButton("PlayPause", playing ? ICON_PAUSE : ICON_PLAY, "Play / Pause", ImVec4(1, 1, 1, 1)))
		playing = !playing;
	ImGui::SameLine();
	if (toolBarButton("Next", ICON_NEXT, "Nexts Keyframe", ImVec4(1, 1, 1, 1)))
	{
		if (selectedTrack >= 0 && selectedTrack < rsw->cinematicTracks.size() && selectedKeyFrame < rsw->cinematicTracks[selectedTrack].frames.size()-1)
			selectedKeyFrame++;
	}
	ImGui::SameLine();
	ImGui::Checkbox("##preview", &activeMapView->cinematicPlay);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Preview animation in main viewport");
	ImGui::SameLine();
	if (ImGui::Button("Add at camera"))
		keyframesFromCamera(rsw, *activeMapView, timeSelected);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Keyframes at this time from the editor's camera: where it is, and the point it looks at");
	ImGui::SameLine();
	if (ImGui::Button("Go to camera") && !rsw->cinematicTracks[0].frames.empty())
	{
		auto orbit = cinematic::orbitFrom(cinematic::positionAt(rsw->cinematicTracks[0], timeSelected),
			cinematic::forwardAt(rsw->cinematicTracks[0], rsw->cinematicTracks[1], timeSelected), glm::clamp(activeMapView->cameraDistance, 30.0f, 300.0f));
		activeMapView->cameraCenter = activeMapView->cameraTargetPos = orbit.center;
		activeMapView->cameraDistance = orbit.distance;
		activeMapView->cameraRot = glm::vec2(glm::clamp(orbit.pitch, 0.0f, 90.0f), orbit.yaw);
	}
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Moves the editor's camera to the cinematic camera at this time");
	ImGui::SameLine();
	if (toolBarButton("Record", ICON_REC, "Record a video", ImVec4(1, 1, 1, 1)))
	{
		ImGui::OpenPopup("RecordVideo");
	}
	if (ImGui::BeginPopupModal("RecordVideo"))
	{
		static float fps = 30;
		static int quality = 23;
		static int codec = 0;   // 0: H.264 (.mp4, plays everywhere), 1: H.265 (.mkv)
		static std::string videoFile;
		static std::string videoMap;
		static int resolution[2] = { 1920,1080 };
		const char* extensions[] = { ".mp4", ".mkv" };
		// Next to the map by default (upstream: video.mkv in the folder BrowEdit started from).
		if (videoFile.empty() || videoMap != activeMapView->map->name)
		{
			std::string base = activeMapView->map->name;
			if (endsWith(base, ".rsw"))
				base = base.substr(0, base.size() - 4);
			videoFile = platform::diskPath(config.ropath + base) + extensions[codec];
			videoMap = activeMapView->map->name;
		}
		ImGui::DragFloat("Fps", &fps, 1, 1, 120);
		ImGui::InputText("File", &videoFile);
		ImGui::SameLine();
		if (ImGui::Button("..."))
		{
			std::string chosen = util::SaveAsDialog(videoFile, codec == 0 ? "MP4 video\0*.mp4\0" : "Matroska video\0*.mkv\0");
			if (!chosen.empty())
				videoFile = chosen;
		}
		int previous = codec;
		ImGui::Combo("Codec", &codec, "H.264 (.mp4, plays everywhere)\0H.265 (.mkv, smaller)\0");
		if (codec != previous && endsWith(videoFile, extensions[previous]))
			videoFile = videoFile.substr(0, videoFile.size() - 4) + extensions[codec];
		ImGui::InputInt2("Resolution", resolution);
		ImGui::InputInt("Quality\n(lower = better)", &quality);
		
		if (ImGui::Button("Record"))
		{
			while(true) {
				// With no path set, use the ffmpeg on the PATH.
				std::string path = (config.ffmpegPath.empty() ? std::string("ffmpeg") : platform::diskPath(config.ffmpegPath)) + " ";
				path += "-y ";
				//path += "-f image2pipe ";
				//path += "-vcodec png ";
				path += "-f rawvideo ";
				path += "-s "+std::to_string(resolution[0]) + "x"+std::to_string(resolution[1]) + " -pix_fmt rgb24 ";
				path += "-r " + std::to_string(fps) + " "; // FPS
				path += "-i - ";
				path += "-pix_fmt yuv420p ";
				path += std::string("-c:v ") + (codec == 0 ? "libx264" : "libx265") + " -crf " + std::to_string(quality) + " ";
				path += "-pix_fmt yuv420p ";
				path += "-nostats ";
				path += cinematic::quoteArgument(videoFile);   // upstream passed it bare: a space split it

				// What ffmpeg says, kept to show if it fails (upstream: only on the console).
				static std::string ffmpegOutput;
				ffmpegOutput.clear();
				platform::PipedProcess ffmpeg;
				if (!ffmpeg.start(path, [](const char* data, size_t size) {
						std::cout << std::string(data, size);
						ffmpegOutput.append(data, size);
						if (ffmpegOutput.size() > 4000)
							ffmpegOutput.erase(0, ffmpegOutput.size() - 4000);
					}))
				{
					recordMessage = "Could not start ffmpeg (" + path.substr(0, path.find(' ')) + "). Set its path in the settings, or put it on the PATH.";
					recordFailed = true;
					break;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(100));

				int totalFrames = (int)(fps * rsw->cinematicLength);

				auto& mv = *activeMapView;
				mv.fbo->resize(resolution[0], resolution[1]);




				for (int i = 0; i < totalFrames; i++)
				{
					float time = i * 1.0f / fps;
					std::cout << "Frame\t" << i <<", "<< time << "s\t";

					mv.cinematicPlay = true;
					timeSelected = time;
					int len = resolution[0] * resolution[1] * 3;
					mv.render(this);
					//char* frameData = mv.fbo->saveToMemoryPng(len);
					char* frameData = mv.fbo->saveToMemoryRaw();
					std::cout << len << " bytes" << std::endl;
					ffmpeg.write(frameData, len);
					delete[] frameData;
				}
				int exitCode = ffmpeg.finish();
				activeMapView->cinematicPlay = false;
				if (exitCode != 0)
				{
					std::string tail = ffmpegOutput.size() > 600 ? ffmpegOutput.substr(ffmpegOutput.size() - 600) : ffmpegOutput;
					recordMessage = "ffmpeg stopped with code " + std::to_string(exitCode) + ":\n" + tail;
					recordFailed = true;
				}
				else
				{
					recordMessage = "Saved " + videoFile;
					recordFailed = false;
				}
				break;
			}
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
	if (!recordMessage.empty())
	{
		ImGui::TextColored(recordFailed ? ImVec4(1, 0.4f, 0.4f, 1) : ImVec4(0.6f, 1, 0.6f, 1), "%s", recordMessage.c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton("x"))
			recordMessage.clear();
	}


	if (rsw->cinematicLength > 0 && ImGui::BeginChild("KeyframeEditor", ImVec2(-1, 200), true, ImGuiWindowFlags_AlwaysHorizontalScrollbar))
	{
		const ImGuiStyle& style = ImGui::GetStyle();
		const ImGuiIO& IO = ImGui::GetIO();
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		auto window = ImGui::GetCurrentWindow();

		ImRect bb(window->DC.CursorPos, window->DC.CursorPos + ImVec2(leftAreaSize + timelineScale * rsw->cinematicLength, 100));
		ImGui::ItemSize(bb);
		if (!ImGui::ItemAdd(bb, NULL))
		{
			ImGui::EndChild();
			ImGui::End();
			return;
		}
		ImVec2 cursorPos = ImGui::GetCursorScreenPos();
		ImGui::RenderFrame(bb.Min, bb.Max, ImGui::GetColorU32(ImGuiCol_PopupBg, 1), true, style.FrameRounding);

		int trackIndex = 0;
		for (auto& track : rsw->cinematicTracks)
		{
			ImGui::RenderText(bb.Min + ImVec2(10, rowHeight + rowHeight * trackIndex + 2), track.name.c_str()); //todo: center
			ImGui::RenderFrame(bb.Min + ImVec2(leftAreaSize, rowHeight + rowHeight * trackIndex  +1), bb.Min + ImVec2(leftAreaSize + timelineScale * rsw->cinematicLength, rowHeight + rowHeight * trackIndex + rowHeight-2), ImGui::GetColorU32(ImGuiCol_FrameBg, 1), true, style.FrameRounding);
			if (ImGui::IsMouseHoveringRect(bb.Min + ImVec2(leftAreaSize, rowHeight + rowHeight * trackIndex + 1), bb.Min + ImVec2(leftAreaSize + timelineScale * rsw->cinematicLength, rowHeight + rowHeight * trackIndex + rowHeight - 2)) && ImGui::IsMouseDoubleClicked(0))
			{
				float t = (ImGui::GetMousePos().x - (bb.Min.x + leftAreaSize)) / (bb.GetWidth() - leftAreaSize) * rsw->cinematicLength;
				// Where the path is at that time, and the target the camera has then (upstream: at
				// world 0, 0, 0, which pulled the path to a corner of the map).
				Rsw::KeyFrame* keyframe = nullptr;
				const auto& positions = rsw->cinematicTracks[0];
				if (trackIndex == 0)
					keyframe = new cinematic::PositionFrame(t, std::pair<glm::vec3, glm::vec3>(cinematic::positionAt(positions, t), cinematic::movementAt(positions, t) * 50.0f));
				else if (trackIndex == 1)
				{
					auto s = cinematic::segmentAt(rsw->cinematicTracks[1], t);
					auto like = dynamic_cast<cinematic::RotationFrame*>(s.before);
					keyframe = new cinematic::RotationFrame(t, like ? like->data : Rsw::CameraTarget(activeMapView->cameraCenter, 1.0f));
				}
				rsw->cinematicTracks[trackIndex].frames.push_back(keyframe);
				selectedTrack = trackIndex;
				std::sort(rsw->cinematicTracks[selectedTrack].frames.begin(), rsw->cinematicTracks[selectedTrack].frames.end(), [](Rsw::KeyFrame* a, Rsw::KeyFrame* b) { return a->time < b->time; });
				for (auto i = 0; i < rsw->cinematicTracks[selectedTrack].frames.size(); i++)
					if (rsw->cinematicTracks[selectedTrack].frames[i] == keyframe)
						selectedKeyFrame = i;
			}
			trackIndex++;
		}

		for (int i = 0; i < rsw->cinematicLength; i++)
		{
			ImGui::RenderText(bb.Min + ImVec2(leftAreaSize + timelineScale * i + 4, 0), std::to_string(i).c_str());
			for (int ii = 0; ii < 10; ii++)
			{
				window->DrawList->AddLine(bb.Min + ImVec2(leftAreaSize + timelineScale * i + timelineScale / 10.0f * ii, rowHeight - 5), bb.Min + ImVec2(leftAreaSize + timelineScale * i + timelineScale / 10.0f * ii, rowHeight), ImGui::GetColorU32(ImGuiCol_TextDisabled, 1.0f));
				window->DrawList->AddLine(bb.Min + ImVec2(leftAreaSize + timelineScale * i + timelineScale / 10.0f * ii, rowHeight), bb.Min + ImVec2(leftAreaSize + timelineScale * i + timelineScale / 10.0f * ii, rowHeight * (rsw->cinematicTracks.size() + 1)), ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.5f));
			}
			window->DrawList->AddLine(bb.Min + ImVec2(leftAreaSize + timelineScale * i, 0), bb.Min + ImVec2(leftAreaSize + timelineScale * i, rowHeight * (rsw->cinematicTracks.size() + 1)), ImGui::GetColorU32(ImGuiCol_Text, 1));

		}

		trackIndex = 0;
		for (auto& track : rsw->cinematicTracks)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetColorU32(ImGuiCol_Button, 10));
			int keyframeIndex = 0;
			for (auto keyframe : track.frames)
			{
				ImGui::PushID(keyframe);
				bool selected = selectedTrack >= 0 && selectedTrack < rsw->cinematicTracks.size() && selectedKeyFrame >= 0 && selectedKeyFrame < rsw->cinematicTracks[selectedTrack].frames.size() && keyframe == rsw->cinematicTracks[selectedTrack].frames[selectedKeyFrame];
				if (selected)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetColorU32(ImGuiCol_PlotHistogram, 10));
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetColorU32(ImGuiCol_PlotHistogram, 10));
					ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetColorU32(ImGuiCol_PlotHistogram, 10));
				}
				ImGui::SetCursorScreenPos(bb.Min + ImVec2(leftAreaSize + timelineScale * keyframe->time - 5, rowHeight + rowHeight * trackIndex));
				if (ImGui::Button("##", ImVec2(10, rowHeight)))
				{
					selectedTrack = trackIndex;
					selectedKeyFrame = keyframeIndex;
				}
				if (ImGui::BeginPopupContextItem("KeyFramePopup"))
				{
					if (ImGui::MenuItem("Delete"))
					{
						if (track.frames.size() > 1)
						{
							ImGui::EndPopup();
							track.frames.erase(track.frames.begin() + keyframeIndex);
							keyframeIndex--;
							if (selected)
								ImGui::PopStyleColor(3);
							ImGui::PopID();
							continue;
						}
					}
					ImGui::EndPopup();
				}
				if (ImGui::IsMouseDragging(ImGuiMouseButton_Left) && ImGui::IsItemActive() && selected)
				{
					keyframe->time += ImGui::GetIO().MouseDelta.x / (bb.GetWidth()-leftAreaSize) * rsw->cinematicLength;
					std::sort(rsw->cinematicTracks[selectedTrack].frames.begin(), rsw->cinematicTracks[selectedTrack].frames.end(), [](Rsw::KeyFrame* a, Rsw::KeyFrame* b) { return a->time < b->time; });
					for (auto i = 0; i < rsw->cinematicTracks[selectedTrack].frames.size(); i++)
						if (rsw->cinematicTracks[selectedTrack].frames[i] == keyframe)
							selectedKeyFrame = i;
				}
				if (selected)
					ImGui::PopStyleColor(3);
				keyframeIndex++;
				ImGui::PopID();
			}
			ImGui::PopStyleColor();
			trackIndex++;
		}

		window->DrawList->AddLine(bb.Min + ImVec2(leftAreaSize + timelineScale * timeSelected, 0), bb.Min + ImVec2(leftAreaSize + timelineScale * timeSelected, rowHeight * (rsw->cinematicTracks.size() + 1)), ImGui::GetColorU32(ImGuiCol_Text, 1));
		ImGui::SetCursorScreenPos(bb.Min + ImVec2(leftAreaSize, 0));
		ImGui::InvisibleButton("##", ImVec2(timelineScale * rsw->cinematicLength, rowHeight));
		if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			timeSelected = (ImGui::GetMousePos().x - (bb.Min.x+leftAreaSize)) / (bb.GetWidth() - leftAreaSize) * rsw->cinematicLength;
			if (timeSelected > rsw->cinematicLength)
				timeSelected = rsw->cinematicLength;
			if (timeSelected < 0)
				timeSelected = 0;
		}


		ImGui::SetCursorScreenPos(cursorPos);


		ImGui::EndChild();
	}

	ImGui::End();


	ImGui::SetNextWindowPos(ImVec2(60, 350), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(420, 300), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Cinematic Mode Properties"))
	{
		bool selected = selectedTrack >= 0 && selectedTrack < rsw->cinematicTracks.size() && selectedKeyFrame >= 0 && selectedKeyFrame < rsw->cinematicTracks[selectedTrack].frames.size();
		if (selected)
		{
			auto keyFrame = rsw->cinematicTracks[selectedTrack].frames[selectedKeyFrame];
			float before = keyFrame->time;
			if (auto p = dynamic_cast<cinematic::PositionFrame*>(keyFrame); p && gnd)
				positionEditor(p, gnd);
			else if (auto r = dynamic_cast<cinematic::RotationFrame*>(keyFrame); r && gnd)
				rotationEditor(r, gnd);
			else
				keyFrame->buildEditor();
			if (keyFrame->time != before)   // keep the track in time order
				sortAndSelect(rsw->cinematicTracks[selectedTrack], selectedTrack, keyFrame);
		}
	}
	ImGui::End();   // always, as ImGui needs (upstream: only when the window was open)

}