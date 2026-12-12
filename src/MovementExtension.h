#pragma once

#include "MovementSprintV6.h"

// Dispatch sites shared by TDM's existing input and sprint hooks.
namespace MovementExtension
{
	struct Evaluation
	{
		TDM_API::SprintContext context{};
		bool waive{};
	};

	void Ready();
	void Reset(bool a_playing);
	void Begin(RE::PlayerControls& a_controls);
	void End(RE::PlayerControls& a_controls);
	void Move(const RE::InputEvent& a_event, const RE::NiPoint2& a_input);
	void Key(const RE::ButtonEvent* a_event, const RE::NiPoint2& a_input);
	void Flag(TDM_API::MovementFlag a_flag);
	Evaluation Before(RE::PlayerCharacter& a_player, RE::Actor& a_actor, bool a_sync);
	void After(Evaluation a_evaluation, RE::PlayerCharacter& a_player, RE::Actor& a_actor, bool a_retained, bool a_sync);
}
