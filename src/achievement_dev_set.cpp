#include "achievement_dev_set.h"
#include "bitmap.h"
#include "filefinder.h"
#include "output.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <utility>

// ≪ Section Index ≫
// Achievement Registration
// Condition Table Columns
// Condition Serialization
// Achievement Groups
// Legacy Rules
// TSV Loading

namespace AchievementDevSet {
	namespace {
		constexpr const char* filename = Filename;

		// ≪ Achievement Registration ≫

		BitmapRef LoadBadge(int id) {
			const auto badge_filename = std::to_string(id) + ".png";
			auto file = FileFinder::Game().OpenFile(Directory, badge_filename);
			if (!file) {
				return {};
			}

			// Check PNG dimensions before allocating pixel data

			constexpr unsigned char expected_header[] = {
				0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
				0, 0, 0, 13, 'I', 'H', 'D', 'R',
				0, 0, 0, 64, 0, 0, 0, 64
			};
			char header[sizeof(expected_header)];
			if (!file.read(header, sizeof(header)) || std::memcmp(header, expected_header, sizeof(header)) != 0) {
				Output::Warning("Ignoring achievement badge {} | Expected a 64x64 PNG", badge_filename);
				return {};
			}

			file.seekg(0);
			return Bitmap::Create(std::move(file), true, Bitmap::Flag_ReadOnly);
		}

		void RegisterAchievement(rc_runtime_t& runtime, std::vector<AchievementDefinition>& achievements,
			AchievementDefinition achievement, const std::string& rule, int line_number) {
			const int id = achievement.id;
			const int result = rc_runtime_activate_achievement(&runtime, id, rule.c_str(), nullptr, 0);
			if (result != RC_OK) {
				Output::Warning("{}:{}: invalid condition for achievement {} ({})",
					filename, line_number, id, rc_error_str(result));
				return;
			}

			achievement.badge = LoadBadge(id);
			achievements.push_back(std::move(achievement));
			Output::Debug("{}:{}: activated achievement {} | {}", filename, line_number, id, rule);
		}

		// ≪ Condition Table Columns ≫

		enum Column {
			Id, Title, Description, Points, Flag,
			LeftType, LeftSize, LeftValue, Operator, RightType, RightSize, RightValue, Hits,
			ColumnCount
		};
		using Columns = std::array<std::size_t, ColumnCount>;
		using Cells = std::vector<std::string_view>;

		std::string_view Trim(std::string_view text) {
			constexpr std::string_view whitespace = " \t\r";
			const auto start = text.find_first_not_of(whitespace);
			if (start == std::string_view::npos) {
				return {};
			}
			return text.substr(start, text.find_last_not_of(whitespace) - start + 1);
		}

		std::string Key(std::string_view text) {
			std::string key;
			for (char c : text) {
				if (c != ' ' && c != '-' && c != '_') {
					key += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
				}
			}
			return key;
		}

		Cells SplitRow(std::string_view line) {
			Cells cells;
			for (;;) {
				const auto tab = line.find('\t');
				cells.push_back(Trim(line.substr(0, tab)));
				if (tab == std::string_view::npos) {
					return cells;
				}
				line.remove_prefix(tab + 1);
			}
		}

		std::optional<Columns> ReadColumns(const Cells& header) {
			constexpr std::array<std::string_view, 9> required = {
				"id", "type", "size", "memory", "cmp", "type", "size", "mem/value", "hits"
			};
			constexpr std::array<Column, required.size()> required_columns = {
				Id, LeftType, LeftSize, LeftValue, Operator, RightType, RightSize, RightValue, Hits
			};
			constexpr std::array<std::string_view, 4> optional = {"title", "description", "points", "flag"};
			Columns columns;
			columns.fill(std::string_view::npos);
			std::size_t next_required = 0;
			for (std::size_t i = 0; i < header.size(); ++i) {
				const auto name = Key(header[i]);
				if (name.empty() && next_required == required.size()) {
					continue;
				}
				const auto extra = std::find(optional.begin(), optional.end(), name);
				if (extra != optional.end()) {
					auto& index = columns[Title + (extra - optional.begin())];
					if (index != std::string_view::npos) {
						return std::nullopt;
					}
					index = i;
				} else if (next_required < required.size() &&
					(name == required[next_required] || (required_columns[next_required] == RightValue && name == "mem/val"))) {
					columns[required_columns[next_required++]] = i;
				} else {
					return std::nullopt;
				}
			}
			if (next_required == required.size()) {
				return columns;
			}
			return std::nullopt;
		}

