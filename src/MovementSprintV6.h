#pragma once

#include "TrueDirectionalMovementAPI.h"

#include <cstdint>
#include <type_traits>

// TDM V6 movement snapshots and one optional sprint policy.
namespace TDM_API
{
	inline constexpr std::uint32_t MovementSprintVersion = 6;
	// Broadcast from the TDM data-loaded thread. A client which loaded first can retry here.
	inline constexpr std::uint32_t MovementReady = 0x364D4454;
	enum class MovementSource : std::uint8_t
	{
		None,
		Gamepad,
		Keyboard,
		Other,
		Mixed
	};

	enum MovementFlag : std::uint32_t
	{
		HasInput = 1u << 0,
		HasOutput = 1u << 1,
		DirectionApplied = 1u << 2,
		PivotBrake = 1u << 3,
		BounceFiltered = 1u << 4,
		AutoMove = 1u << 5,
		Mounted = 1u << 6,
		TargetLocked = 1u << 7,
		FreeCamera = 1u << 8,
		ControlsDisabled = 1u << 9
	};

	// Input is mapped movement before TDM steering. Output is the final controls vector.
	struct MovementSample
	{
		std::uint64_t session;
		std::uint64_t batch;
		std::uint32_t playerFormID;
		std::uint32_t moverFormID;
		std::uint32_t flags;
		MovementSource source;
		DirectionalMovementMode mode;
		std::uint16_t reserved;
		float inputX;
		float inputY;
		float outputX;
		float outputY;
	};

	enum class SprintPhase : std::uint8_t
	{
		None,
		Candidate,
		Pending,
		Submitted,
		Closing
	};

	enum SprintFlag : std::uint32_t
	{
		RequestSet = 1u << 0,
		ActorSprinting = 1u << 1,
		Synchronized = 1u << 2,
		Dodging = 1u << 3,
		FreeCameraLockBranch = 1u << 4
	};

	struct SprintContext
	{
		MovementSample movement;
		std::uint64_t request;
		std::uint64_t evaluation;
		std::uint32_t flags;
		SprintPhase phase;
		MovementSource buttonSource;
		std::uint16_t reserved;
	};

	enum class ButtonChoice : std::uint8_t
	{
		Pass,
		Defer
	};
	enum class MoveChoice : std::uint8_t
	{
		Keep,
		Submit,
		Withdraw
	};
	enum class SprintChoice : std::uint8_t
	{
		Default,
		WaiveRunning,
		Withdraw
	};
	enum class SprintResult : std::uint8_t
	{
		Unmanaged,
		Pending,
		Retained,
		Rejected,
		Withdrawn,
		Lost
	};

	// TDM copies the table. Keep the callbacks and userData alive through successful release.
	// Calls are serialized but can run on different threads. Never retain the borrowed context.
	// Defer a new button request, submit on movement, then waive only the Running prerequisite.
	struct SprintPolicyV1
	{
		std::uint32_t size{ sizeof(SprintPolicyV1) };
		std::uint32_t version{ 1 };
		void* userData{};
		ButtonChoice (*onCandidate)(void*, const SprintContext*) noexcept {};
		MoveChoice (*onMove)(void*, const SprintContext*) noexcept {};
		SprintChoice (*beforeEvaluation)(void*, const SprintContext*) noexcept {};
		void (*afterEvaluation)(void*, const SprintContext*, SprintResult) noexcept {};
		void (*onReset)(void*, std::uint64_t a_newSession) noexcept {};
	};

	class IVTDM6 : public IVTDM5
	{
	public:
		// Copies the last completed input batch. A batch without movement has no HasInput flag.
		[[nodiscard]] virtual bool GetLastMovementSample(MovementSample* a_out) const noexcept = 0;
		// One owner. Register on the data-loaded thread before play. The button chain needs SE 1.5.97.
		[[nodiscard]] virtual APIResult RequestSprintPolicy(PluginHandle a_owner, const SprintPolicyV1* a_policy) noexcept = 0;
		[[nodiscard]] virtual PluginHandle GetSprintPolicyOwner() const noexcept = 0;
		// Release on the same thread when idle. MustKeep leaves the current callbacks installed.
		[[nodiscard]] virtual APIResult ReleaseSprintPolicy(PluginHandle a_owner) noexcept = 0;
	};

	// Query at SKSE PostLoad or later. Never cast a future upstream interface to this fork's V6.
	using MovementSprintQuery = IVTDM6* (*)(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) noexcept;

	[[nodiscard]] inline IVTDM6* RequestMovementSprintAPI() noexcept
	{
		const auto module = GetModuleHandleW(L"TrueDirectionalMovement.dll");
		if (!module)
			return nullptr;
		const auto query = reinterpret_cast<MovementSprintQuery>(GetProcAddress(module, "RequestMovementSprintAPI"));
		if (!query)
			return nullptr;
		return query(MovementSprintVersion, sizeof(MovementSample), sizeof(SprintContext), sizeof(SprintPolicyV1));
	}

	static_assert(sizeof(MovementSample) == 48 && alignof(MovementSample) == 8);
	static_assert(sizeof(SprintContext) == 72 && alignof(SprintContext) == 8);
	static_assert(sizeof(SprintPolicyV1) == 56 && alignof(SprintPolicyV1) == 8);
	static_assert(std::is_trivially_copyable_v<MovementSample>);
	static_assert(std::is_trivially_copyable_v<SprintContext>);
	static_assert(std::is_trivially_copyable_v<SprintPolicyV1>);
}
