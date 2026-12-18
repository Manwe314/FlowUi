#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace verification::editor {

using RecordId = std::uint32_t;

/** Stable record identity survives filtering, sorting and scrolling. */
struct Record {
	std::string title;
	RecordId id;
};

enum class Operation : std::uint8_t {
	activate,
	navigate,
	select,
	sort,
	menu,
	dismiss,
	erase,
	edit,
	preview,
	close,
	cancel,
	save
};

struct Command {
	RecordId subject;
	Operation operation;
};

/** Consumer-owned document, view ordering and save policy. */
struct Model {
	std::vector<Record> records;
	std::vector<RecordId> order;
	std::vector<RecordId> deletes;
	std::string body;
	std::string query;
	std::filesystem::path document;
	RecordId selected = 0;
	RecordId menuOwner = 0;
	unsigned activations = 0;
	unsigned changes = 0;
	unsigned writes = 0;
	unsigned failedWrites = 0;
	unsigned offset = 0;
	float panelWidth = 440;
	int priority = 1;
	bool writing = false;
	bool previewRequested = false;
	bool closeRequested = false;
	bool confirming = false;
	bool rejectSave = false;

	/** The first two records exchange places after editing and sorting. */
	explicit Model(unsigned count) {
		records.reserve(count);
		order.reserve(count);
		deletes.reserve(count);
		for (unsigned index = 0; index < count; ++index) {
			const auto id = 42 + index;
			auto title = index == 0	  ? "Beta"
						 : index == 1 ? "Gamma"
									  : "zz record " + std::to_string(id);
			records.emplace_back(Record{std::move(title), id});
			order.emplace_back(id);
		}
	}

	/** IDs are allocated consecutively. Erasure retires the ID from the published ordering. */
	[[nodiscard]] Record& record(RecordId id) noexcept { return records[id - 42]; }

	/** Route a user operation by ID, never by the display index. */
	void apply(Command command) {
		const auto id = command.subject;
		switch (command.operation) {
		case Operation::activate:
			++activations;
			break;
		case Operation::navigate:
			writing = !writing;
			break;
		case Operation::select:
			selected = id;
			break;
		case Operation::sort:
			std::ranges::sort(order, [this](RecordId left, RecordId right) {
				return record(left).title < record(right).title;
			});
			offset = 0;
			break;
		case Operation::menu:
			menuOwner = id;
			break;
		case Operation::dismiss:
			menuOwner = 0;
			break;
		case Operation::erase:
			deletes.emplace_back(id);
			std::erase(order, id);
			if (selected == id)
				selected = 0;
			if (menuOwner == id)
				menuOwner = 0;
			break;
		case Operation::edit:
			++changes;
			break;
		case Operation::preview:
			previewRequested = true;
			break;
		case Operation::close:
			confirming = true;
			break;
		case Operation::cancel:
			confirming = false;
			break;
		case Operation::save:
			if (confirming && selected && persist()) {
				confirming = false;
				closeRequested = true;
			}
			break;
		}
	}

	/** Persist atomically. Failure leaves the previous document untouched. */
	[[nodiscard]] bool persist() {
		const auto candidate = document.string() + ".saving";
		std::error_code error;
		if (!rejectSave && !document.empty()) {
			std::ofstream stream(candidate, std::ios::binary);
			stream << record(selected).title;
			stream.close();
			if (stream) {
				std::filesystem::rename(candidate, document, error);
				if (!error) {
					++writes;
					return true;
				}
			}
			std::filesystem::remove(candidate, error);
		}
		++failedWrites;
		return false;
	}
};
} // namespace verification::editor
