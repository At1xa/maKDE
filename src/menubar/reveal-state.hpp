#pragma once
#include <algorithm>
#include <cmath>

// AppKit reveal policy, not a KDE visual rule. Handler ABI and seed query:
// research/HANDOFF.md, current status item 7 (macOS 14.5).
namespace menuReveal {
// SkyLight UUID 995bcbdd56563d16bfa10ab357c2a13e:
// reposition_one_menu_bar, 0x185cf9564..0x185cf95b4. FRINTA rounds
// point travel to nearest with ties away from zero (not truncation or pixels).
// The caller supplies its own bar height; KDE thickness remains authoritative.
inline double travel(double amount, double height, double companionHeight=0,
                     float maximumCompanionOffset=0, bool stationary=false) {
    if (stationary) amount=1;
    if (!(amount>=0 && amount<=1)) return 0;
    // Match the native FCMP/FCCMP/FCSEL sequence, including NaN and equal-value
    // selection; a generic minimum can choose the other operand on signed zero.
    double maximum=maximumCompanionOffset;
    double companion=std::isnan(maximum)?companionHeight:
        std::isnan(companionHeight) || companionHeight>maximum?maximum:companionHeight;
    return std::round((1-amount)*(height+companion));
}
struct State {
    bool enabled = false;
    double amount = 0;
    void seed(bool fullscreen, double value) {
        amount = 0; // An unavailable/invalid fullscreen seed must stay hidden.
        if (!fullscreen) amount = 1;
        else update(value);
    }
    bool update(double value) {
        if (!std::isfinite(value)) return false;
        amount = std::clamp(value, 0.0, 1.0);
        return true;
    }
    double reveal(bool integrated, bool fullscreen) const {
        return enabled && integrated && fullscreen ? amount : 1;
    }
    bool visible(bool active, bool integrated, bool fullscreen) const {
        return active && reveal(integrated, fullscreen) > 0;
    }
};
}
