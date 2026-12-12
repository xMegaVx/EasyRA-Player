#include "achievement_manager.h"
#include "main_data.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string_view>
#include <vector>
#include "output.h"
#include "retroachievements_memory.h"
#include "achievement_popup.h"

#include "achievement_dev_set.h"
#include "bitmap.h"
#include "filefinder.h"
#include "font.h"
#include "game_clock.h"

extern "C" {
#include <rc_runtime.h>
#include <rc_runtime_types.h>
}

#ifdef _WIN32
#include <thread>
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

// ≪ Section Index ≫
// Local Unlock Storage
// Runtime Events
// Runtime & Catalog
// Challenge Indicators
// Measured Indicators

namespace AchievementManager {

	// ≪ Local Unlock Storage ≫

	namespace {
		namespace fs = std::filesystem;

		constexpr char unlock_filename[] = "unlocked-achievements.txt";
		fs::path unlock_path;
		std::set<int> unlocked_ids;
		std::set<int> pending_unlocks;

		class UnlockWriteLock {
		public:
			explicit UnlockWriteLock(const fs::path& path) {
#ifdef _WIN32
				auto lock_path = path;
				lock_path += ".lock";
				const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
				do {
					handle = CreateFileW(lock_path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
						OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
					if (handle != INVALID_HANDLE_VALUE) {
						locked = true;
						break;
					}
					const auto error = GetLastError();
					if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED) {
						break;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(10));
				} while (std::chrono::steady_clock::now() < deadline);
#elif defined(__unix__) || defined(__APPLE__)
				fd = open(path.parent_path().c_str(), O_RDONLY | O_CLOEXEC);
				locked = fd >= 0 && flock(fd, LOCK_EX) == 0;
#else
				(void)path;
				locked = true;
#endif
			}

			~UnlockWriteLock() {
#ifdef _WIN32
				if (handle != INVALID_HANDLE_VALUE) {
					CloseHandle(handle);
				}
#elif defined(__unix__) || defined(__APPLE__)
				if (fd >= 0) {
					close(fd);
				}
#endif
			}

			UnlockWriteLock(const UnlockWriteLock&) = delete;
			UnlockWriteLock& operator=(const UnlockWriteLock&) = delete;
			explicit operator bool() const { return locked; }

		private:
			bool locked = false;
#ifdef _WIN32
			HANDLE handle = INVALID_HANDLE_VALUE;
#elif defined(__unix__) || defined(__APPLE__)
			int fd = -1;
#endif
		};

		fs::path FindUnlockPath() {
			const auto game = FileFinder::Game();
			if (!game.IsFeatureSupported(Filesystem::Feature::Write)) {
				return {};
			}
			const auto tsv = game.FindFile(AchievementDevSet::Directory, AchievementDevSet::Filename);
			if (tsv.empty()) {
				return {};
			}
			const auto game_path = FileFinder::GetFullFilesystemPath(game);
			if (game_path.find("://") != std::string::npos) {
				return {};
			}
			return fs::u8path(game_path) / fs::u8path(tsv).parent_path() / unlock_filename;
		}

		bool ReadUnlocks(const fs::path& path, std::set<int>& ids) {
			std::ifstream input(path, std::ios::binary);
			if (!input) {
				std::error_code error;
				return !fs::exists(path, error) && !error;
			}

			std::string line;
			bool first_line = true;
			while (std::getline(input, line)) {
				std::string_view text(line);
				if (first_line && text.substr(0, 3) == "\xEF\xBB\xBF") {
					text.remove_prefix(3);
				}
				first_line = false;
				const auto start = text.find_first_not_of(" \t\r");
				if (start == std::string_view::npos) {
					continue;
				}
				text = text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
				int id = 0;
				const auto end = text.data() + text.size();
				const auto parsed = std::from_chars(text.data(), end, id);
				if (parsed.ec == std::errc{} && parsed.ptr == end && id > 0) {
					ids.insert(id);
				}
			}
			return input.eof() && !input.bad();
		}

