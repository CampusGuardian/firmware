#pragma once
#include <Arduino.h>
#include "cg/profile_types.h"
#include "cg/room_sensors.h"
#include "cg/water_sensors.h"

namespace CGSensorManager
{
    struct Sample
    {
        CGProfile::Type profile;
        bool roomUpdated;
        bool waterUpdated;
        CGRoomSensors::Readings room;
        CGWaterSensors::Readings water;
    };

    bool begin(CGProfile::Type profile);
    bool changeProfile(CGProfile::Type profile);
    bool readIfDue(Sample &sample);
    CGProfile::Type activeProfile();
}
