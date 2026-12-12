#pragma once
#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>

namespace CGNodeLogger
{
    inline void begin(uint32_t baud)
    {
        Serial.begin(baud);
        delay(50);
    }

    inline void prefix()
    {
        Serial.printf("[%010lu] ", static_cast<unsigned long>(millis()));
    }

    inline void println(const char *message)
    {
        prefix();
        Serial.println(message ? message : "");
    }

    template <typename... Args>
    inline void printf(const char *format, Args... args)
    {
        prefix();
        Serial.printf(format, args...);
    }

    inline void boot(const char *boardName)
    {
        printf("[INFO]: Campus Guardian %s generic node booting\n",
               boardName ? boardName : "UNKNOWN");
    }

    inline void profile(const char *profileName)
    {
        printf("[INFO]: ACTIVE_PROFILE=%s profileStorage=persistent\n",
               profileName ? profileName : "UNKNOWN");
    }

    inline void error(const char *message)
    {
        printf("[ERROR]: %s\n", message ? message : "");
    }

    inline void warn(const char *message)
    {
        printf("[WARN]: %s\n", message ? message : "");
    }

    inline void info(const char *message)
    {
        printf("[INFO]: %s\n", message ? message : "");
    }
}
