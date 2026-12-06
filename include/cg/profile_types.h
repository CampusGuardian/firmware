#pragma once
#include <stdint.h>

namespace CGProfile
{
    enum class Type : uint8_t
    {
        Room = 1,
        Water = 2
    };

    inline bool isValid(Type profile)
    {
        return profile == Type::Room || profile == Type::Water;
    }

    inline const char *name(Type profile)
    {
        return profile == Type::Water ? "WATER" : "ROOM";
    }
}
