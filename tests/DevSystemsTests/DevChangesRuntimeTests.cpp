#include "../TestHarness.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Core/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/managers/ThemeManager.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "devSystems/devTooling/bake/DevBakePipeline.hpp"
#include "devSystems/devTooling/bake/DevChangesRuntime.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <span>

using namespace FlowUi;
using namespace FlowUi::devSystems::tooling;

namespace changes_runtime_test {
struct Theme {
	ActionCall action{};
	TextureRef texture = TextureRef::fromStable(ResourceDomain::Icon, "owned.fixture");
	float radius = 4;
};
FLOWUI_DEV_SCHEMA(Theme, FLOWUI_DEV_FIELD(Theme, action), FLOWUI_DEV_FIELD(Theme, texture),
				  FLOWUI_DEV_FIELD(Theme, radius))
struct TexturePair {
	TextureRef first{}, second{};
};
FLOWUI_DEV_SCHEMA(TexturePair, FLOWUI_DEV_FIELD(TexturePair, first),
				  FLOWUI_DEV_FIELD(TexturePair, second))

struct Fixture {
	detail::storage::ActiveStorageSystem storage;
	detail::storage::StorageBinding storageBinding;
	devSystems::tooling::DevSchemaRegistry registry{};
	DevOverrideEngine engine{registry};
	ThemeManager themes{};
	devSystems::tooling::DevSchemaView schema{};
	std::uint64_t transaction = 0;

