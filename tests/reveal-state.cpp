#include "../src/menubar/reveal-state.hpp"
#include <cassert>
#include <limits>
#include <cstdio>
int main() {
    menuReveal::State s;
    assert(s.reveal(true,true)==1); // Default-off preserves ordinary behavior.
    s.enabled=true;
    assert(!s.visible(true,true,true)); // No seed yet: hidden.
    s.seed(true,0);
    assert(!s.visible(true,true,true));
    s.update(.5);
    assert(s.visible(true,true,true) && s.reveal(true,true)==.5);
    assert(!s.visible(false,true,true)); // Background owner never shows.
    s.update(1);
    assert(s.reveal(true,true)==1);
    s.update(0);
    assert(!s.visible(true,true,true)); // Reveal/hide cycle.
    assert(s.visible(true,true,false) && s.visible(true,false,true));
    s.update(2); assert(s.amount==1);
    s.update(-1); assert(s.amount==0);
    s.update(.5);
    assert(!s.update(std::numeric_limits<double>::quiet_NaN()) && s.amount==.5);
    assert(!s.update(std::numeric_limits<double>::infinity()) && s.amount==.5);
    s.seed(true,std::numeric_limits<double>::quiet_NaN()); assert(s.amount==0);
    s.seed(false,0); assert(s.amount==1);
    s.seed(true,0); assert(!s.visible(true,true,true)); // Re-enter fullscreen.
    s.enabled=false; assert(s.visible(true,true,true));
    // Native FRINTA tie behavior, including a value that truncation/fractional
    // positioning would get wrong. These expectations were checked against
    // unchanged SkyLight instructions by test-native-reveal.
    assert(menuReveal::travel(.5,49)==25);
    assert(menuReveal::travel(.5,48)==24);
    assert(menuReveal::travel(.99,48)==0);
    assert(menuReveal::travel(.25,49)==37);
    assert(menuReveal::travel(0,48)==48);
    assert(menuReveal::travel(1,48)==0);
    assert(menuReveal::travel(.5,48,20,10)==29);
    assert(menuReveal::travel(.5,48,10,20)==29);
    assert(menuReveal::travel(.5,48,20,10,true)==0);
    assert(menuReveal::travel(-1,48)==0 && menuReveal::travel(2,48)==0);
    assert(menuReveal::travel(std::numeric_limits<double>::quiet_NaN(),48)==0);
    assert(menuReveal::travel(.5,48,std::numeric_limits<double>::quiet_NaN(),10)==29);
    assert(menuReveal::travel(.5,48,10,std::numeric_limits<float>::quiet_NaN())==29);
    std::puts("reveal-state: state and native travel checks passed");
}
