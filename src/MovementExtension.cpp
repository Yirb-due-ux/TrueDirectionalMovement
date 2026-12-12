#include "MovementExtension.h"
#include "DirectionalMovementHandler.h"
#include "ModAPI.h"
#include <mutex>

// One coherent published sample. A provider can only qualify a request produced by the original button chain.
namespace MovementExtension
{
	using namespace TDM_API;
	using Phase = SprintPhase;
	namespace
	{
		struct Ticket
		{
			std::uint64_t id{};
			std::uint32_t mover{};
			MovementSource source{};
			Phase phase{};
			SprintResult end{};
		};

		struct Registry
		{
			std::mutex lock;
			DWORD thread{};
			PluginHandle owner{ SKSE::kInvalidPluginHandle };
			SprintPolicyV1 callbacks{};
			bool online{};
			bool busy{};
			bool resetPending{};
			std::uint64_t session{};
			std::uint64_t batch{};
			std::uint64_t request{};
			std::uint64_t evaluation{};
			MovementSample latest{};
			Ticket ticket{};
		};
		Registry state;

		// TDM's movement handler has no dispatch parameter. Only the enclosing input callback owns this sample.
		struct Dispatch
		{
			unsigned depth{};
			bool consumed{};
			MovementSample sample{};
		};
		thread_local Dispatch input;

		MovementSource Source(const RE::InputEvent& a_event)
		{
			if (a_event.GetDevice() == RE::INPUT_DEVICE::kGamepad)
				return MovementSource::Gamepad;
			if (a_event.GetDevice() == RE::INPUT_DEVICE::kKeyboard)
				return MovementSource::Keyboard;
			return MovementSource::Other;
		}

		bool Requested(RE::PlayerCharacter& a_player)
		{
			return a_player.GetPlayerRuntimeData().playerFlags.isSprinting;
		}

		void Identify(MovementSample& a_sample, RE::PlayerCharacter& a_player, RE::Actor& a_actor)
		{
			auto* handler = DirectionalMovementHandler::GetSingleton();
			a_sample.playerFormID = a_player.GetFormID();
			a_sample.moverFormID = a_actor.GetFormID();
			a_sample.mode = static_cast<TDM_API::DirectionalMovementMode>(handler->GetDirectionalMovementMode());
			if (&a_player != &a_actor)
				a_sample.flags |= Mounted;
			if (handler->HasTargetLocked())
				a_sample.flags |= TargetLocked;
			if (handler->IsFreeCamera())
				a_sample.flags |= FreeCamera;
		}

		void Flags(SprintContext& a_context, RE::PlayerCharacter& a_player, RE::Actor& a_actor, bool a_sync)
		{
			auto* handler = DirectionalMovementHandler::GetSingleton();
			a_context.flags = 0;
			if (Requested(a_player))
				a_context.flags |= RequestSet;
			if (a_actor.AsActorState()->actorState1.sprinting)
				a_context.flags |= ActorSprinting;
			if (a_sync)
				a_context.flags |= Synchronized;
			if (handler->IsDodging())
				a_context.flags |= Dodging;
			if (handler->HasTargetLocked() && handler->IsFreeCamera())
				a_context.flags |= FreeCameraLockBranch;
		}

		void InputFlags(SprintContext& a_context, RE::PlayerCharacter& a_player)
		{
			RE::NiPointer<RE::Actor> mount;
			auto* actor = a_player.GetMount(mount) && mount ? mount.get() : &a_player;
			Flags(a_context, a_player, *actor, false);
		}

		void Fill(SprintContext& a_context)
		{
			a_context.request = state.ticket.id;
			a_context.buttonSource = state.ticket.source;
			a_context.phase = state.ticket.phase;
		}

		bool Available()
		{
			return state.online && !state.busy && state.owner != SKSE::kInvalidPluginHandle;
		}

		void UnlockProvider(std::unique_lock<std::mutex>& a_lock)
		{
			while (state.resetPending) {
				state.resetPending = false;
				const auto session = state.session;
				const auto listener = state.callbacks;
				a_lock.unlock();
				listener.onReset(listener.userData, session);
				a_lock.lock();
			}
			state.busy = false;
		}

		void Close(SprintResult a_reason)
		{
			state.ticket.phase = Phase::Closing;
			state.ticket.end = a_reason;
		}

		bool InDispatch()
		{
			return input.depth == 1 && input.sample.session != 0;
		}

