// Fullscreen reveal state and SkyLight's reveal travel (src/menubar/reveal-state.hpp).
// tests/reveal-native.sh checks travel() bit-for-bit against the native instructions.
#include "../src/menubar/reveal-state.hpp"
#include "check.hpp"
#include <limits>

static const double nan_ = std::numeric_limits<double>::quiet_NaN();
static const double inf = std::numeric_limits<double>::infinity();

static void state() {
    check::section("Reveal state: visible(active, integrated, fullscreen)");
    menuReveal::State s;
    check::equal(s.reveal(true, true), 1., "disabled: fully revealed, ordinary behaviour");
    s.enabled = true;
    check::that(!s.visible(true, true, true), "no seed yet: hidden");
    s.seed(true, 0);
    check::that(!s.visible(true, true, true), "seeded hidden at amount 0");
    s.update(.5);
    check::that(s.visible(true, true, true) && s.reveal(true, true) == .5, "amount 0.5 shows at half reveal");
    check::that(!s.visible(false, true, true), "an inactive owner never shows");
    s.update(1);
    check::equal(s.reveal(true, true), 1., "amount 1 is fully revealed");
    s.update(0);
    check::that(!s.visible(true, true, true), "back to 0 hides again");
    check::that(s.visible(true, true, false) && s.visible(true, false, true), "outside fullscreen or the integrated panel it is fully visible");
    s.update(2);
    check::equal(s.amount, 1., "amounts above 1 clamp to 1");
    s.update(-1);
    check::equal(s.amount, 0., "amounts below 0 clamp to 0");
    s.update(.5);
    check::that(!s.update(nan_) && s.amount == .5, "NaN is rejected and keeps the amount");
    check::that(!s.update(inf) && s.amount == .5, "infinity is rejected and keeps the amount");
    s.seed(true, nan_);
    check::equal(s.amount, 0., "a NaN seed in fullscreen starts hidden");
    s.seed(false, 0);
    check::equal(s.amount, 1., "a seed outside fullscreen starts revealed");
    s.seed(true, 0);
    check::that(!s.visible(true, true, true), "re-entering fullscreen hides again");
    s.enabled = false;
    check::that(s.visible(true, true, true), "disabling restores ordinary visibility");
}

static void travel() {
    check::section("travel = round((1 - amount) x (height + min(companion, maximum))), ties away from zero");
    using menuReveal::travel;
    check::equal(travel(.5, 49), 25., "0.5 x 49 = 24.5 rounds to 25 (truncation would give 24)");
    check::equal(travel(.5, 48), 24., "0.5 x 48 = 24");
    check::equal(travel(.25, 49), 37., "0.75 x 49 = 36.75 rounds to 37");
    check::equal(travel(.99, 48), 0., "0.01 x 48 = 0.48 rounds to 0");
    check::equal(travel(0, 48), 48., "amount 0 travels the whole height");
    check::equal(travel(1, 48), 0., "amount 1 travels nothing");
    check::equal(travel(.5, 48, 20, 10), 29., "the smaller of companion and maximum is added: 0.5 x (48 + 10) = 29");
    check::equal(travel(.5, 48, 10, 20), 29., "the smaller is chosen whichever argument holds it");
    check::equal(travel(.5, 48, 20, 10, true), 0., "a stationary bar counts as fully revealed");
    check::that(travel(-1, 48) == 0 && travel(2, 48) == 0, "out-of-range amounts travel nothing");
    check::equal(travel(nan_, 48), 0., "a NaN amount travels nothing");
    check::equal(travel(.5, 48, nan_, 10), 29., "a NaN companion falls back to the maximum");
    check::equal(travel(.5, 48, 10, std::numeric_limits<float>::quiet_NaN()), 29., "a NaN maximum falls back to the companion");
}

int main() {
    state();
    travel();
    return check::finish("Reveal state");
}