	explicit Fixture(test::HeadlessVulkanFixture& context) : storage(context.resourceOps()) {
		context.configureStorage(storage);
		storage.initialize({});
		storageBinding.bind(storage);
		themes.init(storageBinding);
		assert(themes.registerTheme<Theme>("dark", Theme{}));
		assert(themes.registerTheme<Theme>("light", Theme{.radius = 8}, false));
		registry.ensureTheme<Theme>();
		registry.ensureStruct<TexturePair>();
		assert(registry.publishPendingAtSafePoint());
		schema = registry.view();
	}
	[[nodiscard]] DevChangesReviewRow row(std::string_view name, std::string value_json,
										  std::string variant = "dark") const {
		const auto* registered = schema->findTheme(detail::typeHash<Theme>());
		assert(registered);
		const auto fields = schema->fieldsOf(registered->themeType);
		const auto found = std::ranges::find_if(
			fields, [&](const auto& field) { return schema->string(field.name) == name; });
		assert(found != fields.end());
		DevBakeEntry entry;
		entry.targetKind = DevBakeTargetKind::Theme;
		entry.themeType = detail::typeHash<Theme>();
		entry.themeVariant = std::move(variant);
		entry.fieldId = found->id;
		entry.fieldPath = name;
		entry.valueType = schema->type(found->valueType)->id;
		entry.valueJson = std::move(value_json);
		DevChangesReviewRow result;
		result.domain = DevChangesDomain::Themes;
		result.disk_entry = entry;
		result.has_disk = true;
		return result;
	}
	[[nodiscard]] DevChangesRuntimeEdit prepare(const DevChangesReviewRow& row,
												DevChangesRuntimeAction action) const noexcept {
		return prepare_changes_runtime_edit(*schema, engine, themes, row, InvalidWindowId, action);
	}
	void commit(std::vector<DevOverrideCommand> commands) {
		assert(engine.submit({.transaction = ++transaction, .commands = std::move(commands)}));
		engine.commitAtSafePoint(themes);
		assert(!engine.commandResults().empty());
		if (!engine.commandResults().front().applied)
			std::cerr << "Rejected transaction " << transaction << ": status "
					  << static_cast<unsigned>(engine.commandResults().front().status) << '\n';
		assert(engine.commandResults().front().applied);
	}
	void reject(DevOverrideCommand command, DevCommandStatus status) {
		assert(engine.submit({.transaction = ++transaction, .commands = {std::move(command)}}));
		engine.commitAtSafePoint(themes);
		if (engine.commandResults().empty() || engine.commandResults().front().applied)
			std::cerr << "Unexpected acceptance of transaction " << transaction << " kind "
					  << static_cast<unsigned>(command.kind) << " expected status "
					  << static_cast<unsigned>(status) << '\n';
		assert(!engine.commandResults().empty() && !engine.commandResults().front().applied);
		assert(engine.commandResults().front().status == status);
	}
};

void verifyNumericThemeTargets(Fixture& fixture) {
	const auto raw = ResourceKey::fromValue(ResourceKey{"raw-theme-without-spelling"}.value,
											ResourceKeyFormatVersion)
						 .withDomain(ResourceDomain::Theme);
	assert(fixture.themes.registerTheme<Theme>(raw, Theme{.radius = 2}, false));
	const auto row = fixture.row("radius", "12");
	DevOverrideCommand command;
	command.kind = DevOverrideCommandKind::SetThemeField;
	command.theme = {.themeType = detail::typeHash<Theme>(), .variantKey = raw};
	command.field = {detail::typeHash<Theme>(), row.disk_entry->fieldId};
	assert(fixture.engine.copyValue(12.0f, command.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.commit({command});
	assert(test::requireValue(fixture.themes.getTheme<Theme>(raw)).get().radius == 12);
	const auto& snapshot = fixture.engine.themeSnapshot();
	const auto captured = std::ranges::find_if(
		snapshot.themes, [&](const auto& theme) { return theme.variantKey.value == raw.value; });
	assert(captured != snapshot.themes.end() && captured->variantSize == 0);
	assert(std::ranges::any_of(
		std::span(snapshot.fields).subspan(captured->firstField, captured->fieldCount),
		[](const auto& field) { return field.overridden; }));
	command.kind = DevOverrideCommandKind::ClearThemeField;
	fixture.commit({command});
	assert(test::requireValue(fixture.themes.getTheme<Theme>(raw)).get().radius == 2);
	command.kind = DevOverrideCommandKind::SetThemeField;
	command.theme = {.themeType = detail::typeHash<Theme>(), .variant = "*"};
	assert(fixture.engine.copyValue(20.0f, command.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.commit({command});
	assert(test::requireValue(fixture.themes.getTheme<Theme>(raw)).get().radius == 20);
	assert(test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 20);
	command.kind = DevOverrideCommandKind::ClearThemeField;
	fixture.commit({command});
	assert(test::requireValue(fixture.themes.getTheme<Theme>(raw)).get().radius == 2);
	assert(test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 4);
	command.kind = DevOverrideCommandKind::SetThemeField;
	command.theme = {.themeType = detail::typeHash<Theme>(),
					 .variantKey = raw.withDomain(ResourceDomain::Icon)};
	fixture.reject(command, DevCommandStatus::InvalidTarget);
}

void verify_theme_decisions(Fixture& fixture) {
	const auto row = fixture.row("radius", "9");
	auto incompatible_saved = row;
	incompatible_saved.proposed_entry = incompatible_saved.disk_entry;
	incompatible_saved.disk_entry->valueType = 0;
	assert(!fixture.prepare(incompatible_saved, DevChangesRuntimeAction::ApplySaved).available);
	auto edit = fixture.prepare(row, DevChangesRuntimeAction::ApplySaved);
	assert(edit.available && edit.forward.front().preserve_baked_assignment);
	fixture.commit(edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 9);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("light")).get().radius == 8);
	edit = fixture.prepare(row, DevChangesRuntimeAction::DiscardLive);
	assert(edit.available && edit.forward.front().kind == DevOverrideCommandKind::ClearThemeField);
	fixture.commit(edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 4);
	assert(fixture.engine.themeBakeRecords().empty());
	assert(fixture.engine.themeBakeTombstones().empty());
	fixture.commit(edit.inverse);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 9);
	edit = fixture.prepare(row, DevChangesRuntimeAction::ResetAuthored);
	assert(edit.available);
	fixture.commit(edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 4);
	fixture.commit(edit.inverse);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 9);
	fixture.commit(fixture.prepare(row, DevChangesRuntimeAction::DiscardLive).forward);
	const auto broad = fixture.row("radius", "12", "*");
	edit = fixture.prepare(broad, DevChangesRuntimeAction::ApplySaved);
	assert(edit.available);
	fixture.commit(edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 12);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("light")).get().radius == 12);
	assert(!fixture.prepare(broad, DevChangesRuntimeAction::ResetAuthored).available);
	edit = fixture.prepare(broad, DevChangesRuntimeAction::DiscardLive);
	assert(edit.available);
	fixture.commit(edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 4);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("light")).get().radius == 8);
	assert(fixture.engine.themeBakeTombstones().empty());
	fixture.commit(edit.inverse);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 12);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("light")).get().radius == 12);
}

