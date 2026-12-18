#pragma once

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <string_view>

namespace FlowUi::test {
namespace evidence {
inline std::atomic<unsigned long long> checks{};
inline std::atomic<unsigned> failures{};

[[nodiscard]] inline const char* relativeFile(const char* path) noexcept {
    const std::string_view name(path);
    auto start = name.rfind("/tests/");
    if (start == name.npos)
        start = name.rfind("\\tests\\");
    return start == name.npos ? path : path + start + 1;
}
} // namespace evidence

/** Emit a stable checkpoint only after its observations have succeeded. */
inline void checkpoint(std::string_view name) noexcept {
    std::printf("[checkpoint] %.*s\n", static_cast<int>(name.size()), name.data());
    std::fflush(stdout);
}

/** Record a safe-point event before entering the next action. */
inline void event(std::string_view description) noexcept {
    std::printf("[event] %.*s\n", static_cast<int>(description.size()), description.data());
    std::fflush(stdout);
}

/** Record an independent check without throwing across a callback. */
[[nodiscard]] inline bool expect(bool passed, std::string_view id,
                                  std::source_location location = std::source_location::current()) noexcept {
    evidence::checks.fetch_add(1, std::memory_order_relaxed);
    if (!passed) {
        ++evidence::failures;
        std::fprintf(stderr, "[failure] %s:%u %.*s\n", evidence::relativeFile(location.file_name()),
                     location.line(), static_cast<int>(id.size()), id.data());
    }
    return passed;
}

/** Stop an unsafe continuation such as dereferencing an absent result. */
inline void requireCheck(bool passed, std::string_view id,
                         std::source_location location = std::source_location::current()) noexcept {
    if (!expect(passed, id, location))
        std::exit(EXIT_FAILURE);
}

/** Publish a terminal count after owned fixture resources have retired. */
[[nodiscard]] inline int finish() noexcept {
    const auto failures = evidence::failures.load();
    std::printf("[checks] %llu failed=%u\n", evidence::checks.load(), failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
} // namespace FlowUi::test

#define FLOWUI_CHECK(...) ::FlowUi::test::requireCheck(static_cast<bool>((__VA_ARGS__)), #__VA_ARGS__, std::source_location::current())
