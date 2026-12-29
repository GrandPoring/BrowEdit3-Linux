#include "Cinematic.h"

#include <browedit/math/HermiteCurve.h>
#include <browedit/util/Util.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <cmath>
#include <format>

namespace cinematic
{
	namespace
	{
		const glm::vec3 up(0, 1, 0);

		// The view rotation that looks along a direction (as upstream: the conjugate of
		// quatLookAt). Straight up or down, a little off, so "up" still means something.
		glm::quat looking(glm::vec3 direction)
		{
			if (glm::length(direction) < 1e-6f)
				direction = glm::vec3(0, 0, -1);
			direction = glm::normalize(direction);
			if (std::abs(direction.y) > 0.9999f)
				direction = glm::normalize(direction + glm::vec3(0, 0, -0.001f));
			return glm::conjugate(glm::quatLookAt(direction, up));
		}

		const PositionFrame* asPosition(const Rsw::KeyFrame* f) { return dynamic_cast<const PositionFrame*>(f); }
		const RotationFrame* asRotation(const Rsw::KeyFrame* f) { return dynamic_cast<const RotationFrame*>(f); }

		glm::vec3 pointOnSegment(const PositionFrame* a, const PositionFrame* b, float mix)
		{
			float length = math::HermiteCurve::getLength(a->data.first, a->data.second, b->data.first, b->data.second);
			return math::HermiteCurve::getPointAtDistance(a->data.first, a->data.second, b->data.first, b->data.second, mix * length);
		}

		// What a rotation keyframe asks the view to be, with the camera here, moving that way.
		glm::quat targetOf(const RotationFrame* frame, const glm::vec3& position, const glm::vec3& movement)
		{
			switch (frame->data.lookAt)
			{
			case Rsw::CameraTarget::LookAt::Point:
				return looking(frame->data.point - position);
			case Rsw::CameraTarget::LookAt::Direction:
				return frame->data.angle * looking(movement);
			case Rsw::CameraTarget::LookAt::FixedDirection:
			default:
				return frame->data.angle;
			}
		}
	}

	Segment segmentAt(const Rsw::Track& track, float time)
	{
		const auto& frames = track.frames;
		if (frames.empty())
			return {};
		if (frames.size() == 1 || !(time > frames.front()->time))
			return { frames.front(), frames.front(), 0 };
		if (time >= frames.back()->time)
			return { frames.back(), frames.back(), 0 };
		for (size_t i = 0; i + 1 < frames.size(); i++)
		{
			if (frames[i]->time <= time && time < frames[i + 1]->time)
			{
				float span = frames[i + 1]->time - frames[i]->time;
				return { frames[i], frames[i + 1], span > 0 ? (time - frames[i]->time) / span : 0 };
			}
		}
		return { frames.back(), frames.back(), 0 };
	}

	glm::vec3 positionAt(const Rsw::Track& positions, float time)
	{
		auto s = segmentAt(positions, time);
		auto a = asPosition(s.before), b = asPosition(s.after);
		if (!a || !b)
			return glm::vec3(0);
		if (a == b)
			return a->data.first;
		return pointOnSegment(a, b, s.mix);
	}

	glm::vec3 movementAt(const Rsw::Track& positions, float time)
	{
		auto s = segmentAt(positions, time);
		auto a = asPosition(s.before), b = asPosition(s.after);
		if (!a || !b)
			return glm::vec3(0, 0, -1);
		glm::vec3 d;
		if (a == b)
			d = a->data.second;
		else
		{
			float m0 = glm::min(s.mix, 0.99f);
			d = pointOnSegment(a, b, m0 + 0.01f) - pointOnSegment(a, b, m0);
		}
		return glm::length(d) > 1e-6f ? glm::normalize(d) : glm::vec3(0, 0, -1);
	}