		void Candidate(RE::PlayerCharacter& a_player, MovementSource a_source, bool a_before)
		{
			if (!InDispatch())
				return;
			const bool requested = Requested(a_player);
			SprintContext context{};
			context.movement = input.sample;
			InputFlags(context, a_player);
			std::unique_lock lock(state.lock);
			if (!Available() || state.session != context.movement.session)
				return;
			auto& ticket = state.ticket;
			if (ticket.phase != Phase::None) {
				if (ticket.source == a_source && ticket.mover == context.movement.moverFormID) {
					a_player.GetPlayerRuntimeData().playerFlags.isSprinting = false;
					Close(SprintResult::Withdrawn);
				} else {
					Close(SprintResult::Lost);
				}
				return;
			}
			if (a_before || !requested || !context.movement.moverFormID)
				return;
			state.busy = true;
			context.buttonSource = a_source;
			context.request = ++state.request;
			context.phase = Phase::Candidate;
			const auto listener = state.callbacks;
			lock.unlock();
			const auto choice = listener.onCandidate(listener.userData, &context);
			const bool stillRequested = Requested(a_player);
			lock.lock();
			if (choice == ButtonChoice::Defer && stillRequested && state.session == context.movement.session) {
				ticket = { context.request, context.movement.moverFormID, a_source, Phase::Pending, {} };
				a_player.GetPlayerRuntimeData().playerFlags.isSprinting = false;
			}
			UnlockProvider(lock);
		}

		struct SprintButton
		{
			static void thunk(RE::SprintHandler* a_handler, RE::ButtonEvent* a_event, RE::PlayerControlsData* a_data)
			{
				auto* player = RE::PlayerCharacter::GetSingleton();
				if (!player || !a_event || !a_event->IsDown()) {
					func(a_handler, a_event, a_data);
					return;
				}
				const auto source = Source(*a_event);
				const bool before = Requested(*player);
				func(a_handler, a_event, a_data);
				Candidate(*player, source, before);
			}
			inline static REL::Relocation<decltype(thunk)> func;

			static bool Install()
			{
				if (func.address())
					return true;
				if (REL::Module::get().version() != SKSE::RUNTIME_SSE_1_5_97)
					return false;
				REL::Relocation<std::uintptr_t> table{ RE::VTABLE_SprintHandler[0] };
				const auto slot = reinterpret_cast<const std::uintptr_t*>(table.address())[4];
				if (!slot || slot == reinterpret_cast<std::uintptr_t>(thunk))
					return false;
				MEMORY_BASIC_INFORMATION region{};
				if (!VirtualQuery(reinterpret_cast<void*>(slot), &region, sizeof(region)) || region.Type != MEM_IMAGE || region.State != MEM_COMMIT)
					return false;
				constexpr auto code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
				if ((region.Protect & PAGE_GUARD) || !(region.Protect & code))
					return false;
				func = table.write_vfunc(4, thunk);  // SprintHandler::ProcessButton, SE 1.5.97.
				if (func.address() != slot || reinterpret_cast<const std::uintptr_t*>(table.address())[4] != reinterpret_cast<std::uintptr_t>(thunk)) {
					SKSE::stl::report_and_fail("Sprint button chain changed during V6 registration");
				}
				return true;
			}
		};

		bool CanMove(RE::PlayerCharacter& a_player, const MovementSample& a_sample)
		{
			const auto& ticket = state.ticket;
			if (ticket.phase == Phase::None || ticket.phase == Phase::Closing)
				return false;
			if (ticket.source != a_sample.source || ticket.mover != a_sample.moverFormID) {
				Close(SprintResult::Lost);
				return false;
			}
			if ((ticket.phase == Phase::Submitted) != Requested(a_player)) {
				Close(SprintResult::Lost);
				return false;
			}
			if (a_sample.flags & (AutoMove | ControlsDisabled)) {
				a_player.GetPlayerRuntimeData().playerFlags.isSprinting = false;
				Close(SprintResult::Lost);
				return false;
			}
			return true;
		}

		void ApplyMove(RE::PlayerCharacter& a_player, const SprintContext& a_event, MoveChoice a_choice)
		{
			if (state.session != a_event.movement.session || state.ticket.id != a_event.request)
				return;
			if (!CanMove(a_player, a_event.movement))
				return;
			if (a_choice == MoveChoice::Keep)
				return;
			if (a_choice == MoveChoice::Submit) {
				if (state.ticket.phase != Phase::Pending)
					return;
				if (a_event.movement.inputX == 0 && a_event.movement.inputY == 0)
					return;
				state.ticket.phase = Phase::Submitted;
				a_player.GetPlayerRuntimeData().playerFlags.isSprinting = true;
				return;
			}
			a_player.GetPlayerRuntimeData().playerFlags.isSprinting = false;
			Close(SprintResult::Withdrawn);
		}
	}

