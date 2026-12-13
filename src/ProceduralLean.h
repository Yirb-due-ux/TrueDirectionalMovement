#pragma once

#include "LeanModel.h"

// A complete settings snapshot shared by the input menu and animation jobs.
namespace ProceduralLean
{
	struct Options
	{
		std::uint8_t percent{ 100 };
		bool startStop: 1 { true };
		bool npcs: 1 {};
		std::uint8_t capTenths{ 100 };
		std::uint8_t fullTurn{ 60 };
		std::uint8_t deadZone{};
		std::uint8_t halfLifeMs{ 75 };
		std::uint16_t reference{ 280 };

		Lean::Settings Model() const
		{
			return { percent * 0.01f, startStop, static_cast<float>(fullTurn),
				static_cast<float>(deadZone), halfLifeMs * 0.001f, static_cast<float>(reference) };
		}
	};
	static_assert(sizeof(Options) == 8);
	Options GetOptions();
	void Load();
	void Connect();
	void Reset();
	void Update(RE::Actor& a_actor, float a_dt);
}
