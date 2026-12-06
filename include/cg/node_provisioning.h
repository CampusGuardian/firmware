#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <string.h>
#include "cg/identity_store.h"

namespace CGNodeProvisioning
{
    inline int b64Value(char c)
    {
        if (c >= 'A' && c <= 'Z')
            return c - 'A';
        if (c >= 'a' && c <= 'z')
            return c - 'a' + 26;
        if (c >= '0' && c <= '9')
            return c - '0' + 52;
        if (c == '-')
            return 62;
        if (c == '_')
            return 63;
        return -1;
    }
    inline bool decodeKey(const char *s, uint8_t out[32])
    {
        if (!s || strlen(s) != 43)
            return false;
        uint32_t acc = 0;
        unsigned bits = 0;
        size_t o = 0;
        for (size_t i = 0; i < 43; ++i)
        {
            const int v = b64Value(s[i]);
            if (v < 0)
                return false;
            acc = (acc << 6) | static_cast<uint32_t>(v);
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                if (o >= 32)
                    return false;
                out[o++] = static_cast<uint8_t>(acc >> bits);
            }
        }
        if (o != 32 || bits != 2 || (acc & 0x3u) != 0)
            return false;
        return true;
    }
    inline bool parseLine(char *line, char *deviceId, size_t idCap, uint32_t &keyVersion, uint8_t key[32])
    {
        // Exact line format: CGPROV1|<deviceId>|<keyVersion>|<base64url-32-byte-key>
        char *a = strchr(line, '|');
        if (!a)
            return false;
        *a++ = '\0';
        if (strcmp(line, "CGPROV1") != 0)
            return false;
        char *b = strchr(a, '|');
        if (!b)
            return false;
        *b++ = '\0';
        char *c = strchr(b, '|');
        if (!c)
            return false;
        *c++ = '\0';
        if (strchr(c, '|') != nullptr)
            return false;
        if (!CGIdentityRecord::validId(a) || strlen(a) >= idCap)
            return false;
        if (!*b)
            return false;
        uint32_t version = 0;
        for (const char *p = b; *p; ++p)
        {
            if (*p < '0' || *p > '9')
                return false;
            version = version * 10u + static_cast<uint32_t>(*p - '0');
            if (version > 1000000u)
                return false;
        }
        if (version == 0 || !decodeKey(c, key))
            return false;
        strcpy(deviceId, a);
        keyVersion = version;
        return true;
    }
    using ExtraCommandHandler = bool (*)(const char *command);

    inline bool pollSerial(char *currentDeviceId, size_t idCapacity, uint8_t deviceKey[32],
                           uint32_t &keyVersion, uint32_t &bootCounter, bool &hasDeviceKey,
                           ExtraCommandHandler extraCommandHandler = nullptr)
    {
        static char line[160];
        static size_t used = 0;
        static bool overflow = false;
        bool provisionedNow = false;
        while (Serial.available() > 0)
        {
            const int r = Serial.read();
            if (r < 0)
                break;
            const char ch = static_cast<char>(r);
            if (ch == '\r')
                continue;
            if (ch != '\n')
            {
                if (used + 1 < sizeof(line) && !overflow)
                    line[used++] = ch;
                else
                    overflow = true;
                continue;
            }
            line[used] = '\0';
            if (!overflow && strncmp(line, "CGPROV1|", 8) == 0)
            {
                char newId[CGIdentityRecord::kIdLength] = {0};
                uint8_t newKey[32] = {0};
                uint32_t newVersion = 0;
                const bool parsed = parseLine(line, newId, sizeof(newId), newVersion, newKey);
                uint32_t newBootCounter = 0;
                if (parsed && CGIdentityStore::provision(newId, newKey, newVersion) && CGIdentityStore::incrementBootCounter(newBootCounter))
                {
                    memcpy(deviceKey, newKey, 32);
                    keyVersion = newVersion;
                    bootCounter = newBootCounter;
                    hasDeviceKey = true;
                    strncpy(currentDeviceId, newId, idCapacity - 1);
                    currentDeviceId[idCapacity - 1] = '\0';
                    provisionedNow = true;
                    Serial.print("CGPROV1|OK|");
                    Serial.println(currentDeviceId);
                }
                else
                {
                    Serial.println("CGPROV1|ERROR|INVALID_OR_ALREADY_PROVISIONED");
                }
                memset(newKey, 0, sizeof(newKey));
            }
            else if (!overflow && extraCommandHandler != nullptr &&
                     strncmp(line, "CGPROFILE|", 10) == 0)
            {
                if (extraCommandHandler(line + 10))
                    Serial.println("CGPROFILE|OK");
                else
                    Serial.println("CGPROFILE|ERROR|INVALID_OR_STORAGE_FAILURE");
            }
            used = 0;
            overflow = false;
        }
        return provisionedNow;
    }
} // namespace CGNodeProvisioning
