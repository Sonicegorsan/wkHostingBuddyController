#pragma once
#include "MapPolicy.h"
#include <cstring>

namespace MapForecast
{
    inline bool generated(const MapPolicy::State& s)
    {
        return s.kind == 2 && s.height == 696 && s.cavern <= 1 && s.subtype < 4 &&
               s.texture < MapPolicy::textures.size() && s.objects <= 100 && s.bridges <= 100 &&
               s.water <= 100 && s.border <= 1;
    }

    inline bool same(const MapPolicy::State& a, const MapPolicy::State& b)
    {
        return a.landSeed == b.landSeed && a.objectSeed == b.objectSeed && a.cavern == b.cavern &&
               a.subtype == b.subtype && a.texture == b.texture && a.objects == b.objects &&
               a.bridges == b.bridges && a.water == b.water && a.border == b.border;
    }

    inline bool landscapePath(const char* path)
    {
        return path && !std::strcmp(path, "data\\land.dat");
    }
}