		bool WriteUnlocks(bool reset = false) {
			if (unlock_path.empty()) {
				return false;
			}
			const UnlockWriteLock lock(unlock_path);
			if (!lock) {
				return false;
			}

			// Merge disk IDs under the lock | preserve unlocks from another running player

			std::set<int> ids = pending_unlocks;
			if (!reset && !ReadUnlocks(unlock_path, ids)) {
				return false;
			}

			auto temporary_path = unlock_path;
			temporary_path += ".tmp";
			std::ofstream output(temporary_path, std::ios::trunc);
			if (!output) {
				return false;
			}
			for (int id : ids) {
				output << id << '\n';
			}
			output.close();

			std::error_code error;
			if (output) {
				fs::rename(temporary_path, unlock_path, error);
				if (!error) {
					pending_unlocks.clear();
					return true;
				}
			}
			fs::remove(temporary_path, error);
			return false;
		}
	}

	// ≪ Runtime Events ≫

	namespace {

		bool initialized = false;

		rc_runtime_t test_runtime{};

		std::vector<AchievementDefinition> dev_set;

		struct PrimedChallenge {
			int id;
			BitmapRef badge;
		};

		std::vector<PrimedChallenge> primed_challenges;

		struct MeasuredIndicator {
			int id;
			BitmapRef badge;
			Game_Clock::time_point expires_at;
		};

		std::vector<MeasuredIndicator> measured_indicators;

		const AchievementDefinition* FindById(int achievement_id);
		bool ContainsUnlockedId(int achievement_id);

		void ShowChallenge(int id) {
			const auto* achievement = FindById(id);
			if (!achievement || !achievement->badge || ContainsUnlockedId(id)) {
				return;
			}
			const auto existing = std::find_if(primed_challenges.begin(), primed_challenges.end(),
				[id](const PrimedChallenge& challenge) { return challenge.id == id; });
			if (existing == primed_challenges.end()) {
				primed_challenges.push_back({id, achievement->badge});
			}
		}

		void HideChallenge(int id) {
			const auto challenge = std::find_if(primed_challenges.begin(), primed_challenges.end(),
				[id](const PrimedChallenge& entry) { return entry.id == id; });
			if (challenge != primed_challenges.end()) {
				primed_challenges.erase(challenge);
			}
		}

		void HideMeasured(int id) {
			measured_indicators.erase(std::remove_if(measured_indicators.begin(), measured_indicators.end(),
				[id](const MeasuredIndicator& entry) { return entry.id == id; }), measured_indicators.end());
		}

		void UpdateMeasured(int id, int32_t progress) {
			if (progress == 0) {
				HideMeasured(id);
				return;
			}

			const auto expires_at = Game_Clock::GetFrameTime() + std::chrono::seconds(3);
			const auto existing = std::find_if(measured_indicators.begin(), measured_indicators.end(),
				[id](const MeasuredIndicator& entry) { return entry.id == id; });
			if (existing != measured_indicators.end()) {
				existing->expires_at = expires_at;
				return;
			}

			const auto* achievement = FindById(id);
			if (achievement && achievement->badge && !ContainsUnlockedId(id)) {
				measured_indicators.push_back({id, achievement->badge, expires_at});
			}
		}


		uint32_t RC_CCONV PeekEVMM(
			uint32_t address,
			uint32_t num_bytes,
			void*
		) {
			if (
				num_bytes == 0 ||
				num_bytes > 4
				) {
				return 0;
			}

			std::uint8_t bytes[4] = {
				0,
				0,
				0,
				0
			};

			const std::uint32_t bytes_read =
				RetroAchievementsMemory::Read(
					address,
					bytes,
					num_bytes
				);

			if (bytes_read != num_bytes) {
				return 0;
			}

			std::uint32_t value = 0;

			for (
				std::uint32_t i = 0;
				i < num_bytes;
				++i
				) {
				value |=
					static_cast<std::uint32_t>(
						bytes[i]
						) << (i * 8);
			}
			return value;
		}

		void RC_CCONV RuntimeEventHandler(
			const rc_runtime_event_t* event
		) {
			if (!event) {
				return;
			}

			switch (event->type) {

			case RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED:

				Output::Debug(
					"Local RA achievement triggered: ID={}",
					event->id
				);

				AchievementManager::Unlock(
					static_cast<int>(
						event->id
						)
				);

				break;

			case RC_RUNTIME_EVENT_ACHIEVEMENT_PRIMED:
				ShowChallenge(static_cast<int>(event->id));

				Output::Debug(
					"Local RA achievement primed: ID={}",
					event->id
				);

				break;

			case RC_RUNTIME_EVENT_ACHIEVEMENT_UNPRIMED:
				HideChallenge(static_cast<int>(event->id));
				break;

			case RC_RUNTIME_EVENT_ACHIEVEMENT_DISABLED:
				HideChallenge(static_cast<int>(event->id));
				HideMeasured(static_cast<int>(event->id));
				break;

			case RC_RUNTIME_EVENT_ACHIEVEMENT_PROGRESS_UPDATED:
				UpdateMeasured(static_cast<int>(event->id), event->value);
				break;

			case RC_RUNTIME_EVENT_ACHIEVEMENT_RESET:

				Output::Debug(
					"Local RA achievement reset: ID={}",
					event->id
				);

				break;

			default:
				break;
			}
		}

