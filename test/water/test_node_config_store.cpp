#include <cassert>
#include <cstdio>
#include "EEPROM.h"
FakeEEPROM EEPROM;
#include "cg/node_config.h"
#include "../../src/slaves/node_config_esp8266.cpp"

int main()
{
    CGProfile::Type profile = CGProfile::Type::Water;
    auto result = CGNodeConfig::begin(profile);
    assert(result == CGNodeConfig::Result::CreatedDefault);
    assert(profile == CGProfile::Type::Room);

    assert(CGNodeConfig::setProfile(CGProfile::Type::Water));
    assert(CGNodeConfig::currentProfile() == CGProfile::Type::Water);

    EEPROM.reboot();
    profile = CGProfile::Type::Room;
    result = CGNodeConfig::begin(profile);
    assert(result == CGNodeConfig::Result::Loaded);
    assert(profile == CGProfile::Type::Water);

    EEPROM.failCommit = true;
    assert(!CGNodeConfig::setProfile(CGProfile::Type::Room));
    assert(CGNodeConfig::currentProfile() == CGProfile::Type::Water);

    EEPROM.reboot();
    profile = CGProfile::Type::Room;
    result = CGNodeConfig::begin(profile);
    assert(result == CGNodeConfig::Result::Loaded);
    assert(profile == CGProfile::Type::Water);

    // Corrupt the newest slot's checksum: the older valid Room slot is recovered.
    EEPROM.data[216 + 12] ^= 0x01;
    EEPROM.reboot();
    profile = CGProfile::Type::Water;
    result = CGNodeConfig::begin(profile);
    assert(result == CGNodeConfig::Result::Loaded);
    assert(profile == CGProfile::Type::Room);

    std::puts("Node profile persistence tests passed.");
    return 0;
}
