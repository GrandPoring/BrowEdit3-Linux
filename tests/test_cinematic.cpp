// Cinematic mode's camera as a function of time (browedit/Cinematic.h, docs/Roadmap.md M11).
#include <doctest.h>

#include <browedit/Cinematic.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <cmath>

namespace
{
	using cinematic::PositionFrame;
	using cinematic::RotationFrame;

	// A track that owns nothing: the frames live as long as the test.
	struct Tracks
	{
		Rsw::Track positions{ "Camera Position" }, rotations{ "Camera Rotation" };
		~Tracks()
		{
			for (auto f : positions.frames) delete f;
			for (auto f : rotations.frames) delete f;
		}
		void position(float time, glm::vec3 pos, glm::vec3 handle) { positions.frames.push_back(new PositionFrame(time, { pos, handle })); }
		void lookAt(float time, glm::vec3 point, float turnSpeed = 1.0f) { rotations.frames.push_back(new RotationFrame(time, Rsw::CameraTarget(point, turnSpeed))); }
		void lookAhead(float time, float turnSpeed = 1.0f) { rotations.frames.push_back(new RotationFrame(time, Rsw::CameraTarget(glm::quat(1, 0, 0, 0), turnSpeed))); }
	};

	bool near(glm::vec3 a, glm::vec3 b, float e = 0.01f) { return glm::distance(a, b) < e; }
	// Where a world point lands in front of the camera: (0, 0, -d) is straight ahead.
	glm::vec3 inView(const Tracks& t, float time, glm::vec3 point)
	{
		return glm::vec3(cinematic::viewAt(t.positions, t.rotations, time) * glm::vec4(point, 1));
	}
	float angleBetween(glm::quat a, glm::quat b) { return 2 * std::acos(glm::min(1.0f, std::abs(glm::dot(a, b)))); }
}

TEST_CASE("segmentAt holds at the first keyframe before it and at the last after it")
{
	Tracks t;
	t.position(1, glm::vec3(0), glm::vec3(10, 0, 0));
	t.position(3, glm::vec3(100, 0, 0), glm::vec3(10, 0, 0));
	auto before = cinematic::segmentAt(t.positions, 0);
	CHECK(before.before == t.positions.frames[0]);
	CHECK(before.after == t.positions.frames[0]);
	auto between = cinematic::segmentAt(t.positions, 2);
	CHECK(between.before == t.positions.frames[0]);
	CHECK(between.after == t.positions.frames[1]);
	CHECK(between.mix == doctest::Approx(0.5f));
	// Upstream wrapped round: after the last keyframe it went back towards the first.
	auto after = cinematic::segmentAt(t.positions, 5);
	CHECK(after.before == t.positions.frames[1]);
	CHECK(after.after == t.positions.frames[1]);
	CHECK(cinematic::segmentAt(Rsw::Track{}, 1).before == nullptr);
}

TEST_CASE("positionAt passes through each keyframe and stays at the last")
{
	Tracks t;
	t.position(0, glm::vec3(0, 50, 0), glm::vec3(100, 0, 0));
	t.position(4, glm::vec3(100, 50, 0), glm::vec3(100, 0, 0));
	CHECK(near(cinematic::positionAt(t.positions, 0), glm::vec3(0, 50, 0)));
	CHECK(near(cinematic::positionAt(t.positions, 4), glm::vec3(100, 50, 0), 0.5f));
	CHECK(near(cinematic::positionAt(t.positions, 2), glm::vec3(50, 50, 0), 1.0f));
	CHECK(near(cinematic::positionAt(t.positions, 9), glm::vec3(100, 50, 0)));
}

TEST_CASE("a look-at keyframe puts its point straight ahead")
{
	Tracks t;
	t.position(0, glm::vec3(0, 50, 0), glm::vec3(100, 0, 0));
	t.position(4, glm::vec3(100, 50, 0), glm::vec3(100, 0, 0));
	t.lookAt(0, glm::vec3(50, 0, -100));
	for (float time : { 0.0f, 1.5f, 4.0f, 6.0f })
	{
		auto p = inView(t, time, glm::vec3(50, 0, -100));
		CHECK(std::abs(p.x) < 0.05f);
		CHECK(std::abs(p.y) < 0.05f);
		CHECK(p.z < 0);
	}
}

