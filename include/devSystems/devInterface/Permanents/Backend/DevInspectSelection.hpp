#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"

namespace FlowUi {
class AppService;
}
namespace FlowUi::devSystems {
/* Change the shared application-window context and discard stale inspection targets. */
void set_inspect_window(AppService& app, DevInterfaceState& state, WindowId window) noexcept;
/* Repair a closed application target independently of the selected interface tab. */
void synchronize_inspect_window(AppService& app, DevInterfaceState& state, WindowId interface_window);
/* Apply a selector row selection and synchronize the committed overlay target. */
void apply_inspect_selection(AppService& app, DevInterfaceState& state, uint64_t node_kind,
							 uint64_t node_key, bool toggle) noexcept;
/* Consume controller selection revisions before building the interface panels. */
void synchronize_inspect_selection(AppService& app, DevInterfaceState& state);
} // namespace FlowUi::devSystems
#endif
