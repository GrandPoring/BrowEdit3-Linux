#pragma once
// Records cinematic mode's shot to a video, a few frames each editor frame, so the editor
// keeps drawing and answering while it runs (upstream rendered every frame in one go,
// and the editor froze until the end). Main thread only.
#include "Cinematic.h"

#include <memory>
#include <mutex>
#include <string>

class BrowEdit;
class MapView;
namespace platform { class PipedProcess; }

namespace cinematic
{
	class Recorder
	{
	public:
		Recorder();
		~Recorder();

		// Starts ffmpeg; false with a message if it can't.
		bool start(BrowEdit* browEdit, MapView* view, const RecordSettings& settings, std::string& error);
		// Renders frames for about this long; ends the recording after the last frame.
		void step(BrowEdit* browEdit, double seconds);
		void cancel();

		bool running() const { return process != nullptr; }
		MapView* view = nullptr;
		RecordSettings settings;
		int frame = 0, frames = 0;
		// After the end: what happened ("Saved ...", or ffmpeg's last words), and if it failed.
		std::string message;
		bool failed = false;

	private:
		std::unique_ptr<platform::PipedProcess> process;
		std::mutex outputMutex;
		std::string output;   // ffmpeg's output, the last few thousand characters
		void end(const std::string& why);
	};
}
