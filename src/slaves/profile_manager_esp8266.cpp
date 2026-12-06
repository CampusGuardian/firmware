#include "cg/profile_manager.h"

namespace
{
    CGProfile::Type activeProfile = CGProfile::Type::Room;
    bool isReady = false;
}

namespace CGProfileManager
{
    CGNodeConfig::Result begin()
    {
        isReady = false;
        const auto result = CGNodeConfig::begin(activeProfile);
        isReady = result == CGNodeConfig::Result::Loaded ||
                  result == CGNodeConfig::Result::CreatedDefault;
        return result;
    }

    bool set(CGProfile::Type profile)
    {
        if (!isReady || !CGProfile::isValid(profile) ||
            !CGNodeConfig::setProfile(profile))
            return false;
        activeProfile = profile;
        return true;
    }

    CGProfile::Type current() { return activeProfile; }
    bool ready() { return isReady; }
}
