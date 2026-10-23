#include "TeamPolicy.h"
#include <cstdio>

int main()
{
    using namespace TeamPolicy;
    unsigned bad = 0;
    const std::array<bool, 6> holes{{false, true, true, false, true, false}};
    const auto first = target(0, holes), second = target(1, holes), third = target(2, holes);
    if (!first || first->slot != 1 || first->number != 1 || !second || second->slot != 2 ||
        second->number != 2 || !third || third->slot != 4 || third->number != 3 || target(3, holes))
        ++bad;
    if (choose(Kind::Worms, 1, -1) != 1 || choose(Kind::Worms, 8, 1) != 8 ||
        choose(Kind::Worms, 0, 1) || choose(Kind::Colour, 0, -1) != 5 ||
        choose(Kind::Colour, 5, 1) != 0 || choose(Kind::Handicap, 0, -1) != 255 ||
        choose(Kind::Handicap, 255, -1) != 1 || choose(Kind::Handicap, 1, 1) != 255 ||
        choose(Kind::Handicap, 2, 1))
        ++bad;
    if (command(Kind::Worms, 2, 8) != "!worms 2 8" ||
        command(Kind::Handicap, 1, 255) != "!handicap 1 -" ||
        choose(Kind::Colour, 0, -1, false) != 0 || choose(Kind::Colour, 5, 1, false) != 5 ||
        choose(Kind::Handicap, 255, -1, false) != 255 || choose(Kind::Handicap, 1, 1, false) != 1 ||
        choose(Kind::Colour, 4, 1, false) != 5 || choose(Kind::Handicap, 0, -1, false) != 255 ||
        command(Kind::Handicap, 6, 0) != "!handicap 6 x" ||
        command(Kind::Colour, 2, 1) != "!colour 2 B" || command(Kind::Colour, 1, 6) ||
        command(Kind::Worms, 0, 1) || command(Kind::Worms, 7, 1))
        ++bad;
    std::printf("team command isolation, signed handicap and native bounds: %u failures\n", bad);
    return bad ? 1 : 0;
}