		std::string_view Cell(const Cells& cells, const Columns& columns, Column column) {
			const auto index = columns[column];
			return index < cells.size() ? cells[index] : std::string_view{};
		}

		template<typename Integer>
		bool ReadInteger(std::string_view text, Integer& value, int base = 10) {
			if (text.empty()) {
				return false;
			}
			const auto end = text.data() + text.size();
			const auto parsed = std::from_chars(text.data(), end, value, base);
			return parsed.ec == std::errc{} && parsed.ptr == end;
		}

		// ≪ Condition Serialization ≫

		char CodeFor(std::string_view name, std::initializer_list<std::pair<std::string_view, char>> codes) {
			for (const auto& code : codes) {
				if (code.first == name) {
					return code.second;
				}
			}
			return '\0';
		}

		bool AppendOperand(std::string& rule, std::string_view type, std::string_view size, std::string_view value) {
			const auto type_key = Key(type);
			const bool hex_prefix = value.substr(0, 2) == "0x" || value.substr(0, 2) == "0X";
			if (hex_prefix) {
				value.remove_prefix(2);
			}
			if (type_key == "value") {
				if (!size.empty()) {
					return false;
				}
				std::uint32_t unsigned_value = 0;
				std::int32_t signed_value = 0;
				if (!ReadInteger(value, unsigned_value, hex_prefix ? 16 : 10) &&
					(hex_prefix || !ReadInteger(value, signed_value))) {
					return false;
				}
				if (hex_prefix) {
					rule += 'h';
				}
				rule += value;
				return true;
			}
			if (type_key == "recall" && size.empty() && value.empty() && !hex_prefix) {
				rule += "{recall}";
				return true;
			}
			const auto type_code = CodeFor(type_key, {
				{"mem", ' '}, {"memory", ' '}, {"delta", 'd'}, {"prior", 'p'},
				{"bcd", 'b'}, {"invert", '~'}
			});
			const auto size_code = CodeFor(Key(size), {
				{"8bit", 'H'}, {"16bit", ' '}, {"24bit", 'W'}, {"32bit", 'X'},
				{"16bitbe", 'I'}, {"24bitbe", 'J'}, {"32bitbe", 'G'},
				{"lower4", 'L'}, {"upper4", 'U'}, {"low4", 'L'}, {"high4", 'U'}, {"bitcount", 'K'},
				{"bit0", 'M'}, {"bit1", 'N'}, {"bit2", 'O'}, {"bit3", 'P'},
				{"bit4", 'Q'}, {"bit5", 'R'}, {"bit6", 'S'}, {"bit7", 'T'}
			});
			std::uint32_t address = 0;
			if (!type_code || !size_code || !ReadInteger(value, address, 16)) {
				return false;
			}
			if (type_code != ' ') {
				rule += type_code;
			}
			rule += "0x";
			rule += size_code;
			rule += value;
			return true;
		}

