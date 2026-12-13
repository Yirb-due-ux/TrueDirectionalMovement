#include "ProceduralLean.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>

// Publish pitch and roll to the existing tdmlen layer after the actor's original update.
namespace ProceduralLean
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		std::atomic_uint64_t generation{};
		const RE::BSFixedString& Roll()
		{
			static const RE::BSFixedString name{ "TDM_Roll" };
			return name;
		}
		const RE::BSFixedString& Pitch()
		{
			static const RE::BSFixedString name{ "TDM_Pitch" };
			return name;
		}

		const RE::BShkbAnimationGraph* ActiveGraph(RE::Actor& a_actor)
		{
			RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
			if (!a_actor.GetAnimationGraphManager(manager) || !manager)
				return nullptr;
			const auto& data = manager->GetRuntimeData();
			const RE::BSSpinLockGuard lock{ data.updateLock };
			if (manager->graphs.empty())
				return nullptr;
			const auto index = manager->graphs.size() == 1 ? 0u : data.activeGraph;
			return index < manager->graphs.size() ? manager->graphs[index].get() : nullptr;
		}

		struct State
		{
			Lean::Filter filter;
			const RE::BShkbAnimationGraph* graph{};
			RE::NiPoint3 position{};
			std::uint64_t session{};
			bool bound{};
			bool writing{};

			bool Bind(RE::Actor& a_actor)
			{
				const auto* current = ActiveGraph(a_actor);
				const auto epoch = generation.load();
				if (current == graph && epoch == session)
					return bound;
				*this = {};
				session = epoch;
				graph = current;
				if (!current)
					return false;
				float angle{};
				bound = a_actor.GetGraphVariableFloat(Roll(), angle) && a_actor.GetGraphVariableFloat(Pitch(), angle);
				if (a_actor.IsPlayerRef())
					logger::info("[lean-bind] pitchAndRoll={} session={}", bound, session);
				writing = bound;
				return bound;
			}

			void Write(RE::Actor& a_actor, const Lean::Angles& a_angles)
			{
				const bool pitch = a_actor.SetGraphVariableFloat(Pitch(), a_angles.pitch);
				const bool roll = a_actor.SetGraphVariableFloat(Roll(), a_angles.roll);
				if (!pitch || !roll) {
					if (pitch)
						a_actor.SetGraphVariableFloat(Pitch(), 0.0f);
					if (roll)
						a_actor.SetGraphVariableFloat(Roll(), 0.0f);
					*this = {};
					return;
				}
				writing = a_angles.pitch != 0.0f || a_angles.roll != 0.0f;
			}

			void Stop(RE::Actor& a_actor)
			{
				if (writing && Bind(a_actor))
					Write(a_actor, {});
				filter.Reset();
			}
		};

		struct Slot
		{
			std::atomic_flag busy{};
			State state;
			Clock::time_point seen{};
		};

		Slot player;
		std::mutex registry;
		std::atomic_bool haveNpcs{};
		std::unordered_map<RE::FormID, std::shared_ptr<Slot>> actors;

		std::shared_ptr<Slot> ActorSlot(RE::FormID a_id, bool a_enabled)
		{
			const auto now = Clock::now();
			std::scoped_lock lock(registry);
			auto it = actors.find(a_id);
			if (it == actors.end()) {
				if (!a_enabled)
					return {};
				// Only prune on arrival. Never keep an actor or its animation graph alive.
				std::erase_if(actors, [now](const auto& a_item) {
					return a_item.second.use_count() == 1 && now - a_item.second->seen > std::chrono::seconds(10);
				});
				it = actors.emplace(a_id, std::make_shared<Slot>()).first;
			}
			auto slot = it->second;
			if (!a_enabled)
				actors.erase(it);
			haveNpcs.store(!actors.empty());
			slot->seen = now;
			return slot;
		}

		bool OnGround(RE::Actor& a_actor)
		{
			if (a_actor.IsInMidair() || a_actor.AsActorState()->IsSwimming() || a_actor.IsOnMount())
				return false;
			if (!a_actor.IsPlayerRef())
				return true;
			const auto* camera = RE::PlayerCamera::GetSingleton();
			return camera && camera->IsInThirdPerson();
		}

		void Apply(State& a_state, RE::Actor& a_actor, const Options& a_options, float a_dt)
		{
			auto* controller = a_actor.GetCharController();
			if (!controller || !OnGround(a_actor)) {
				a_state.Stop(a_actor);
				return;
			}
			if (!a_state.Bind(a_actor))
				return;
			const auto position = a_actor.GetPosition();
			// A warp changes the transform discontinuously. Locking a nearby target does not.
			if ((position - a_state.position).SqrLength() > 128.0f * 128.0f)
				a_state.filter.Reset();
			a_state.position = position;
			RE::hkVector4 velocity{};
			controller->GetLinearVelocityImpl(velocity);
			const float scale = RE::bhkWorld::GetWorldScaleInverse();
			const auto& linear = velocity.quad.m128_f32;
			const bool attacking = a_actor.AsActorState()->actorState1.meleeAttackState != RE::ATTACK_STATE_ENUM::kNone;
			// Character::Update supplied zero on every measured NPC tick. Its controller advances independently.
			const float elapsed = a_actor.IsPlayerRef() ? a_dt : controller->stepInfo.deltaTime;
			const Lean::Sample sample{ elapsed, a_actor.GetAngleZ(), linear[0] * scale, linear[1] * scale };
			auto result = a_state.filter.Update(sample, a_options.Model(), attacking);
			const float cap = a_options.capTenths * 0.1f;
			const float lengthSquared = result.pitch * result.pitch + result.roll * result.roll;
			if (lengthSquared > cap * cap) {
				const float factor = cap / std::sqrt(lengthSquared);
				result.pitch *= factor;
				result.roll *= factor;
			}
			if (std::abs(result.pitch) < 0.001f)
				result.pitch = 0;
			if (std::abs(result.roll) < 0.001f)
				result.roll = 0;
			if (a_state.writing || result.pitch != 0 || result.roll != 0)
				a_state.Write(a_actor, result);
		}
	}

	void Reset()
	{
		++generation;
		std::scoped_lock lock(registry);
		actors.clear();
		haveNpcs.store(false);
	}

	void Update(RE::Actor& a_actor, float a_dt)
	{
		const bool isPlayer = a_actor.IsPlayerRef();
		const auto options = GetOptions();
		if (!isPlayer && (!options.npcs || !options.percent) && !haveNpcs.load())
			return;
		const auto* process = a_actor.GetActorRuntimeData().currentProcess;
		const bool enabled = options.percent && (isPlayer || options.npcs) && process && process->InHighProcess();
		const auto npc = isPlayer ? nullptr : ActorSlot(a_actor.GetFormID(), enabled);
		if (!isPlayer && !npc)
			return;
		auto& slot = isPlayer ? player : *npc;
		if (slot.busy.test_and_set(std::memory_order_acquire))
			return;
		if (enabled)
			Apply(slot.state, a_actor, options, a_dt);
		else
			slot.state.Stop(a_actor);
		slot.busy.clear(std::memory_order_release);
	}
}
