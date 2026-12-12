#ifndef EP_ACHIEVEMENT_DEV_SET_H
#define EP_ACHIEVEMENT_DEV_SET_H

#include <vector>
#include <rc_runtime.h>
#include "achievement.h"

namespace AchievementDevSet {
	inline constexpr char Directory[] = "RetroAchievements";
	inline constexpr char Filename[] = "achievements-dev.tsv";

	// Missing TSV or no valid rows = empty set

	std::vector<AchievementDefinition> Load(rc_runtime_t& runtime);
}

#endif