	void Ready()
	{
		{
			std::scoped_lock lock(state.lock);
			state.thread = GetCurrentThreadId();
		}
		logger::info("[V6] ready thread={}", GetCurrentThreadId());
		SKSE::GetMessagingInterface()->Dispatch(MovementReady, nullptr, 0, nullptr);
	}

	void Reset(bool a_playing)
	{
		std::unique_lock lock(state.lock);
		state.online = a_playing;
		++state.session;
		state.latest = {};
		state.ticket = {};
		if (state.owner == SKSE::kInvalidPluginHandle)
			return;
		state.resetPending = true;
		if (!state.busy) {
			state.busy = true;
			UnlockProvider(lock);
		}
	}

	void Begin(RE::PlayerControls& a_controls)
	{
		++input.depth;
		if (input.depth != 1)
			return;
		input.consumed = false;
		auto& sample = input.sample;
		sample = {};
		{
			std::scoped_lock lock(state.lock);
			if (!state.online)
				return;
			sample.batch = ++state.batch;
			sample.session = state.session;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player)
			return;
		RE::NiPointer<RE::Actor> mount;
		auto* actor = player->GetMount(mount) && mount ? mount.get() : player;
		Identify(sample, *player, *actor);
		const auto* map = RE::ControlMap::GetSingleton();
		if (!map || !map->IsMovementControlsEnabled())
			sample.flags |= ControlsDisabled;
		if (a_controls.data.autoMove)
			sample.flags |= AutoMove;
	}

	void End(RE::PlayerControls& a_controls)
	{
		if (--input.depth || !input.sample.session)
			return;
		auto& sample = input.sample;
		if (sample.flags & HasInput) {
			sample.outputX = a_controls.data.moveInputVec.x;
			sample.outputY = a_controls.data.moveInputVec.y;
			sample.flags |= HasOutput;
		}
		std::scoped_lock lock(state.lock);
		if (state.session == sample.session && state.latest.batch < sample.batch)
			state.latest = sample;
	}

	void Flag(MovementFlag a_flag)
	{
		if (InDispatch())
			input.sample.flags |= a_flag;
	}

	void Key(const RE::ButtonEvent* a_event, const RE::NiPoint2& a_input)
	{
		if (!a_event || a_event->GetDevice() != RE::INPUT_DEVICE::kKeyboard)
			return;
		const auto& name = a_event->QUserEvent();
		const auto* names = RE::UserEvents::GetSingleton();
		const bool side = name == names->strafeLeft || name == names->strafeRight;
		if (side || name == names->forward || name == names->back)
			Move(*a_event, a_input);
	}

