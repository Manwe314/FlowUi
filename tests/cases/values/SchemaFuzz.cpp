#include "Schema.hpp"

#include <cstdlib>

/** Exercise arbitrary schema bytes independently of the desktop and live services. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* bytes, std::size_t length) noexcept {
	if (length <= 8192 &&
		!FlowUi::test::values::schemaRoundTrip({reinterpret_cast<const char*>(bytes), length}))
		std::abort();
	return 0;
}
