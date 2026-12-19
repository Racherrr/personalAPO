#include "Manager/CycleShortcut.h"
#include <cassert>
using namespace manager;

int main()
{
    constexpr CycleShortcut f13{CycleShortcut::Enabled | VK_F13};
    CyclePress press;
    // Foreground app takes the normal hotkey notification. Only the raw press arrives.
    assert(press.trigger(false, 0, f13));
    assert(!press.trigger(false, 0, f13));
    assert(!press.trigger(true, 0, f13));
    assert(press.trigger(false, 0, f13));
    assert(!press.trigger(true, 0, f13));
    assert(!press.trigger(false, MOD_SHIFT, f13));
    assert(!press.trigger(true, 0, f13));
    assert(!press.trigger(false, 0, CycleShortcut{VK_F13}));
    assert(!CycleShortcut{CycleShortcut::Enabled | VK_F11}.usesRaw());
    using Source = CyclePress::Source;
    assert(press.accept(Source::Hotkey, 100));
    assert(!press.accept(Source::Raw, 99));
    assert(press.accept(Source::Raw, 120));
    assert(!press.accept(Source::Hotkey, 121));
    assert(press.accept(Source::Hotkey, 150));
    assert(press.accept(Source::Hotkey, 160));
    assert(press.accept(Source::Raw, 260));
    assert(press.accept(Source::Raw, 0xfffffffeu));
    assert(!press.accept(Source::Hotkey, 2));
    ShortcutEdge edge;
    assert(!edge.matches(f13, VK_F12, false, 0));
    assert(edge.matches(f13, VK_F13, false, 0));
    assert(!edge.matches(f13, VK_F13, false, 0));
    assert(!edge.matches(f13, VK_F13, true, 0));
    assert(!edge.matches(CycleShortcut{}, VK_F13, false, 0));
    CycleShortcut shifted{CycleShortcut::Enabled | (MOD_SHIFT << 8) | 'P'};
    assert(!edge.matches(shifted, 'P', false, 0));
    assert(!edge.matches(shifted, 'P', true, 0));
    assert(edge.matches(shifted, 'P', false, MOD_SHIFT));
    assert(press.accept(Source::Elevated, 300));
    assert(!press.accept(Source::Hotkey, 301));
    assert(!press.accept(Source::Raw, 303));
    assert(press.accept(Source::Elevated, 330));
    return 0;
}