		const char* ReadCondition(const Cells& row, const Columns& columns, std::string& rule) {
			const auto flag = Key(Cell(row, columns, Flag));
			char flag_code = '\0';
			if (!flag.empty() && flag != "standard") {
				flag_code = CodeFor(flag, {
					{"pauseif", 'P'}, {"resetif", 'R'}, {"resetnextif", 'Z'},
					{"addsource", 'A'}, {"subsource", 'B'}, {"addhits", 'C'}, {"subhits", 'D'},
					{"andnext", 'N'}, {"ornext", 'O'}, {"measured", 'M'}, {"measured%", 'G'},
					{"measuredif", 'Q'}, {"addaddress", 'I'}, {"trigger", 'T'}, {"remember", 'K'}
				});
				if (!flag_code) {
					return "unknown flag";
				}
				rule += flag_code;
				rule += ':';
			}
			if (!AppendOperand(rule, Cell(row, columns, LeftType), Cell(row, columns, LeftSize), Cell(row, columns, LeftValue))) {
				return "invalid left operand";
			}

			const auto op = Cell(row, columns, Operator);
			const auto right_type = Cell(row, columns, RightType);
			const auto right_size = Cell(row, columns, RightSize);
			const auto right_value = Cell(row, columns, RightValue);
			const auto hits = Cell(row, columns, Hits);
			const bool modifies = flag_code == 'A' || flag_code == 'B' || flag_code == 'I' || flag_code == 'K';
			if (op.empty()) {
				if (modifies && right_type.empty() && right_size.empty() && right_value.empty() && (hits.empty() || hits == "0")) {
					return nullptr;
				}
				return "missing operator";
			}
			constexpr std::array<std::string_view, 7> comparisons = {"=", "==", "!=", "<", "<=", ">", ">="};
			if (modifies ? (op.size() != 1 || std::string_view("+-*/%&^").find(op) == std::string_view::npos)
					: (std::find(comparisons.begin(), comparisons.end(), op) == comparisons.end())) {
				return "invalid operator for flag";
			}
			rule += op;
			if (!AppendOperand(rule, right_type, right_size, right_value)) {
				return "invalid right operand";
			}
			std::uint32_t hit_count = 0;
			if (!hits.empty() && (!ReadInteger(hits, hit_count) || (modifies && hit_count != 0))) {
				return "invalid hit target";
			}
			if (hit_count != 0) {
				rule += '.';
				rule += std::to_string(hit_count);
				rule += '.';
			}
			return nullptr;
		}

		// ≪ Achievement Groups ≫

		struct TableAchievement {
			AchievementDefinition achievement;
			std::optional<int> points;
			std::map<int, std::string> groups;
			int line_number = 0;
			bool invalid = false;
		};

		bool SetText(std::string& text, std::string_view cell) {
			if (cell.empty() || text == cell) {
				return true;
			}
			if (!text.empty()) {
				return false;
			}
			text = cell;
			return true;
		}

		const char* ReadTableRow(TableAchievement& entry, const Cells& row, const Columns& columns, int group) {
			for (std::size_t i = 0; i < row.size(); ++i) {
				if (!row[i].empty() && std::find(columns.begin(), columns.end(), i) == columns.end()) {
					return "unexpected extra column";
				}
			}

			if (!SetText(entry.achievement.name, Cell(row, columns, Title)) ||
				!SetText(entry.achievement.description, Cell(row, columns, Description))) {
				return "conflicting title or description";
			}
			const auto points_text = Cell(row, columns, Points);
			if (!points_text.empty()) {
				int points = 0;
				if (!ReadInteger(points_text, points) || points < 0) {
					return "points must be a non-negative integer";
				}
				if (entry.points && *entry.points != points) {
					return "conflicting points";
				}
				entry.points = points;
			}

			constexpr std::array<Column, 9> condition_columns = {
				Flag, LeftType, LeftSize, LeftValue, Operator, RightType, RightSize, RightValue, Hits
			};
			if (std::all_of(condition_columns.begin(), condition_columns.end(), [&](Column column) {
				return Cell(row, columns, column).empty();
			})) {
				return nullptr;
			}

			std::string condition;
			if (const auto* error = ReadCondition(row, columns, condition)) {
				return error;
			}
			auto& rule = entry.groups[group];
			if (!rule.empty()) {
				rule += '_';
			}
			rule += condition;
			return nullptr;
		}

		class ConditionTable {
		public:
			explicit ConditionTable(const Columns& columns) : columns(columns) {}

			void AddRow(const Cells& row, int line_number) {
				const auto id_text = Cell(row, columns, Id);
				if (Key(id_text) == "close" && std::count_if(row.begin(), row.end(),
					[](std::string_view cell) { return !cell.empty(); }) == 1) {
					return;
				}

				const auto dot = id_text.find('.');
				int id = 0;
				if (!ReadInteger(id_text.substr(0, dot), id) || id <= 0) {
					Output::Warning("{}:{}: expected an achievement ID or ID.Alt", filename, line_number);
					return;
				}
				const auto position = positions.emplace(id, entries.size());
				if (position.second) {
					entries.emplace_back();
					entries.back().achievement.id = id;
					entries.back().line_number = line_number;
				}

				auto& entry = entries[position.first->second];
				int group = 0;
				const char* error = nullptr;
				if (dot != std::string_view::npos && (!ReadInteger(id_text.substr(dot + 1), group) || group <= 0)) {
					error = "Alt group number must be a positive integer";
				} else {
					error = ReadTableRow(entry, row, columns, group);
				}
				if (error) {
					entry.invalid = true;
					Output::Warning("{}:{}: invalid row for achievement {} ({})", filename, line_number, id, error);
				}
			}

