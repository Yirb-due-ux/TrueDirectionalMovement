#pragma once
#include <algorithm>
#include <cmath>
#include <numbers>

// Filter one actor's body turn and signed change of ground speed independently.
namespace Lean
{
	struct Sample
	{
		float seconds;
		float yaw;        // Skyrim radians, positive to the right.
		float velocityX;  // Horizontal world velocity in game units per second.
		float velocityY;
	};

	struct Angles
	{
		float pitch{};
		float roll{};
	};

	struct Settings
	{
		float strength{ 1.0f };
		bool startStop{ true };
		float fullTurn{ 60.0f };
		float deadZone{};
		float halfLife{ 0.075f };
		float referenceSpeed{ 280.0f };
	};

	class Filter
	{
	public:
		void Reset()
		{
			*this = {};
		}

		Angles Update(const Sample& a_sample, Settings a_settings = {}, bool a_suppressed = false)
		{
			const float dt = a_sample.seconds;
			if (!std::isfinite(dt) || dt <= 0 || dt > 0.125f) {
				Reset();
				return {};
			}
			const float x = a_sample.velocityX;
			const float y = a_sample.velocityY;
			const float speed = std::sqrt(x * x + y * y);
			if (!std::isfinite(speed) || !std::isfinite(a_sample.yaw) || !std::isfinite(a_settings.strength) || a_settings.strength <= 0) {
				Reset();
				return {};
			}

			const float blend = 1.0f - std::exp2(-dt / a_settings.halfLife);
			float turnTarget{};
			if (ready && !a_suppressed) {
				const float delta = YawDelta(a_sample.yaw, lastYaw) * (180.0f / std::numbers::pi_v<float>);
				const float rate = delta / dt;
				turnTarget = 4.0f * std::clamp(rate / a_settings.fullTurn, -1.0f, 1.0f) * (std::min)(speed / a_settings.referenceSpeed, 1.0f);
				turnTarget *= TurnWeight(delta, dt, a_settings.deadZone);
			}
			if (a_suppressed)
				offset = 0.0f;
			turnRoll += (turnTarget - turnRoll) * blend;

			if (a_settings.startStop)
				UpdateStartStop(a_sample, speed, blend, a_suppressed);
			else
				startStop = {};
			hadStartStop = a_settings.startStop;
			lastSpeed = speed;
			lastYaw = a_sample.yaw;
			ready = true;

			// Preserve the former 3 degree pitch / 4 degree roll envelope when the two rolls align.
			const auto pose = Limit({ startStop.pitch, turnRoll + startStop.roll }, 5.0f);
			const float strength = (std::min)(a_settings.strength, 1.5f);
			return { pose.pitch * strength, pose.roll * strength };
		}

	private:
		static Angles Limit(Angles a_angles, float a_max)
		{
			const float squared = a_angles.pitch * a_angles.pitch + a_angles.roll * a_angles.roll;
			if (squared <= a_max * a_max)
				return a_angles;
			const float scale = a_max / std::sqrt(squared);
			return { a_angles.pitch * scale, a_angles.roll * scale };
		}

		void UpdateStartStop(const Sample& a_sample, float a_speed, float a_blend, bool a_suppressed)
		{
			float forward{};
			float right{};
			if (a_speed > 1.0f) {
				const float sine = std::sin(a_sample.yaw);
				const float cosine = std::cos(a_sample.yaw);
				forward = (a_sample.velocityX * sine + a_sample.velocityY * cosine) / a_speed;
				right = (a_sample.velocityX * cosine - a_sample.velocityY * sine) / a_speed;
			}

			// Differentiate speed only. Yaw already handles a constant-speed bend.
			// At a stop use the faster sample's direction in its own body frame.
			Angles target{};
			if (hadStartStop && !a_suppressed) {
				const float change = a_speed - lastSpeed;
				const float tilt = 3.0f * change / (a_sample.seconds * 2400.0f);
				target.pitch = tilt * (change >= 0 ? forward : lastForward);
				target.roll = tilt * (change >= 0 ? right : lastRight);
			}
			lastForward = forward;
			lastRight = right;
			// Limit the filtered impulse as one vector so diagonals have no extra gain.
			startStop.pitch += (target.pitch - startStop.pitch) * a_blend;
			startStop.roll += (target.roll - startStop.roll) * a_blend;
			startStop = Limit(startStop, 3.0f);
		}

		// Offset from the body's recent heading in degrees, independent of stick dead zones.
		float TurnWeight(float a_delta, float a_dt, float a_deadZone)
		{
			if (a_deadZone <= 0.0f) {
				offset = 0.0f;
				return 1.0f;
			}
			offset = (offset + a_delta) * std::exp(-a_dt / 0.25f);
			const float weight = std::clamp((std::abs(offset) - a_deadZone) / a_deadZone, 0.0f, 1.0f);
			return weight * weight * (3.0f - 2.0f * weight);
		}

		static float YawDelta(float a_current, float a_previous)
		{
			constexpr auto pi = std::numbers::pi_v<float>;
			const float diff = a_current - a_previous;
			if (diff > pi)
				return diff - 2.0f * pi;
			if (diff < -pi)
				return diff + 2.0f * pi;
			return diff;
		}

		Angles startStop{};
		float turnRoll{};
		float offset{};
		float lastSpeed{};
		float lastForward{};
		float lastRight{};
		float lastYaw{};
		bool ready{};
		bool hadStartStop{};
	};
}