	glm::quat rotationAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time)
	{
		auto s = segmentAt(rotations, time);
		auto a = asRotation(s.before), b = asRotation(s.after);
		glm::vec3 position = positionAt(positions, time);
		glm::vec3 movement = movementAt(positions, time);
		if (!a || !b)
			return looking(movement);
		glm::quat target = targetOf(b, position, movement);
		if (a == b)
			return target;
		// RotateTowards measures quaternion angles, half the turn they make: halve it, so the
		// turn speed is in radians a second (upstream's turned twice as fast as it said).
		return util::RotateTowards(targetOf(a, position, movement), target, 0.5f * b->data.turnSpeed * (time - a->time));
	}

	glm::mat4 viewAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time)
	{
		return glm::translate(glm::toMat4(rotationAt(positions, rotations, time)), -positionAt(positions, time));
	}

	glm::vec3 forwardAt(const Rsw::Track& positions, const Rsw::Track& rotations, float time)
	{
		return glm::normalize(glm::conjugate(rotationAt(positions, rotations, time)) * glm::vec3(0, 0, -1));
	}

	glm::vec3 forwardOf(const Orbit& orbit)
	{
		float p = glm::radians(orbit.pitch), y = glm::radians(orbit.yaw);
		return glm::vec3(std::cos(p) * std::sin(y), -std::sin(p), -std::cos(p) * std::cos(y));
	}

	glm::vec3 eyeOf(const Orbit& orbit)
	{
		return orbit.center - forwardOf(orbit) * orbit.distance;
	}

	Orbit orbitFrom(const glm::vec3& eye, const glm::vec3& forward, float distance)
	{
		glm::vec3 f = glm::normalize(forward);
		Orbit orbit;
		orbit.distance = distance;
		orbit.center = eye + f * distance;
		orbit.pitch = glm::degrees(std::asin(glm::clamp(-f.y, -1.0f, 1.0f)));
		orbit.yaw = glm::degrees(std::atan2(f.x, -f.z));
		if (orbit.yaw < 0)
			orbit.yaw += 360;
		return orbit;
	}

	std::vector<glm::vec3> smoothHandles(const std::vector<glm::vec3>& points)
	{
		std::vector<glm::vec3> handles(points.size(), glm::vec3(0));
		if (points.size() < 2)
			return handles;
		for (size_t i = 0; i < points.size(); i++)
		{
			if (i == 0)
				handles[i] = points[1] - points[0];
			else if (i + 1 == points.size())
				handles[i] = points[i] - points[i - 1];
			else
				handles[i] = (points[i + 1] - points[i - 1]) * 0.5f;
		}
		return handles;
	}

	glm::quat angleFromYawPitch(float yaw, float pitch)
	{
		return looking(forwardOf(Orbit{ glm::vec3(0), 1, pitch, yaw }));
	}

	glm::vec2 yawPitchOfAngle(const glm::quat& angle)
	{
		Orbit o = orbitFrom(glm::vec3(0), glm::conjugate(angle) * glm::vec3(0, 0, -1), 1);
		return glm::vec2(o.yaw, o.pitch);
	}

	std::vector<Rsw::Track> copyTracks(const std::vector<Rsw::Track>& tracks)
	{
		std::vector<Rsw::Track> copies;
		for (const auto& track : tracks)
		{
			Rsw::Track copy{ track.name };
			for (auto f : track.frames)
			{
				if (auto p = asPosition(f))
					copy.frames.push_back(new PositionFrame(p->time, p->data));
				else if (auto r = asRotation(f))
					copy.frames.push_back(new RotationFrame(r->time, r->data));
			}
			copies.push_back(copy);
		}
		return copies;
	}

	void freeTracks(std::vector<Rsw::Track>& tracks)
	{
		for (auto& track : tracks)
		{
			for (auto f : track.frames)
				delete f;
			track.frames.clear();
		}
		tracks.clear();
	}

	std::string ffmpegCommand(const std::string& ffmpeg, const RecordSettings& s)
	{
		std::string c = quoteArgument(ffmpeg) + " -y -f rawvideo -pix_fmt rgb24";
		c += " -s " + std::to_string(s.width) + "x" + std::to_string(s.height);
		c += std::format(" -r {} -i -", s.fps);
		c += std::string(" -c:v ") + (s.codec == "h265" ? "libx265" : "libx264");
		c += " -crf " + std::to_string(s.quality) + " -pix_fmt yuv420p -nostats ";
		return c + quoteArgument(s.file);
	}

	std::string quoteArgument(const std::string& path)
	{
#ifdef _WIN32
		return "\"" + path + "\"";   // Windows file names can't hold a double quote
#else
		std::string quoted = "'";
		for (char c : path)
			quoted += c == '\'' ? std::string("'\\''") : std::string(1, c);
		return quoted + "'";
#endif
	}
}
