#include "HostingPolicy.h"
#include "PopupClip.h"
#include <stdexcept>

void require(bool condition)
{
    if (!condition)
        throw std::runtime_error("Hosting command expectation failed");
}

int main()
{
    const RECT button{300, 200, 638, 251};
    const auto partial = PopupClip::subtract(button, {388, 74, 907, 260});
    require(partial.count == 1 && partial.rects[0].left == 300 && partial.rects[0].right == 388 &&
            partial.rects[0].top == 200 && partial.rects[0].bottom == 251);
    require(PopupClip::subtract(button, {0, 0, 1000, 1000}).count == 0);
    require(PopupClip::subtract(button, {638, 200, 900, 300}).count == 1);
    const auto middle = PopupClip::subtract({0, 0, 100, 100}, {20, 30, 70, 80});
    require(middle.count == 4);
    long area = 0;
    for (unsigned i = 0; i < middle.count; ++i)
    {
        const auto r = middle.rects[i];
        RECT overlap{};
        const RECT cover{20, 30, 70, 80};
        require(!IntersectRect(&overlap, &r, &cover));
        area += (r.right - r.left) * (r.bottom - r.top);
        for (unsigned j = 0; j < i; ++j)
            require(!IntersectRect(&overlap, &r, &middle.rects[j]));
    }
    require(area == 7500);
    require(HostingPolicy::dropdownRows(73, 276, 26) == 7);
    require(HostingPolicy::dropdownRows(150, 276, 26) == 4);
    require(HostingPolicy::dropdownRows(37, 138, 13) == 7);
    require(HostingPolicy::dropdownRows(40, 1000, 26) == 8);
    require(HostingPolicy::dropdownRows(40, 42, 26) == 1);
    require(HostingPolicy::dropdownRows(40, 300, 0) == 1);
    require(HostingPolicy::command("Rope Race", "", true) == "/hb phost Rope Race");
    require(HostingPolicy::command("Intermediate", "UI test", false) ==
            "/hb host Intermediate \"UI test\"");
    require(HostingPolicy::command("Rope Race", "Private game", true) ==
            "/hb phost Rope Race \"Private game\"");
    require(HostingPolicy::command("Testing", "", false) == "/hb host Testing");
    require(!HostingPolicy::command("Unlisted local.wsc", "Test", false));
    require(!HostingPolicy::command("Intermediate", "Test\"\n!close", false));
    require(!HostingPolicy::command("Intermediate", "Test\rName", true));
    require(!HostingPolicy::command("Intermediate", std::string(65, 'a'), false));
    require(HostingPolicy::command("Intermediate", std::string(64, 'a'), false).has_value());
    require(!HostingPolicy::command("Intermediate", "A\\B", false));
    require(HostingSchemes::names.size() == 71);
}
