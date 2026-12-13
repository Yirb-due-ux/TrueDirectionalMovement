#include "ProceduralLean.h"
#include "Settings.h"

#include <atomic>
#include <mutex>
#define IMGUI_USE_WCHAR32
#undef min
#undef max
#include <FUCK_API.h>

// The optional tool and TDM's MCM share the existing user INI and one published snapshot.
namespace ProceduralLean
{
	namespace
	{
		constexpr auto file = "Data/MCM/Settings/TrueDirectionalMovement.ini";
		constexpr auto section = "Leaning";
		std::atomic<Options> current{};
		std::mutex files;

		int Number(double a_value, int a_default, int a_min, int a_max)
		{
			if (!std::isfinite(a_value))
				return a_default;
			return static_cast<int>(std::round(std::clamp(a_value, double(a_min), double(a_max))));
		}

		bool Save(Options a_values)
		{
			std::scoped_lock lock(files);
			CSimpleIniA ini;
			ini.SetUnicode();
			std::error_code error;
			std::filesystem::create_directories("Data/MCM/Settings", error);
			if (error || (std::filesystem::exists(file, error) && ini.LoadFile(file) < 0) || error)
				return false;
			ini.SetLongValue(section, "bEnableLeaning", a_values.percent > 0);
			ini.SetLongValue(section, "bEnableLeaningNPC", a_values.npcs);
			// MCM must be able to re-enable a slider which was turned down to zero.
			if (a_values.percent)
				ini.SetDoubleValue(section, "fLeaningMult", a_values.percent / 50.0);
			ini.SetDoubleValue(section, "fLeaningSpeed", 300.0 / a_values.halfLifeMs);
			ini.SetLongValue(section, "bLeanStartStop", a_values.startStop);
			ini.SetLongValue(section, "iLeanFullTurn", a_values.fullTurn);
			ini.SetLongValue(section, "iLeanDeadZone", a_values.deadZone);
			ini.SetLongValue(section, "iLeanReferenceSpeed", a_values.reference);
			return ini.SaveFile(file) >= 0;
		}

		class Tool final : public FUCK::ITool
		{
		public:
			const char* Name() const override { return "TDM Leaning"; }

			void OnOpen() override
			{
				logger::info("[lean-tool] opened");
			}

			void OnClose() override
			{
				Flush();
			}

			void Draw() override
			{
				auto values = GetOptions();
				bool changed = Slider("Strength", values.percent, 0, 150, "%d%%");
				bool startStop = values.startStop;
				bool npcs = values.npcs;
				changed |= FUCK::ToggleButton(startStop ? "Start and stop lean (On)" : "Start and stop lean (Off)", &startStop);
				changed |= FUCK::ToggleButton(npcs ? "Also affect NPCs (On)" : "Also affect NPCs (Off)", &npcs);
				values.startStop = startStop;
				values.npcs = npcs;
				if (FUCK::CollapsingHeader("Turn response")) {
					changed |= Slider("Full lean at", values.fullTurn, 30, 180, "%d deg/s");
					changed |= Slider("Small turn filter", values.deadZone, 0, 6, "%d deg");
					changed |= Slider("Response half-life", values.halfLifeMs, 30, 180, "%d ms");
				}
				if (changed) {
					current.store(values);
					dirty = true;
				}
				if (!FUCK::IsAnyItemActive())
					Flush();
				if (failed)
					FUCK::TextUnformatted("Cannot save the TDM settings file.");
			}

		private:
			static bool Slider(const char* a_label, std::uint8_t& a_value, int a_min, int a_max, const char* a_format)
			{
				int edit = a_value;
				if (!FUCK::SliderInt(a_label, &edit, a_min, a_max, a_format))
					return false;
				a_value = static_cast<std::uint8_t>(std::clamp(edit, a_min, a_max));
				return true;
			}

			void Flush()
			{
				if (!dirty)
					return;
				dirty = false;
				failed = !Save(GetOptions());
				logger::info("[lean-tool] saved={}", !failed);
			}
			bool dirty{};
			bool failed{};
		};
	}

	Options GetOptions()
	{
		return current.load();
	}

	void Connect()
	{
		if (!FUCK::Connect("TrueDirectionalMovement")) {
			logger::info("[lean-tool] optional API 11 unavailable, using MCM");
			return;
		}
		static Tool tool;
		FUCK::RegisterTool(&tool);
		logger::info("[lean-tool] registered api={}", FUCK::GetInterface()->version);
	}

	void Load()
	{
		std::scoped_lock lock(files);
		CSimpleIniA ini;
		ini.SetUnicode();
		ini.LoadFile(file);
		Options values;
		// Keep old values meaningful: multiplier 2 gives 100%, speed 4 gives 75 ms.
		const auto strength = Number(Settings::fLeaningMult * 50.0, 100, 0, 150);
		values.percent = static_cast<std::uint8_t>(Settings::bEnableLeaning ? strength : 0);
		values.npcs = Settings::bEnableLeaningNPC;
		// The two axes together never exceed 7.5 degrees, even at 150% strength.
		values.capTenths = static_cast<std::uint8_t>(Number(Settings::fMaxLeaningStrength * 10.0, 100, 1, 100));
		const auto speed = Settings::fLeaningSpeed;
		values.halfLifeMs = static_cast<std::uint8_t>(Number(speed > 0 ? 300.0 / speed : 30.0, 75, 30, 180));
		values.startStop = ini.GetBoolValue(section, "bLeanStartStop", true);
		values.fullTurn = static_cast<std::uint8_t>(Number(ini.GetDoubleValue(section, "iLeanFullTurn", 60), 60, 30, 180));
		values.deadZone = static_cast<std::uint8_t>(Number(ini.GetDoubleValue(section, "iLeanDeadZone", 0), 0, 0, 6));
		values.reference = static_cast<std::uint16_t>(Number(ini.GetDoubleValue(section, "iLeanReferenceSpeed", 280), 280, 60, 1200));
		current.store(values);
		logger::info("[lean] percent={} startStop={} npcs={} turn={} dead={} half={} reference={}",
			values.percent, bool(values.startStop), bool(values.npcs), values.fullTurn, values.deadZone, values.halfLifeMs, values.reference);
	}
}