	void Move(const RE::InputEvent& a_event, const RE::NiPoint2& a_value)
	{
		if (!InDispatch() || !std::isfinite(a_value.x) || !std::isfinite(a_value.y))
			return;
		const auto source = Source(a_event);
		auto& sample = input.sample;
		const bool mixed = sample.source != MovementSource::None && sample.source != source;
		sample.source = mixed ? MovementSource::Mixed : source;
		sample.flags |= HasInput;
		sample.inputX = a_value.x;
		sample.inputY = a_value.y;
		if (input.consumed)
			return;
		input.consumed = true;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player)
			return;
		SprintContext context{};
		context.movement = sample;
		InputFlags(context, *player);
		std::unique_lock lock(state.lock);
		if (!Available() || state.session != sample.session || !CanMove(*player, sample))
			return;
		Fill(context);
		state.busy = true;
		const auto policy = state.callbacks;
		lock.unlock();
		const auto choice = policy.onMove(policy.userData, &context);
		lock.lock();
		ApplyMove(*player, context, choice);
		UnlockProvider(lock);
	}

	Evaluation Before(RE::PlayerCharacter& a_player, RE::Actor& a_actor, bool a_sync)
	{
		Evaluation job{};
		auto& context = job.context;
		Flags(context, a_player, a_actor, a_sync);
		const auto mover = a_actor.GetFormID();
		std::unique_lock lock(state.lock);
		if (!Available())
			return job;
		state.busy = true;
		context.movement = state.latest;
		context.movement.session = state.session;
		context.evaluation = ++state.evaluation;
		if (state.ticket.id && state.ticket.mover != mover)
			Close(SprintResult::Lost);
		if (state.ticket.phase == Phase::Submitted && !(context.flags & RequestSet))
			Close(SprintResult::Lost);
		if (state.ticket.phase == Phase::Pending && (context.flags & RequestSet))
			Close(SprintResult::Lost);
		Fill(context);
		const auto listener = state.callbacks;
		lock.unlock();
		const auto choice = listener.beforeEvaluation(listener.userData, &context);
		lock.lock();
		if (state.session != context.movement.session || state.ticket.id != context.request)
			return job;
		if (!context.request || context.phase == Phase::Closing)
			return job;
		if (choice != SprintChoice::Default && choice != SprintChoice::WaiveRunning) {
			a_player.GetPlayerRuntimeData().playerFlags.isSprinting = false;
			Close(SprintResult::Withdrawn);
		}
		job.waive = choice == SprintChoice::WaiveRunning && state.ticket.phase == Phase::Submitted && Requested(a_player);
		return job;
	}

	void After(Evaluation a_eval, RE::PlayerCharacter& a_player, RE::Actor& a_actor, bool a_retained, bool a_sync)
	{
		auto& context = a_eval.context;
		if (!context.evaluation)
			return;
		Flags(context, a_player, a_actor, a_sync);
		std::unique_lock lock(state.lock);
		if (context.movement.session == state.session) {
			const auto policy = state.callbacks;
			Fill(context);
			SprintResult result = SprintResult::Unmanaged;
			if (context.phase == Phase::Pending)
				result = SprintResult::Pending;
			if (context.phase == Phase::Closing)
				result = state.ticket.end;
			if (context.phase == Phase::Submitted) {
				result = a_retained && (context.flags & RequestSet) ? SprintResult::Retained : SprintResult::Rejected;
			}
			if (result == SprintResult::Withdrawn || result == SprintResult::Lost || result == SprintResult::Rejected)
				state.ticket = {};
			lock.unlock();
			policy.afterEvaluation(policy.userData, &context, result);
			lock.lock();
		}
		UnlockProvider(lock);
	}

	APIResult Register(PluginHandle a_owner, const SprintPolicyV1* a_policy)
	{
		if (a_owner == SKSE::kInvalidPluginHandle || !a_policy || a_policy->size != sizeof(SprintPolicyV1))
			return APIResult::InvalidArgument;
		if (a_policy->version != 1 || !a_policy->onCandidate || !a_policy->onMove)
			return APIResult::InvalidArgument;
		if (!a_policy->beforeEvaluation || !a_policy->afterEvaluation || !a_policy->onReset)
			return APIResult::InvalidArgument;
		std::unique_lock lock(state.lock);
		if (!state.thread)
			return APIResult::MustKeep;
		if (state.thread != GetCurrentThreadId())
			return APIResult::BadThread;
		if (state.owner == a_owner)
			return APIResult::AlreadyGiven;
		if (state.owner != SKSE::kInvalidPluginHandle)
			return APIResult::AlreadyTaken;
		if (state.busy || state.online)
			return APIResult::MustKeep;
		state.busy = true;
		lock.unlock();
		const bool installed = SprintButton::Install();
		lock.lock();
		state.busy = false;
		if (!installed)
			return APIResult::MustKeep;
		state.callbacks = *a_policy;
		state.owner = a_owner;
		return APIResult::OK;
	}
}

bool Messaging::TDMInterface::GetLastMovementSample(TDM_API::MovementSample* a_out) const noexcept
{
	using namespace MovementExtension;
	if (!a_out)
		return false;
	std::scoped_lock lock(state.lock);
	if (!state.latest.session)
		return false;
	*a_out = state.latest;
	return true;
}

Messaging::APIResult Messaging::TDMInterface::RequestSprintPolicy(SKSE::PluginHandle a_owner, const TDM_API::SprintPolicyV1* a_policy) noexcept
{
	return MovementExtension::Register(a_owner, a_policy);
}

SKSE::PluginHandle Messaging::TDMInterface::GetSprintPolicyOwner() const noexcept
{
	using namespace MovementExtension;
	std::scoped_lock lock(state.lock);
	return state.owner;
}

Messaging::APIResult Messaging::TDMInterface::ReleaseSprintPolicy(SKSE::PluginHandle a_owner) noexcept
{
	using namespace MovementExtension;
	std::scoped_lock lock(state.lock);
	if (!state.thread)
		return APIResult::MustKeep;
	if (state.thread != GetCurrentThreadId())
		return APIResult::BadThread;
	if (a_owner != state.owner || a_owner == SKSE::kInvalidPluginHandle)
		return APIResult::NotOwner;
	if (state.busy || state.ticket.id)
		return APIResult::MustKeep;
	state.owner = SKSE::kInvalidPluginHandle;
	state.callbacks = {};
	return APIResult::OK;
}
