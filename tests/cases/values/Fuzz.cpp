#include "ByteContracts.hpp"
#include <cstdlib>

/** Bounded, host-only corpus entry point. No user paths are opened. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* bytes, std::size_t length) noexcept {
	if (length <= FlowUi::test::values::byteLimit &&
		!FlowUi::test::values::verifyBytes({reinterpret_cast<const char*>(bytes), length}))
		std::abort();
	return 0;
}
