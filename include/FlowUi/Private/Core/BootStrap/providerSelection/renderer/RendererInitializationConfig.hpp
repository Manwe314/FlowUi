#pragma once
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
namespace FlowUi::detail::renderer {
/** Owned exact options for the whole-build selected provider, supplied before native acquisition.
 */
struct RendererInitializationConfig {
	typename ActiveRendererManifest::Options options{};
};
} // namespace FlowUi::detail::renderer
