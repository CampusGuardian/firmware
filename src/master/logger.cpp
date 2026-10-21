#include "cg/logger.h"
#include "cg/config.h"

#include <stdarg.h>
#include <stdio.h>

namespace
{
    Logger::Level g_logLevel = static_cast<Logger::Level>(Config::LOG_LEVEL);
    bool g_loggerReady = false;

    void writeFormatted(Logger::Level level, const char *tag, const char *format, va_list args)
    {
        if (static_cast<uint8_t>(level) > static_cast<uint8_t>(g_logLevel))
        {
            return;
        }

        char message[Config::LOG_MESSAGE_MAX_LENGTH + 1];
        const int written = vsnprintf(message, sizeof(message), format, args);

        if (written < 0)
        {
            Logger::log(Logger::Level::ERROR, "LOGGER", "Failed to format log message");
            return;
        }

        // vsnprintf always null-terminates when the buffer size is greater than zero.
        Logger::log(level, tag, message);
    }
} // namespace

namespace Logger
{

    void begin()
    {
        g_loggerReady = true;
        log(Level::INFO, "LOGGER", "Logger ready");
    }

    void setLevel(Level level)
    {
        g_logLevel = level;
    }

    Level getLevel()
    {
        return g_logLevel;
    }

    const char *levelName(Level level)
    {
        switch (level)
        {
        case Level::ERROR:
            return "ERROR";
        case Level::WARN:
            return "WARN";
        case Level::INFO:
            return "INFO";
        case Level::DEBUG:
            return "DEBUG";
        case Level::TRACE:
            return "TRACE";
        default:
            return "UNKNOWN";
        }
    }

    void log(Level level, const char *tag, const char *message)
    {
        if (static_cast<uint8_t>(level) > static_cast<uint8_t>(g_logLevel))
        {
            return;
        }

        if (tag == nullptr)
        {
            tag = "APP";
        }
        if (message == nullptr)
        {
            message = "";
        }

        // Keep each log event on one line to make serial logs easy to parse.
        Serial.printf("[%10lu] %-5s [%s] %s\n",
                      static_cast<unsigned long>(millis()),
                      levelName(level),
                      tag,
                      message);

        (void)g_loggerReady;
    }

    void logf(Level level, const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(level, tag, format, args);
        va_end(args);
    }

    void errorf(const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(Level::ERROR, tag, format, args);
        va_end(args);
    }
    void warnf(const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(Level::WARN, tag, format, args);
        va_end(args);
    }
    void infof(const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(Level::INFO, tag, format, args);
        va_end(args);
    }
    void debugf(const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(Level::DEBUG, tag, format, args);
        va_end(args);
    }
    void tracef(const char *tag, const char *format, ...)
    {
        va_list args;
        va_start(args, format);
        writeFormatted(Level::TRACE, tag, format, args);
        va_end(args);
    }

} // namespace Logger