		// Find achievement definition by ID


		const AchievementDefinition* FindById(int achievement_id) {
			const auto& achievements = AchievementManager::GetAll();

			for (const auto& achievement : achievements) {
				if (achievement.id == achievement_id) {
					return &achievement;
				}
			}

			return nullptr;
		}

		// Returns whether ID exists in unlocked list

		bool ContainsUnlockedId(int achievement_id) {
			return unlocked_ids.find(achievement_id) != unlocked_ids.end();
		}

	}

	// ≪ Runtime & Catalog ≫


	void Initialize() {
		if (initialized) {
			return;
		}

		initialized = true;

		unlock_path.clear();
		unlocked_ids.clear();
		pending_unlocks.clear();
		primed_challenges.clear();
		measured_indicators.clear();
		dev_set.clear();
		rc_runtime_init(&test_runtime);
	}

	void LoadDevSetForProject() {
		if (initialized) {
			rc_runtime_destroy(&test_runtime);
			initialized = false;
		}
		Initialize();
		dev_set = AchievementDevSet::Load(test_runtime);
		if (dev_set.empty()) {
			return;
		}
		unlock_path = FindUnlockPath();
		if (unlock_path.empty()) {
			Output::Warning("Could not locate a writable game folder for {}", unlock_filename);
			return;
		}
		if (!ReadUnlocks(unlock_path, unlocked_ids)) {
			unlocked_ids.clear();
			Output::Warning("Could not read {}", unlock_path.u8string());
			return;
		}
		for (const auto& achievement : dev_set) {
			if (ContainsUnlockedId(achievement.id)) {
				if (auto* trigger = rc_runtime_get_achievement(&test_runtime, achievement.id)) {
					trigger->state = RC_TRIGGER_STATE_TRIGGERED;
				}
			}
		}
	}

	void DoFrame() {
		Initialize();

		//Not evaluate local achievements until an RPG Maker game runtime exists

		if (!Main_Data::game_switches) {
			return;
		}

		const auto now = Game_Clock::GetFrameTime();
		measured_indicators.erase(std::remove_if(measured_indicators.begin(), measured_indicators.end(),
			[now](const MeasuredIndicator& entry) { return entry.expires_at <= now; }), measured_indicators.end());

		rc_runtime_do_frame(
			&test_runtime,
			RuntimeEventHandler,
			PeekEVMM,
			nullptr,
			nullptr
		);
	}


	// ≪ Challenge Indicators ≫

	void DrawChallengeIndicators(Bitmap& surface) {
		constexpr int icon_size = 24;
		constexpr int margin = 8;
		constexpr int gap = 4;
		constexpr std::size_t max_icons = 5;

		int x = surface.GetWidth() - margin - icon_size;
		const int y = surface.GetHeight() - margin - icon_size;
		if (y < 0 || RetroAchievementsMemory::IsLoadingSave()) {
			return;
		}

		// Keep extra challenges queued while all five slots are occupied

		const auto count = std::min(max_icons, primed_challenges.size());
		for (std::size_t i = 0; i < count && x >= 0; ++i, x -= icon_size + gap) {
			const auto& badge = *primed_challenges[i].badge;
			surface.StretchBlit(Rect(x, y, icon_size, icon_size), badge, badge.GetRect(), Opacity::Opaque());
		}
	}

	// ≪ Measured Indicators ≫

