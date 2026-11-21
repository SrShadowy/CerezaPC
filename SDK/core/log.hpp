#pragma once
#include <cstdint>
#include "types.hpp"

namespace cereza::sdk::log {

enum class Level : u32 {
    DEBUG = 0,
    INFO  = 1,
    WARN  = 2,
    ERROR = 3,
    FATAL = 4
};

using LogCallback = void (*)(Level level, const char* tag, const char* msg);

// Assinaturas de funções livres no namespace cereza::sdk::log
void set_level(Level level) noexcept;
[[nodiscard]] Level get_level() noexcept;
void set_callback(LogCallback cb) noexcept;
[[nodiscard]] const char* level_to_string(Level level) noexcept;

void write(Level level, const char* tag, const char* fmt, ...) noexcept;
void debug(const char* tag, const char* fmt, ...) noexcept;
void info(const char* tag, const char* fmt, ...) noexcept;
void warn(const char* tag, const char* fmt, ...) noexcept;
void error(const char* tag, const char* fmt, ...) noexcept;
void fatal(const char* tag, const char* fmt, ...) noexcept;

} // namespace cereza::sdk::log
