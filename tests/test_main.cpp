#include "check.h"

int main() {
    int ran = 0;
    for (auto& c : check::registry()) {
        int before = check::failures();
        c.fn();
        ++ran;
        if (check::failures() != before) std::fprintf(stderr, "FAIL %s\n", c.name);
    }
    std::printf("%d tests, %d failed checks\n", ran, check::failures());
    return check::failures() == 0 ? 0 : 1;
}
