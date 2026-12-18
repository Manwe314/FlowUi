#pragma once
#include "bench/Plan.hpp"
namespace bench {
/** Run one isolated application instance, including final retirement and
 * evidence sealing. */
template <class Workload>
[[nodiscard]] int runApplication(const Plan& plan);
} // namespace bench