	void DrawMeasuredIndicators(Bitmap& surface) {
		if (measured_indicators.empty() || RetroAchievementsMemory::IsLoadingSave()) {
			return;
		}

		constexpr int icon_size = 24;
		constexpr int margin = 8;
		constexpr int gap = 4;
		constexpr int max_icons = 5;

		const auto& font = *Font::DefaultBitmapFont();
		const auto now = Game_Clock::GetFrameTime();
		const int x = margin;
		const int text_x = x + icon_size + gap;
		int y = surface.GetHeight() - margin - icon_size;
		int count = 0;
		for (const auto& entry : measured_indicators) {
			if (y < margin || count == max_icons) {
				break;
			}
			if (entry.expires_at <= now) {
				continue;
			}

			char progress[32];
			if (rc_runtime_format_achievement_measured(&test_runtime, entry.id, progress, sizeof(progress)) <= 0) {
				continue;
			}

			const auto& badge = *entry.badge;
			surface.StretchBlit(Rect(x, y, icon_size, icon_size), badge, badge.GetRect(), Opacity::Opaque());

			const int text_y = y + (icon_size - Text::GetSize(font, progress).height) / 2;
			Text::Draw(surface, text_x + 1, text_y + 1, font, Color(0, 0, 0, 255), progress);
			Text::Draw(surface, text_x, text_y, font, Color(255, 255, 255, 255), progress);

			++count;
			y -= icon_size + gap;
		}
	}

	// Get all

	const std::vector<AchievementDefinition>& GetAll() {
		Initialize();
		return dev_set;
	}



	// Is unlocked


	bool IsUnlocked(int achievement_id) {
		Initialize();

		return ContainsUnlockedId(achievement_id);
	}



	// Unlock


	bool Unlock(int achievement_id) {
		Initialize();



		// Already unlocked


		if (ContainsUnlockedId(achievement_id)) {
			return false;
		}



		// Find definition


		const AchievementDefinition* achievement =
			FindById(achievement_id);

		if (achievement == nullptr) {
			Output::Warning(
				"Attempted to unlock unknown achievement ID {}.",
				achievement_id
			);

			return false;
		}



		// Unlock


		unlocked_ids.insert(achievement_id);
		if (!unlock_path.empty()) {
			pending_unlocks.insert(achievement_id);
			if (!WriteUnlocks()) {
				Output::Warning("Could not save local achievement unlock {} to {}", achievement_id, unlock_path.u8string());
			}
		}
		HideChallenge(achievement_id);
		HideMeasured(achievement_id);


		Output::Debug(
			"Achievement unlocked: ID={} | {}",
			achievement->id,
			achievement->name
		);

		//Local achievement popup.

		AchievementPopup::PopupData popup;

		popup.achievement_id =
			static_cast<std::uint32_t>(
				achievement->id
				);

		popup.title =
			achievement->DisplayTitle();

		popup.description =
			achievement->description;

		popup.badge_name.clear();
		popup.badge = achievement->badge;

		popup.hardcore =
			false;

		popup.official =
			false;


		AchievementPopup::Show(
			popup
		);


		return true;
	}



	// Switch changed


	void OnSwitchChanged(
		int switch_id,
		bool old_value,
		bool new_value
	) {

		//Legacy notification hook.

		(void)switch_id;
		(void)old_value;
		(void)new_value;
	}

	void OnVariableChanged(
		int variable_id,
		int old_value,
		int new_value
	) {
		//Legacy notification hook.

		(void)variable_id;
		(void)old_value;
		(void)new_value;
	}



	// Locked list


	std::vector<const AchievementDefinition*> GetLocked() {
		Initialize();

		std::vector<const AchievementDefinition*> result;

		const auto& achievements = GetAll();

		for (const auto& achievement : achievements) {
			if (!IsUnlocked(achievement.id)) {
				result.push_back(
					&achievement
				);
			}
		}

		return result;
	}



	// Unlocked list


	std::vector<const AchievementDefinition*> GetUnlocked() {
		Initialize();

		std::vector<const AchievementDefinition*> result;

		const auto& achievements = GetAll();

		for (const auto& achievement : achievements) {
			if (IsUnlocked(achievement.id)) {
				result.push_back(
					&achievement
				);
			}
		}

		return result;
	}



	// Debug reset


	void ResetForTesting() {
		Initialize();

		unlocked_ids.clear();
		pending_unlocks.clear();
		primed_challenges.clear();
		measured_indicators.clear();

		rc_runtime_reset(
			&test_runtime
		);
		if (!unlock_path.empty() && !WriteUnlocks(true)) {
			Output::Warning("Could not clear local achievement unlocks from {}", unlock_path.u8string());
		}

		Output::Debug(
			"Achievement state and local rcheevos runtime reset."
		);
	}
	} // namespace AchievementManager
