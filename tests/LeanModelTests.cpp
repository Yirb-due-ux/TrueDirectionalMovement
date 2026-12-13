// These checks must also execute in the Release configuration used by CI.
#ifdef NDEBUG
#	undef NDEBUG
#endif

#include "LeanModel.h"

#include <cassert>
#include <iostream>
#include <limits>

// Exercise the same filter header as the plugin without starting the game.
namespace
{
	constexpr float radians = std::numbers::pi_v<float> / 180.0f;

	float Arc(int a_fps, Lean::Settings a_options, float a_speed, float a_rate)
	{
		Lean::Filter filter;
		Lean::Angles pose{};
		for (int i = 0; i <= a_fps / 2; ++i) {
			const float yaw = a_rate * radians * i / a_fps;
			pose = filter.Update({ 1.0f / a_fps, yaw, a_speed * std::sin(yaw), a_speed * std::cos(yaw) }, a_options);
			assert(std::abs(pose.pitch) < 0.001f);
		}
		return pose.roll;
	}

	void Response()
	{
		for (int fps : { 30, 60, 120, 144 }) {
			const float expected = 3.0f * (1.0f - std::exp2(-0.50f / .075f));
			assert(std::abs(Arc(fps, {}, 280, 45) - expected) < 0.0002f);
			assert(std::abs(Arc(fps, {}, 280, -45) + expected) < 0.0002f);
			assert(std::abs(Arc(fps, { .fullTurn = 120 }, 280, 45) - expected * .5f) < 0.0002f);
			assert(std::abs(Arc(fps, { .strength = .5f }, 280, 45) - expected * .5f) < 0.0002f);
			assert(std::abs(Arc(fps, { .referenceSpeed = 560 }, 280, 45) - expected * .5f) < 0.0002f);
			assert(Arc(fps, { .halfLife = .15f }, 280, 45) < expected);
			assert(Arc(fps, { .deadZone = 2 }, 280, 45) > 2.5f);
			assert(Arc(fps, { .startStop = false, .deadZone = 2 }, 280, 3) == 0.0f);
			// Projecting the rounded sine and cosine back to body space can leave sub-ULP roll.
			const auto residual = Arc(fps, { .deadZone = 2 }, 280, 3);
			assert(std::abs(residual) < 1e-10f);
			std::cout << fps << " Hz filtered arc residual: " << residual << '\n';
			assert(Arc(fps, {}, 0, 120) == 0.0f);
			assert(Arc(fps, {}, 500, 360) <= 4.0f);
			std::cout << fps << " Hz: " << Arc(fps, {}, 280, 45) << " degrees at 500 ms\n";
		}
	}

	void History()
	{
		Lean::Filter filter;
		constexpr float dt = 1.0f / 60;
		assert(filter.Update({ dt, 359.5f * radians, 0, 280 }).pitch == 0.0f);
		const auto wrap = filter.Update({ dt, 0, 0, 280 });
		assert(wrap.roll > 0 && wrap.roll < .31f);
		assert(filter.Update({ dt, 0, 0, 0 }).pitch < 0);
		assert(filter.Update({ dt, 0, 0, 240 }, { .startStop = false }).pitch == 0);
		assert(filter.Update({ dt, 0, 0, 20 }).pitch == 0);
		filter.Update({ dt, 1, 0, 220 }, {}, true);
		assert(filter.Update({ dt, 1, 0, 220 }).pitch == 0);
		assert(filter.Update({ dt, 1, 0, 220 }, { .strength = 0 }).roll == 0);
		assert(filter.Update({ dt, 2, 0, 0 }).pitch == 0);
		assert(filter.Update({ 0, 0, 1, 1 }).roll == 0);
		assert(filter.Update({ dt, std::numeric_limits<float>::infinity(), 0, 0 }).roll == 0);
		assert(filter.Update({ dt, 0, 0, 0 }).roll == 0);
		auto strafe = filter.Update({ dt, 0, 280, 0 });
		assert(strafe.pitch == 0 && strafe.roll > 0);
		// Changing direction at the same speed adds no second impulse.
		auto coast = filter.Update({ dt, 0, 0, 280 });
		assert(std::abs(coast.roll - strafe.roll * std::exp2(-dt / .075f)) < .00001f);
		assert(filter.Update({ dt, 0, 0, 280 }, { .strength = 1.5f }).pitch == 0);
		filter.Reset();
		filter.Update({ dt, 0, 0, 0 });
		assert(filter.Update({ dt, 0, 0, -200 }).pitch < 0);
		assert(filter.Update({ dt, 0, 0, 0 }).pitch > 0);
	}

