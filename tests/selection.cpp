#include "Selection.h"
#include "InputModifiers.h"
#include <cstdio>

int main()
{
    const Selection::Presets presets{-1, 15, 20, 30, 45, 60, 90, 120, -1};
    auto check = [&](int current, int direction, bool fine, bool wrap, int expected) {
        const auto result = Selection::step(current, presets, direction, fine, wrap);
        if (!result || *result != expected)
        {
            printf("selection failed current=%d direction=%d expected=%d\n", current, direction,
                expected);
            return false;
        }
        return true;
    };
    if (!check(60, 1, false, true, 90) || !check(60, -1, false, true, 45) ||
        !check(120, 1, false, true, -1) || !check(-1, -1, false, true, 120) ||
        !check(17, 1, false, true, 20) || !check(17, -1, false, true, 15) ||
        !check(120, 1, false, false, 120) || !check(-1, -1, false, false, -1) ||
        !check(127, 1, true, true, -1) || !check(-1, -1, true, true, 127) ||
        !check(127, 1, true, false, 127) || !check(-1, -1, true, false, -1))
        return 1;
    auto invalid = presets;
    invalid[4] = 14;
    if (Selection::step(30, invalid, 1, false, true) ||
        Selection::step(128, presets, 1, false, true))
        return 2;
    // Regression: native mouse flags must select fine input for Shift, not Ctrl.
    for (const auto flags : {UINT(0), UINT(MK_CONTROL), UINT(MK_SHIFT), UINT(MK_SHIFT | MK_CONTROL),
             UINT(MK_SHIFT | MK_LBUTTON)})
    {
        const bool shift = (flags & MK_SHIFT) != 0;
        if (!check(60, 1, InputModifiers::fine(flags), true, shift ? 61 : 90) ||
            !check(60, -1, InputModifiers::fine(flags), true, shift ? 59 : 45) ||
            !check(60, 1, InputModifiers::fine(flags), false, shift ? 61 : 90))
            return 3;
    }
    puts("preset cycle, off-preset schemes, infinity, fine input and wheel boundaries passed");
    return 0;
}
