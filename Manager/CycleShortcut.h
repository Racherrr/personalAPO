#pragma once
#include "UiMessage.h"
#include <windows.h>

namespace manager
{
// One DWORD for both IPC and HKCU. Low byte is the VK, followed by MOD_* and the enabled bit.
struct CycleShortcut
{
    unsigned value{VK_F13};
    static constexpr unsigned Enabled = 1u << 16;
    constexpr unsigned key() const { return value & 0xff; }
    constexpr unsigned modifiers() const { return (value >> 8) & 0xff; }
    constexpr bool enabled() const { return (value & Enabled) != 0; }
    constexpr bool valid() const
    {
        if (value & ~(Enabled | ((MOD_CONTROL | MOD_ALT | MOD_SHIFT) << 8) | 0xffu)) return false;
        const auto vk = key();
        if (vk >= VK_F1 && vk <= VK_F24) return true;
        if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) return true;
        if (vk == VK_PAUSE || vk == VK_SCROLL) return true;
        if (!modifiers()) return false;
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') ||
            (vk >= VK_OEM_1 && vk <= VK_OEM_3) || (vk >= VK_OEM_4 && vk <= VK_OEM_8) ||
            vk == VK_OEM_102) return true;
        return (vk >= VK_SPACE && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE ||
            vk == VK_BACK || vk == VK_RETURN;
    }

    bool usesRaw() const { return enabled() && (key() == VK_F12 || key() == VK_F13); }
    bool usesF12() const { return enabled() && key() == VK_F12; }
};

inline constexpr wchar_t ElevatedCycleMessage[] = L"personalAPO.Shortcut.Cycle.1";

struct ShortcutEdge
{
    bool down{};
    bool matches(CycleShortcut binding, unsigned key, bool released, unsigned mods)
    {
        if (!binding.valid() || !binding.enabled() || key != binding.key()) return false;
        const bool fire = !down && !released && mods == binding.modifiers();
        down = !released;
        return fire;
    }
};

struct CyclePress
{
    bool down{};
    enum class Source { Raw = 1, Hotkey = 2, Elevated = 4 };
    unsigned seen{};
    DWORD last{};

    // Pair only opposite notifications for the same F13 press. WM_HOTKEY can
    // jump ahead of WM_INPUT. Use queue times, including across tick rollover.
    bool accept(Source source, DWORD time)
    {
        const auto bit = static_cast<unsigned>(source);
        if (seen && !(seen & bit) &&
            (time - last <= 40u || last - time <= 40u))
        {
            seen |= bit;
            return false;
        }
        last = time;
        seen = bit;
        return true;
    }

    bool trigger(bool released, unsigned modifiers, CycleShortcut binding)
    {
        const bool first = !down && !released;
        down = !released;
        return first && binding.usesRaw() && binding.modifiers() == modifiers;
    }
};

struct CycleBinding
{
    CycleShortcut shortcut;
    int activeId{};

    UiReply status() const { return activeId ? CycleOn : shortcut.enabled() ? CycleConflict : CycleOff; }

    // Reserve the replacement before releasing the working binding.
    template<class Reserve, class Release, class Persist>
    UiReply change(CycleShortcut next, Reserve reserve, Release release, Persist persist)
    {
        if (!next.valid()) return Unavailable;
        if (next.value == shortcut.value && status() != CycleConflict) return status();
        const int candidate = activeId == 13 ? 14 : 13;
        if (next.enabled() && !reserve(candidate, next)) return CycleConflict;
        if (!persist(next.value))
        {
            if (next.enabled()) release(candidate);
            return Unavailable;
        }
        if (activeId) release(activeId);
        activeId = next.enabled() ? candidate : 0;
        shortcut = next;
        return status();
    }
};
}