	void Ramp(int a_fps, float a_yaw, float a_heading)
	{
		const float dt = 1.0f / a_fps;
		const float angle = a_yaw + a_heading;
		Lean::Filter filter;
		Lean::Angles pose{};
		const int count = a_fps / 6;
		for (int i = 0; i <= count; ++i) {
			const float speed = 1440 * i * dt;
			pose = filter.Update({ dt, a_yaw, speed * std::sin(angle), speed * std::cos(angle) });
		}
		const float decay = std::exp2(-count * dt / .075f);
		const float peak = 1.8f * (1.0f - decay);
		assert(std::abs(pose.pitch - peak * std::cos(a_heading)) < .00002f);
		assert(std::abs(pose.roll - peak * std::sin(a_heading)) < .00002f);
		for (int i = count - 1; i >= 0; --i) {
			const float speed = 1440 * i * dt;
			pose = filter.Update({ dt, a_yaw, speed * std::sin(angle), speed * std::cos(angle) });
		}
		const float stop = -peak * (1.0f - decay);
		assert(std::abs(pose.pitch - stop * std::cos(a_heading)) < .00002f);
		assert(std::abs(pose.roll - stop * std::sin(a_heading)) < .00002f);
	}

	void Switches()
	{
		Lean::Filter filter;
		Lean::Filter turnOnly;
		Lean::Settings off{ .startStop = false };
		constexpr auto dt = 1.0f / 60;
		for (int i = 0; i <= 40; ++i) {
			const float yaw = i * radians;
			const float speed = i * 20.0f;
			const Lean::Sample sample{ dt, yaw, speed * std::cos(yaw), -speed * std::sin(yaw) };
			const auto expected = turnOnly.Update(sample, off);
			const auto actual = filter.Update(sample, i < 18 || i > 30 ? Lean::Settings{} : off);
			if (i == 16)
				assert(actual.roll > expected.roll + 1.0f);
			if (i >= 18 && i <= 31)
				assert(actual.roll == expected.roll && actual.pitch == 0);
		}
		filter.Reset();
		filter.Update({ dt, 0, 0, 0 });
		filter.Update({ dt, 0, 260, 0 }, {}, true);
		assert(filter.Update({ dt, 0, 260, 0 }).roll == 0);
		assert(filter.Update({ dt, 0, 0, 0 }).roll < 0);
		assert(filter.Update({ .15f, 0, 0, 0 }).roll == 0);
		assert(filter.Update({ dt, 0, 260, 0 }).roll == 0);
	}

	void Bounds()
	{
		constexpr auto dt = 1.0f / 60;
		Lean::Filter filter;
		filter.Update({ dt, 0, 0, 0 });
		auto pose = filter.Update({ dt, 0, 800, 800 });
		assert(std::abs(std::hypot(pose.pitch, pose.roll) - 3.0f) < .00001f);
		assert(pose.pitch == pose.roll);
		bool capped = false;
		for (int i = 1; i < 50; ++i) {
			const float yaw = i * radians;
			const float speed = 1200 + i * 60.0f;
			pose = filter.Update({ dt, yaw, speed * std::cos(yaw), -speed * std::sin(yaw) }, { .strength = 1.5f });
			const float total = std::hypot(pose.pitch, pose.roll);
			assert(total <= 7.50001f);
			capped |= total > 7.499f;
		}
		assert(capped);
	}

	void MicroTurns()
	{
		Lean::Filter filtered;
		Lean::Filter raw;
		float largest{};
		for (int i = 0; i < 240; i++) {
			const Lean::Sample s{ 1.0f / 60, static_cast<float>(std::sin(i * .33) * radians), 0, 280 };
			assert(filtered.Update(s, { .deadZone = 2 }).roll == 0);
			largest = (std::max)(largest, std::abs(raw.Update(s).roll));
		}
		assert(largest > .1f);
		std::cout << "1 degree oscillation, raw/filtered: " << largest << " / 0\n";
	}
}

int main()
{
	Response();
	History();
	MicroTurns();
	for (int fps : { 30, 60, 120, 144 }) {
		for (float yaw : { 0.0f, 1.5f, 5.7f }) {
			for (int i = 0; i < 8; ++i)
				Ramp(fps, yaw, i * 45.0f * radians);
		}
	}
	Switches();
	Bounds();
	std::cout << "Lean filter checks passed\n";
}