			void Activate(rc_runtime_t& runtime, std::vector<AchievementDefinition>& achievements) {
				for (auto& entry : entries) {
					if (entry.invalid || entry.groups.empty()) {
						continue;
					}
					auto& achievement = entry.achievement;
					if (achievement.name.empty()) {
						achievement.name = "Achievement " + std::to_string(achievement.id);
					}
					achievement.points = entry.points.value_or(0);
					std::string rule;
					for (const auto& group : entry.groups) {
						if (group.first != 0) {
							rule += 'S';
						}
						rule += group.second;
					}
					RegisterAchievement(runtime, achievements, std::move(achievement), rule, entry.line_number);
				}
			}

		private:
			Columns columns;
			std::vector<TableAchievement> entries;
			std::unordered_map<int, std::size_t> positions;
		};

		// ≪ Legacy Rules ≫

		void ReadLegacyRow(const std::string& line, int line_number, rc_runtime_t& runtime,
			std::vector<AchievementDefinition>& achievements) {
			if (line == "id\ttitle\tdescription\trule\tpoints" ||
				line == "id\ttitle\tdescription\trule" || line == "id\ttitulo\tdescricao\tregra") {
				return;
			}
			std::istringstream row(line);
			AchievementDefinition achievement;
			std::string id_text;
			std::string condition;
			if (!std::getline(row, id_text, '\t') ||
				!std::getline(row, achievement.name, '\t') || achievement.name.empty() ||
				!std::getline(row, achievement.description, '\t') ||
				!std::getline(row, condition, '\t') || condition.empty() || condition.find('\0') != std::string::npos) {
				Output::Warning("{}:{}: expected id, title, description, rule and optional points", filename, line_number);
				return;
			}

			if (!ReadInteger(id_text, achievement.id) || achievement.id <= 0) {
				Output::Warning("{}:{}: achievement ID must be a positive integer", filename, line_number);
				return;
			}

			std::string points_text;
			if (std::getline(row, points_text) && !points_text.empty() &&
				(!ReadInteger(points_text, achievement.points) || achievement.points < 0)) {
				Output::Warning("{}:{}: points must be a non-negative integer", filename, line_number);
				return;
			}

			const int id = achievement.id;
			if (std::any_of(achievements.begin(), achievements.end(),
				[id](const AchievementDefinition& entry) { return entry.id == id; })) {
				Output::Warning("{}:{}: duplicate achievement ID {}", filename, line_number, id);
				return;
			}

			RegisterAchievement(runtime, achievements, std::move(achievement), condition, line_number);
		}
	}

	// ≪ TSV Loading ≫

	std::vector<AchievementDefinition> Load(rc_runtime_t& runtime) {
		auto input = FileFinder::Game().OpenFile(Directory, Filename);
		if (!input) {
			return {};
		}

		std::vector<AchievementDefinition> achievements;
		std::optional<ConditionTable> table;
		bool first_row = true;
		std::string line;
		int line_number = 0;
		while (std::getline(input, line)) {
			++line_number;
			if (line_number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				line.erase(0, 3);
			}
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			const auto content = Trim(line);
			if (content.empty() || content.front() == '#') {
				continue;
			}

			if (first_row) {
				first_row = false;
				if (const auto columns = ReadColumns(SplitRow(line))) {
					table.emplace(*columns);
					continue;
				}
			}
			if (table) {
				table->AddRow(SplitRow(line), line_number);
			} else {
				ReadLegacyRow(line, line_number, runtime, achievements);
			}
		}
		if (input.bad()) {
			Output::Warning("Could not finish reading {}", filename);
			return achievements;
		}
		if (table) {
			table->Activate(runtime, achievements);
		}
		Output::Debug("{}: loaded {} test achievements", filename, achievements.size());
		return achievements;
	}
}
