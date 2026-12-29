#include "CinematicRecorder.h"

#include <browedit/BrowEdit.h>
#include <browedit/Map.h>
#include <browedit/MapView.h>
#include <browedit/Node.h>
#include <browedit/components/Rsw.h>
#include <browedit/gl/FBO.h>
#include <browedit/platform/Paths.h>
#include <browedit/platform/Process.h>

#include <GLFW/glfw3.h>
#include <cmath>
#include <iostream>

extern float timeSelected;

namespace cinematic
{
	Recorder::Recorder() = default;
	Recorder::~Recorder()
	{
		if (process)
			process->finish();
	}

	bool Recorder::start(BrowEdit* browEdit, MapView* mapView, const RecordSettings& s, std::string& error)
	{
		if (process)
		{
			error = "a recording is already running";
			return false;
		}
		auto rsw = mapView->map->rootNode->getComponent<Rsw>();
		if (!rsw || rsw->cinematicTracks.size() < 2 || rsw->cinematicTracks[0].frames.empty())
		{
			error = "the map has no camera path";
			return false;
		}
		float to = s.to < 0 ? rsw->cinematicLength : s.to;
		if (!(s.fps > 0) || !(to > s.from) || s.width <= 0 || s.height <= 0)
		{
			error = "nothing to record: check the times, fps and size";
			return false;
		}
		settings = s;
		settings.to = to;
		// Video encoders want even sizes.
		settings.width -= settings.width % 2;
		settings.height -= settings.height % 2;
		view = mapView;
		frame = 0;
		frames = (int)std::ceil((to - s.from) * s.fps);
		message.clear();
		failed = false;
		{
			std::lock_guard<std::mutex> guard(outputMutex);
			output.clear();
		}
		std::string ffmpeg = browEdit->config.ffmpegPath.empty() ? std::string("ffmpeg") : platform::diskPath(browEdit->config.ffmpegPath);
		process = std::make_unique<platform::PipedProcess>();
		if (!process->start(ffmpegCommand(ffmpeg, settings), [this](const char* data, size_t size)
			{
				std::cout << std::string(data, size);
				std::lock_guard<std::mutex> guard(outputMutex);
				output.append(data, size);
				if (output.size() > 4000)
					output.erase(0, output.size() - 4000);
			}))
		{
			process.reset();
			error = "could not start ffmpeg (" + ffmpeg + "): set its path in the configuration, or put it on the PATH";
			return false;
		}
		return true;
	}

	void Recorder::step(BrowEdit* browEdit, double seconds)
	{
		if (!process)
			return;
		bool open = false;
		for (auto& v : browEdit->mapViews)
			if (&v == view)
				open = true;
		if (!open)
		{
			end("the map was closed");
			return;
		}
		float savedTime = timeSelected;
		bool savedPlay = view->cinematicPlay;
		double startTime = glfwGetTime();
		do
		{
			timeSelected = settings.from + frame / settings.fps;
			view->cinematicPlay = true;
			view->fbo->resize(settings.width, settings.height);
			view->outlineFbo->resize(settings.width, settings.height);
			view->render(browEdit);
			char* data = view->fbo->saveToMemoryRaw();
			bool written = process->write(data, (size_t)settings.width * settings.height * 3);
			delete[] data;
			if (!written)
			{
				end("ffmpeg stopped reading");
				break;
			}
			frame++;
			if (frame >= frames)
			{
				end("");
				break;
			}
		} while (glfwGetTime() - startTime < seconds);
		timeSelected = savedTime;
		view->cinematicPlay = savedPlay;
	}

	void Recorder::cancel()
	{
		if (process)
			end("cancelled");
	}

	void Recorder::end(const std::string& why)
	{
		int exitCode = process->finish();
		process.reset();
		std::string tail;
		{
			std::lock_guard<std::mutex> guard(outputMutex);
			tail = output.size() > 600 ? output.substr(output.size() - 600) : output;
		}
		if (why.empty() && exitCode == 0)
		{
			message = "Saved " + settings.file;
			failed = false;
		}
		else
		{
			message = (why.empty() ? std::string("ffmpeg failed") : why) + " (ffmpeg exit code " + std::to_string(exitCode) + ")";
			if (!tail.empty())
				message += ":\n" + tail;
			failed = true;
		}
	}
}
