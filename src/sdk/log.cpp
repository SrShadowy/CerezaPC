#include "../../SDK/core/log.hpp"
#include <cstdio>
#include <cstdarg>
#include <ctime>

namespace cereza::sdk::log {

static Level s_current_level = Level::INFO;
static LogCallback s_callback = nullptr;

void set_level(Level level) noexcept {
    s_current_level = level;
}

Level get_level() noexcept {
    return s_current_level;
}

void set_callback(LogCallback cb) noexcept {
    s_callback = cb;
}

const char* level_to_string(Level level) noexcept {
    switch (level) {
        case Level::DEBUG: return "DEBUG";
        case Level::INFO:  return "INFO";
        case Level::WARN:  return "WARN";
        case Level::ERROR: return "ERROR";
        case Level::FATAL: return "FATAL";
    }
    return "UNKNOWN";
}

void write(Level level, const char* tag, const char* fmt, ...) noexcept {
    if (static_cast<u32>(level) < static_cast<u32>(s_current_level)) {
        return;
    }

    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    if (s_callback != nullptr) {
        s_callback(level, tag, buffer);
    }

    std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
    localtime_r(&now, &tm_buf);

    char time_str[32];
    std::strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_buf);

    FILE* out_stream = (level >= Level::WARN) ? stderr : stdout;
    std::fprintf(out_stream, "[%s] [%s] [%s] %s\n",
                 time_str, level_to_string(level), tag ? tag : "SDK", buffer);
    std::fflush(out_stream);
}

void debug(const char* tag, const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    write(Level::DEBUG, tag, "%s", buf);
}

void info(const char* tag, const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    write(Level::INFO, tag, "%s", buf);
}

void warn(const char* tag, const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    write(Level::WARN, tag, "%s", buf);
}

void error(const char* tag, const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    write(Level::ERROR, tag, "%s", buf);
}

void fatal(const char* tag, const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    write(Level::FATAL, tag, "%s", buf);
}

} // namespace cereza::sdk::log
