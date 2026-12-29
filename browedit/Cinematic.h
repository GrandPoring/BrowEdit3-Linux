#pragma once
// Cinematic mode's camera as a function of time: the same in the editor's preview, in
// playback and in recording, and for a picture at any time. Upstream worked the turn out
// from the frame drawn before, so it depended on the frame rate and on what was played
// before (docs/Roadmap.md, M11).
#include <browedit/components/Rsw.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <utility>

namespace cinematic
{
	// Position keyframes: where the camera is and its curve handle, in world units.
	using PositionFrame = Rsw::KeyFrameData<std::pair<glm::vec3, glm::vec3>>;
	// Rotation keyframes: what the camera looks at (a point, its movement, a fixed way).
	using RotationFrame = Rsw::KeyFrameData<Rsw::CameraTarget>;

	// The keyframes around a time and how far from one to the next (0 to 1). Before the
	// first keyframe the camera stays at the first, after the last at the last (upstream
	// went round again towards the first). Keyframes are in time order.
	struct Segment
	{
		Rsw::KeyFrame* before = nullptr;
		Rsw::KeyFrame* after = nullptr;
		float mix = 0;
	};
	Segment segmentAt(const Rsw::Track& track, float time);

	glm::vec3 positionAt(const Rsw::Track& positions, float time);
	// Which way the camera moves at a time (a unit vector). Standing still at either end, the
	// way its keyframe's curve handle points.
	glm::vec3 movementAt(const Rsw::Track& positions, float time);
	// The rotation part of the view at a time. It turns from the keyframe before's target
	// toward the next one's at the next one's turn speed, in radians a second.
	glm::quat rotationAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time);
	// The view matrix at a time.
	glm::mat4 viewAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time);
	// Which way the camera looks at a time (a unit vector, world space).
	glm::vec3 forwardAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time);

	// The editor's orbit camera, as MapView keeps it (cameraCenter, cameraDistance,
	// cameraRot: pitch and yaw in degrees).
	struct Orbit
	{
		glm::vec3 center;
		float distance;
		float pitch;
		float yaw;
	};
	glm::vec3 eyeOf(const Orbit& orbit);
	glm::vec3 forwardOf(const Orbit& orbit);
	// The orbit whose eye is there, looking that way, with its centre that far ahead.
	Orbit orbitFrom(const glm::vec3& eye, const glm::vec3& forward, float distance);

	// A file name as one argument of a command line: through /bin/sh on Linux,
	// CreateProcess on Windows. Upstream passed it bare, so a space split it.
	std::string quoteArgument(const std::string& path);
}
