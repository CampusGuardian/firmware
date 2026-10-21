#pragma once

#include <Arduino.h>

namespace Logger
{

    enum class Level : uint8_t
    {
        ERROR = 0,
        WARN = 1,
        INFO = 2,
        DEBUG = 3,
        TRACE = 4
    };

    void begin();
    void setLevel(Level level);
    Level getLevel();
    const char *levelName(Level level);

    void log(Level level, const char *tag, const char *message);
    void logf(Level level, const char *tag, const char *format, ...);

    inline void error(const char *tag, const char *message)
    {
        log(Level::ERROR, tag, message);
    }
    inline void warn(const char *tag, const char *message)
    {
        log(Level::WARN, tag, message);
    }
    inline void info(const char *tag, const char *message)
    {
        log(Level::INFO, tag, message);
    }
    inline void debug(const char *tag, const char *message)
    {
        log(Level::DEBUG, tag, message);
    }
    inline void trace(const char *tag, const char *message)
    {
        log(Level::TRACE, tag, message);
    }

    void errorf(const char *tag, const char *format, ...);
    void warnf(const char *tag, const char *format, ...);
    void infof(const char *tag, const char *format, ...);
    void debugf(const char *tag, const char *format, ...);
    void tracef(const char *tag, const char *format, ...);

} // namespace Logger