void verify_stable_actions_and_resource_diagnostics(Fixture& fixture) {
	for (const auto kind : {ActionCallKind::App, ActionCallKind::Ui}) {
		const auto row =
			fixture.row("action", "{\"id\":18446744073709551615,\"resourceKeyFormat\":1,\"kind\":" +
									  std::to_string(static_cast<unsigned>(kind)) + "}");
		const auto edit = fixture.prepare(row, DevChangesRuntimeAction::ApplySaved);
		assert(edit.available);
		fixture.commit(edit.forward);
		const auto reference = ::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().action.stableReference();
		assert(reference.kind == kind && reference.id == UINT64_MAX);
		fixture.commit(edit.inverse);
	}
	const auto clear =
		fixture.prepare(fixture.row("action", "{\"kind\":0,\"id\":0,\"resourceKeyFormat\":1}"),
									   DevChangesRuntimeAction::ApplySaved);
	assert(clear.available);
	fixture.commit(clear.forward);
	assert(!::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().action);
	for (const auto malformed :
		 {"{\"resourceKeyFormat\":1,\"kind\":3,\"id\":1}",
		  "{\"resourceKeyFormat\":1,\"kind\":1,\"id\":0}",
		  "{\"resourceKeyFormat\":1,\"kind\":1,\"id\":18446744073709551616}",
		  "{\"resourceKeyFormat\":1,\"kind\":1,\"id\":1,\"id\":2}",
		  "{\"resourceKeyFormat\":1,\"kind\":1,\"id\":1.5}", "{\"resourceKeyFormat\":1,\"kind\":1}",
		  "{\"kind\":1,\"id\":1}", "{\"resourceKeyFormat\":0,\"kind\":1,\"id\":1}"})
		assert(
			!fixture.prepare(fixture.row("action", malformed), DevChangesRuntimeAction::ApplySaved)
				 .available);
	const auto incomplete_texture =
		fixture.prepare(fixture.row("texture", "{\"domain\":2,\"key\":\"saved.key\"}"),
						DevChangesRuntimeAction::ApplySaved);
	assert(!incomplete_texture.available &&
		   incomplete_texture.error.find("must contain domain, key, fitMode and tintEnabled") !=
			   std::string::npos);
	const std::string texture_json =
		"{\"domain\":" + std::to_string(static_cast<unsigned>(ResourceDomain::Icon)) +
		",\"key\":\"saved.owned.\\\"key\",\"fitMode\":2,\"tintEnabled\":true}";
	auto texture_row = fixture.row("texture", texture_json);
	auto texture_edit = fixture.prepare(texture_row, DevChangesRuntimeAction::ApplySaved);
	assert(texture_edit.available);
	auto copied_edit = texture_edit;
	texture_edit = {};
	fixture.commit(copied_edit.forward);
	const auto applied_texture = ::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().texture;
	assert(applied_texture.sourceKey.debugName == "saved.owned.\"key" &&
		   applied_texture.fitMode == TextureFitMode::Cover && applied_texture.tintEnabled);
	fixture.commit(copied_edit.inverse);
	fixture.commit(copied_edit.forward);
	for (const auto malformed :
		 {"{\"domain\":0,\"key\":\"x\",\"fitMode\":2,\"tintEnabled\":true}",
		  "{\"domain\":02,\"key\":\"x\",\"fitMode\":2,\"tintEnabled\":true}",
		  "{\"domain\":2,\"key\":\"x\",\"fitMode\":02,\"tintEnabled\":true}",
		  "{\"domain\":2,\"key\":\"x\",\"fitMode\":00,\"tintEnabled\":true}",
		  "{\"domain\":2.0,\"key\":\"x\",\"fitMode\":2,\"tintEnabled\":true}",
		  "{\"domain\":2,\"key\":\"x\",\"fitMode\":2.0,\"tintEnabled\":true}",
		  "{\"domain\":2,\"key\":\"x\",\"fitMode\":4,\"tintEnabled\":true}",
		  "{\"domain\":2,\"key\":\"x\",\"fitMode\":2}",
		  "{\"domain\":2,\"key\":\"x\",\"tintEnabled\":true}"})
		assert(
			!fixture.prepare(fixture.row("texture", malformed), DevChangesRuntimeAction::ApplySaved)
				 .available);
	for (const std::string_view obsolete_sampling :
		 {"0", "1", "-1", "1.5", "true", "\"1\"", "null", "18446744073709551616"}) {
		std::string malformed_json = texture_json;
		malformed_json.insert(malformed_json.size() - 1u,
							  ",\"samplingMode\":" + std::string(obsolete_sampling));
		assert(!fixture
					.prepare(fixture.row("texture", malformed_json),
							 DevChangesRuntimeAction::ApplySaved)
					.available);
	}
	std::string duplicate_property = texture_json;
	duplicate_property.insert(duplicate_property.size() - 1u, ",\"fitMode\":1");
	assert(!fixture
				.prepare(fixture.row("texture", duplicate_property),
						 DevChangesRuntimeAction::ApplySaved)
				.available);
	DevOverrideCommand retained_texture;
	retained_texture.kind = DevOverrideCommandKind::SetThemeField;
	retained_texture.theme = {.themeType = detail::typeHash<Theme>(), .variant = "dark"};
	retained_texture.field = {detail::typeHash<Theme>(), texture_row.disk_entry->fieldId};
	const auto stable_texture = TextureRef::fromStable(ResourceDomain::Icon, "live.fixture");
	assert(fixture.engine.copyValue(stable_texture, retained_texture.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.commit({retained_texture});
	texture_row.proposed_entry = texture_row.disk_entry;
	texture_row.has_proposal = true;
	const auto retained_edit = fixture.prepare(texture_row, DevChangesRuntimeAction::ApplyProposal);
	assert(retained_edit.available);
	fixture.commit(retained_edit.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark"))
			   .get()
			   .texture.sourceKey.debugName == "live.fixture");
	auto invalid_texture = stable_texture;
	invalid_texture.fitMode = static_cast<TextureFitMode>(99);
	assert(fixture.engine.copyValue(invalid_texture, retained_texture.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.reject(retained_texture, DevCommandStatus::ConstraintRejected);
	const auto* texture_type = fixture.schema->findType(detail::typeHash<TextureRef>());
	assert(texture_type);
	const auto texture_fields = fixture.schema->fieldsOf(devSystems::tooling::DevTypeIndex{
		static_cast<std::uint32_t>(texture_type - fixture.schema->types.data())});
	assert(std::ranges::none_of(texture_fields, [&](const auto& field) {
		return fixture.schema->string(field.name) == "samplingMode";
	}));
	const auto handle = std::ranges::find_if(texture_fields, [&](const auto& field) {
		return fixture.schema->string(field.name) == "handle";
	});
	assert(handle != texture_fields.end());
	retained_texture.field.nestedPath = {texture_row.disk_entry->fieldId};
	retained_texture.field.field = handle->id;
	assert(fixture.engine.copyValue(TextureHandle{}, retained_texture.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.reject(retained_texture, DevCommandStatus::FieldReadOnly);
	ActionManager actions;
	bool bound_target = false;
	constexpr auto toggle =
		UiAction("changes.runtime.bound.toggle", [](bool& target) { target = !target; });
	const ActionCall bound_action{
		::FlowUi::test::requireValue(actions.uiActions().make(toggle, bound_target))};
	assert(bound_action && bound_action.stableReference().kind == ActionCallKind::None);
	DevOverrideCommand unstable_action;
	unstable_action.kind = DevOverrideCommandKind::SetThemeField;
	unstable_action.theme = {.themeType = detail::typeHash<Theme>(), .variant = "dark"};
	unstable_action.field = {detail::typeHash<Theme>(),
							 fixture.row("action", "").disk_entry->fieldId};
	assert(fixture.engine.copyValue(bound_action, unstable_action.value) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	fixture.reject(unstable_action, DevCommandStatus::ConstraintRejected);
}

void verify_owned_resource_copies(Fixture& fixture) {
	DevOwnedValue original;
	{
		const std::string first_key = "a short key";
		const std::string second_key(200, 'z');
		TexturePair pair{
			TextureRef::fromStable(ResourceDomain::Image, ResourceKey::fromName(first_key)),
			TextureRef::fromStable(ResourceDomain::Icon, ResourceKey::fromName(second_key))};
		assert(fixture.engine.copyValue(pair, original) ==
			   devSystems::tooling::DevValueOperationStatus::Success);
	}
	auto copied = original;
	DevOwnedValue moved = std::move(original);
	original.reset();
	DevOwnedValue captured;
	const auto* type = fixture.schema->findType(detail::typeHash<TexturePair>());
	assert(type);
	assert(DevOwnedValue::copyFrom(*fixture.schema,
								   devSystems::tooling::DevTypeIndex{static_cast<std::uint32_t>(
									   type - fixture.schema->types.data())},
								   moved.data(), captured) ==
		   devSystems::tooling::DevValueOperationStatus::Success);
	moved.reset();
	for (const auto* value : {&copied, &captured}) {
		const auto& pair = *static_cast<const TexturePair*>(value->data());
		assert(pair.first.sourceKey.debugName == "a short key");
		assert(pair.second.sourceKey.debugName == std::string(200, 'z'));
	}
	auto modified = captured;
	auto& modified_pair = *static_cast<TexturePair*>(modified.data());
	modified_pair.first = {};
	modified_pair.second.sourceKey = "a replacement key from a typed editor";
	auto copied_modified = modified;
	modified.reset();
	const auto& copied_pair = *static_cast<const TexturePair*>(copied_modified.data());
	assert(!copied_pair.first.sourceKey);
	assert(copied_pair.second.sourceKey.debugName == "a replacement key from a typed editor");
	std::string_view outside;
	assert(!captured.retain_text_reference(outside, "outside object"));
}

void verify_resource_baseline_lifetimes(Fixture& fixture) {
	fixture.commit(
		fixture.prepare(fixture.row("texture", ""), DevChangesRuntimeAction::DiscardLive).forward);
	const auto texture_json = [](std::string_view key) {
		return "{\"domain\":" + std::to_string(static_cast<unsigned>(ResourceDomain::Icon)) +
			   ",\"key\":\"" + std::string(key) + "\",\"fitMode\":1,\"tintEnabled\":false}";
	};
	const std::string broad_key = "broad.saved.resource.key.with.owned.heap.storage";
	const auto broad = fixture.row("texture", texture_json(broad_key), "*");
	fixture.commit(fixture.prepare(broad, DevChangesRuntimeAction::ApplySaved).forward);
	assert(fixture.themes.clone_dev_variant(detail::typeHash<Theme>(), "dark", "cloned-resource"));
	const auto named =
		fixture.row("texture", texture_json("named.saved.resource.key.with.owned.heap.storage"));
	fixture.commit(fixture.prepare(named, DevChangesRuntimeAction::ApplySaved).forward);
	fixture.commit(fixture.prepare(broad, DevChangesRuntimeAction::DiscardLive).forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("cloned-resource"))
			   .get()
			   .texture.sourceKey.debugName == broad_key);
	auto undo_named = fixture.prepare(named, DevChangesRuntimeAction::DiscardLive);
	fixture.commit(undo_named.forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark"))
			   .get()
			   .texture.sourceKey.debugName == "owned.fixture");
	fixture.commit(undo_named.inverse);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark"))
			   .get()
			   .texture.sourceKey.debugName ==
		   "named.saved.resource.key.with.owned.heap.storage");
	undo_named = {};
	fixture.commit(fixture.prepare(named, DevChangesRuntimeAction::DiscardLive).forward);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark"))
			   .get()
			   .texture.sourceKey.debugName == "owned.fixture");
}

void verifyNumericTextureNamingDoesNotIntern(Fixture& fixture) {
	const auto statistics = fixture.storage.stats();
	std::uint64_t liveCpuBytes = 0;
	for (const auto& memory : statistics.cpu)
		liveCpuBytes += memory.liveBytes;
	const auto tightBudget = liveCpuBytes + 8;
	fixture.storage.setBudget(tightBudget, statistics.gpuSoftBudgetBytes);
	// Logical naming and development spelling ownership are independent of storage string
	// admission.
	const std::string requestedName(static_cast<std::size_t>(tightBudget + 1), 'r');
	const auto requested = ResourceKey::fromName(requestedName);
	const auto row = fixture.row(
		"texture", "{\"domain\":" + std::to_string(static_cast<unsigned>(ResourceDomain::Icon)) +
					   ",\"key\":\"" + requestedName + "\",\"fitMode\":1,\"tintEnabled\":false}");
	const auto draft = fixture.prepare(row, DevChangesRuntimeAction::ApplySaved);
	assert(draft.available);
	const auto stringPoolBefore =
		fixture.storage.stats()
			.cpu[static_cast<std::size_t>(detail::storage::MemoryClass::StringPool)]
			.cumulativeAllocationCount;
	for (const auto kind :
		 {DevOverrideCommandKind::SetThemeField, DevOverrideCommandKind::BeginBatchDrag,
		  DevOverrideCommandKind::UpdateBatchDrag, DevOverrideCommandKind::EndBatchDrag}) {
		auto command = draft.forward.front();
		command.kind = kind;
		fixture.commit({std::move(command)});
		assert(fixture.engine.commandResults().front().transaction == fixture.transaction);
		assert(test::requireValue(fixture.themes.getTheme<Theme>("dark"))
				   .get()
				   .texture.sourceKey.value == requested.value);
	}
	const auto textureTransaction = ++fixture.transaction;
	assert(fixture.engine.submit({.transaction = textureTransaction, .commands = draft.forward}));
	const auto radiusTransaction = ++fixture.transaction;
	const auto valid =
		fixture.prepare(fixture.row("radius", "7"), DevChangesRuntimeAction::ApplySaved);
	assert(valid.available);
	assert(fixture.engine.submit({.transaction = radiusTransaction, .commands = valid.forward}));
	fixture.engine.commitAtSafePoint(fixture.themes);
	assert(fixture.engine.commandResults().size() == 2);
	assert(fixture.engine.commandResults()[0].transaction == textureTransaction &&
		   fixture.engine.commandResults()[0].applied);
	assert(fixture.engine.commandResults()[1].transaction == radiusTransaction &&
		   fixture.engine.commandResults()[1].applied);
	assert(test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 7);
	assert(fixture.storage.stats()
			   .cpu[static_cast<std::size_t>(detail::storage::MemoryClass::StringPool)]
			   .cumulativeAllocationCount == stringPoolBefore);
	fixture.storage.setBudget(statistics.cpuSoftBudgetBytes, statistics.gpuSoftBudgetBytes);
}

std::size_t assignmentAttemptCount = 0;
bool rejectEveryAssignment = false;
struct AssignmentFailure {};

void verify_partial_payload_assignment(Fixture& fixture) {
	const auto* theme = fixture.schema->findTheme(detail::typeHash<Theme>());
	assert(theme);
	const auto fields = fixture.schema->fieldsOf(theme->themeType);
	const auto radius = std::ranges::find_if(fields, [&](const auto& field) {
		return fixture.schema->string(field.name) == "radius";
	});
	assert(radius != fields.end());
	auto& mutableSchema = const_cast<DevSchemaGeneration&>(*fixture.schema);
	const auto* originalOperations = mutableSchema.fieldOperations[radius->operations];
	auto failingOperations = *originalOperations;
	failingOperations.assignMemberFromCopy = [](void* owner, const void* source) noexcept {
		++assignmentAttemptCount;
		try {
			const float replacement = *static_cast<const float*>(source);
			static_cast<Theme*>(owner)->radius = replacement;
			if (rejectEveryAssignment || replacement == 11)
				throw AssignmentFailure{};
			return DevValueOperationStatus::Success;
		} catch (...) {
			return DevValueOperationStatus::Failed;
		}
	};
	mutableSchema.fieldOperations[radius->operations] = &failingOperations;
	const auto first = fixture.prepare(fixture.row("radius", "9"), DevChangesRuntimeAction::ApplySaved);
	const auto second = fixture.prepare(fixture.row("radius", "11"), DevChangesRuntimeAction::ApplySaved);
	assert(first.available && second.available);
	std::vector<DevOverrideCommand> commands = first.forward;
	commands.insert(commands.end(), second.forward.begin(), second.forward.end());
	assert(fixture.engine.submit({.transaction = ++fixture.transaction, .commands = std::move(commands)}));
	fixture.engine.commitAtSafePoint(fixture.themes);
	const auto result = fixture.engine.commandResults().front();
	assert(!result.applied && result.status == DevCommandStatus::ValueCopyFailed);
	assert(result.command == 1 && result.completedCommandCount == 1 && result.attemptedCommandCount == 2);
	assert(result.mayHavePartialEffects);
	assert(::FlowUi::test::requireValue(fixture.themes.getTheme<Theme>("dark")).get().radius == 11);
	const auto attemptsAfterFailure = assignmentAttemptCount;
	fixture.engine.commitAtSafePoint(fixture.themes);
	assert(assignmentAttemptCount == attemptsAfterFailure);
	assert(std::ranges::any_of(fixture.engine.themeBakeRecords(), [](const auto& record) {
		return record.assignmentFailed;
	}));
	DevBakePipeline pipeline(fixture.registry, fixture.engine);
	const auto status = pipeline.queryStatus();
	assert(std::ranges::any_of(status.bakeDiagnostics, [](const auto& diagnostic) {
		return diagnostic.code == DevBakeDiagnosticCode::AssignmentFailed;
	}));

	// An explicit replacement acknowledges the uncertainty and permits another attempt.
	fixture.commit(fixture.prepare(fixture.row("radius", "13"), DevChangesRuntimeAction::ApplySaved).forward);
	rejectEveryAssignment = true;
	DevOverrideCommand clear = first.forward.front();
	clear.kind = DevOverrideCommandKind::ClearThemeField;
	clear.value.reset();
	assert(fixture.engine.submit({.transaction = ++fixture.transaction, .commands = {std::move(clear)}}));
	fixture.engine.commitAtSafePoint(fixture.themes);
	const auto clearResult = fixture.engine.commandResults().front();
	assert(!clearResult.applied && clearResult.completedCommandCount == 0 &&
		clearResult.attemptedCommandCount == 1 && clearResult.mayHavePartialEffects);
	assert(std::ranges::any_of(fixture.engine.themeBakeRecords(), [](const auto& record) {
		return record.assignmentFailed;
	}));
	rejectEveryAssignment = false;
	mutableSchema.fieldOperations[radius->operations] = originalOperations;
	fixture.commit(fixture.prepare(fixture.row("radius", "17"), DevChangesRuntimeAction::ApplySaved).forward);
}

} // namespace changes_runtime_test

int main() {
	try {
		test::HeadlessVulkanFixture context;
        {
			changes_runtime_test::Fixture numericFixture(context);
			changes_runtime_test::verifyNumericThemeTargets(numericFixture);
		}
		changes_runtime_test::Fixture fixture(context);
		changes_runtime_test::verify_theme_decisions(fixture);
		changes_runtime_test::verify_stable_actions_and_resource_diagnostics(fixture);
		changes_runtime_test::verify_owned_resource_copies(fixture);
		changes_runtime_test::verify_resource_baseline_lifetimes(fixture);
		changes_runtime_test::verifyNumericTextureNamingDoesNotIntern(fixture);
		changes_runtime_test::verify_partial_payload_assignment(fixture);
		std::cout << "Theme discard/reset/undo, stable action decoding, and resource ownership "
					 "diagnostics passed\n";
		return 0;
	} catch (const test::VulkanUnavailable& error) {
		std::cout << error.what() << '\n';
		return 77;
	}
}
