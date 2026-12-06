#pragma once
#include <Arduino.h>
#include "cg/profile_types.h"

namespace CGNodeConfig
{
    enum class Result : uint8_t
    {
        Loaded,
        CreatedDefault,
        Corrupt,
        StorageFailure
    };

    Result begin(CGProfile::Type &profile);
    bool setProfile(CGProfile::Type profile);
    CGProfile::Type currentProfile();
}
