#include "Checks.hpp"

int main() {
    FlowUi::test::event("probe.negative");
    const bool accepted = FlowUi::test::expect(3 + 4 == 8, "negative.sum", std::source_location::current());
    return accepted ? 2 : FlowUi::test::finish();
}
