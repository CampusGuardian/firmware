#include "cg/sensor_manager.h"

namespace
{
    CGProfile::Type active = CGProfile::Type::Room;
    bool ready = false;
}

namespace CGSensorManager
{
    bool begin(CGProfile::Type profile)
    {
        if (!CGProfile::isValid(profile))
            return false;
        if (active == CGProfile::Type::Water && ready)
            CGWaterSensors::end();

        active = profile;
        if (active == CGProfile::Type::Room)
            CGRoomSensors::begin();
        else
            CGWaterSensors::begin();

        ready = true;
        return true;
    }

    bool changeProfile(CGProfile::Type profile)
    {
        if (!ready || !CGProfile::isValid(profile))
            return false;
        if (profile == active)
            return true;
        // Stop the old profile before initializing the new one.
        if (active == CGProfile::Type::Water)
            CGWaterSensors::end();
        active = profile;
        if (active == CGProfile::Type::Room)
            CGRoomSensors::begin();
        else
            CGWaterSensors::begin();
        return true;
    }

    bool readIfDue(Sample &sample)
    {
        if (!ready)
            return false;
        sample.profile = active;
        sample.roomUpdated = false;
        sample.waterUpdated = false;
        if (active == CGProfile::Type::Room)
            sample.roomUpdated = CGRoomSensors::readIfDue(sample.room);
        else
            sample.waterUpdated = CGWaterSensors::readIfDue(sample.water);
        return sample.roomUpdated || sample.waterUpdated;
    }

    CGProfile::Type activeProfile() { return active; }
}
