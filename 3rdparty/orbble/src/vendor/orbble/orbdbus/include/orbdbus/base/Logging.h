#pragma once

#include <cstdint>
#include <string>

namespace OrbDBus {

// clang-format off

void log_fatal(const std::string& file, uint32_t line, const std::string& function, const std::string& message);
void log_error(const std::string& file, uint32_t line, const std::string& function, const std::string& message);
void log_warn(const std::string& file, uint32_t line, const std::string& function, const std::string& message);
void log_info(const std::string& file, uint32_t line, const std::string& function, const std::string& message);
void log_debug(const std::string& file, uint32_t line, const std::string& function, const std::string& message);
void log_verbose(const std::string& file, uint32_t line, const std::string& function, const std::string& message);

// clang-format on

}  // namespace OrbDBus

#define LOG_FATAL(message) OrbDBus::log_fatal(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
#define LOG_ERROR(message) OrbDBus::log_error(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
#define LOG_WARN(message) OrbDBus::log_warn(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
#define LOG_INFO(message) OrbDBus::log_info(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
#define LOG_DEBUG(message) OrbDBus::log_debug(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
#define LOG_VERBOSE(message) OrbDBus::log_verbose(__FILE__, __LINE__, __PRETTY_FUNCTION__, message)
