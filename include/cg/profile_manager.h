#pragma once
#include "cg/profile_types.h"
#include "cg/node_config.h"

namespace CGProfileManager
{
    CGNodeConfig::Result begin();
    bool set(CGProfile::Type profile);
    CGProfile::Type current();
    bool ready();
}