TEST_CASE("looking in the movement direction doesn't depend on earlier frames")
{
	// Upstream kept the last frame's direction when the keyframe before was of this kind
	// (a TODO), so the camera's turn depended on the frames drawn before.
	Tracks t;
	t.position(0, glm::vec3(0, 20, 0), glm::vec3(100, 0, 0));
	t.position(2, glm::vec3(100, 20, -100), glm::vec3(0, 0, -100));
	t.lookAhead(0);
	t.lookAhead(2);
	auto at1 = cinematic::rotationAt(t.positions, t.rotations, 1.0f);
	cinematic::rotationAt(t.positions, t.rotations, 1.9f);
	CHECK(angleBetween(cinematic::rotationAt(t.positions, t.rotations, 1.0f), at1) < 1e-4f);
	// Straight ahead is where the camera goes next.
	auto here = cinematic::positionAt(t.positions, 1.0f);
	auto next = cinematic::positionAt(t.positions, 1.05f);
	auto ahead = inView(t, 1.0f, here + glm::normalize(next - here) * 10.0f);
	CHECK(std::abs(ahead.x) < 0.3f);
	CHECK(std::abs(ahead.y) < 0.3f);
	CHECK(ahead.z < 0);
}

TEST_CASE("the turn to a new target goes at the keyframe's turn speed, in radians a second")
{
	Tracks t;
	t.position(0, glm::vec3(0, 0, 0), glm::vec3(0, 0, -1));
	t.lookAt(0, glm::vec3(0, 0, -100));
	t.lookAt(10, glm::vec3(100, 0, 0), 0.5f);   // a quarter turn away
	auto start = cinematic::rotationAt(t.positions, t.rotations, 0);
	CHECK(angleBetween(cinematic::rotationAt(t.positions, t.rotations, 1), start) == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(angleBetween(cinematic::rotationAt(t.positions, t.rotations, 2), start) == doctest::Approx(1.0f).epsilon(0.02));
	// Arrived by 10 s: the new point is straight ahead.
	auto p = inView(t, 10, glm::vec3(100, 0, 0));
	CHECK(std::abs(p.x) < 0.05f);
	CHECK(p.z < 0);
}

TEST_CASE("orbit cameras: the eye is where MapView puts it, and back")
{
	cinematic::Orbit orbit{ glm::vec3(300, 10, 400), 120, 35, 70 };
	// MapView's view matrix (MapView.cpp): distance, then pitch, then yaw, then the centre.
	glm::mat4 view(1.0f);
	view = glm::translate(view, glm::vec3(0, 0, -orbit.distance));
	view = glm::rotate(view, glm::radians(orbit.pitch), glm::vec3(1, 0, 0));
	view = glm::rotate(view, glm::radians(orbit.yaw), glm::vec3(0, 1, 0));
	view = glm::translate(view, -orbit.center);
	glm::vec3 eye = glm::vec3(glm::inverse(view) * glm::vec4(0, 0, 0, 1));
	CHECK(near(cinematic::eyeOf(orbit), eye));
	CHECK(near(cinematic::eyeOf(orbit) + cinematic::forwardOf(orbit) * orbit.distance, orbit.center));
	auto back = cinematic::orbitFrom(eye, cinematic::forwardOf(orbit), orbit.distance);
	CHECK(near(back.center, orbit.center));
	CHECK(back.pitch == doctest::Approx(orbit.pitch));
	CHECK(back.yaw == doctest::Approx(orbit.yaw));
}

TEST_CASE("quoteArgument makes a file name one argument")
{
#ifdef _WIN32
	CHECK(cinematic::quoteArgument("C:\\My Videos\\a.mp4") == "\"C:\\My Videos\\a.mp4\"");
#else
	CHECK(cinematic::quoteArgument("/home/me/My Videos/a.mp4") == "'/home/me/My Videos/a.mp4'");
	CHECK(cinematic::quoteArgument("it's.mp4") == "'it'\\''s.mp4'");
#endif
}
