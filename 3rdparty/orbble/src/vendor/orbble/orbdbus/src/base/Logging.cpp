#include <orbdbus/base/Logging.h>
#include "kvn/logfwd.hpp"

#ifndef ORBDBUS_LOG_LEVEL
#warning "ORBDBUS_LOG_LEVEL not defined, using default value: ERROR"
#define ORBDBUS_LOG_LEVEL ERROR
#endif

static const logfwd::level log_level = logfwd::level::ORBDBUS_LOG_LEVEL;

namespace OrbDBus {

void log_fatal(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::FATAL) {
        logfwd::receive(logfwd::level::FATAL, "OrbDBus", file, line, function, message);
    }
}

void log_error(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::ERROR) {
        logfwd::receive(logfwd::level::ERROR, "OrbDBus", file, line, function, message);
    }
}

void log_warn(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::WARN) {
        logfwd::receive(logfwd::level::WARN, "OrbDBus", file, line, function, message);
    }
}

void log_info(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::INFO) {
        logfwd::receive(logfwd::level::INFO, "OrbDBus", file, line, function, message);
    }
}

void log_debug(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::DEBUG) {
        logfwd::receive(logfwd::level::DEBUG, "OrbDBus", file, line, function, message);
    }
}

void log_verbose(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::VERBOSE) {
        logfwd::receive(logfwd::level::VERBOSE, "OrbDBus", file, line, function, message);
    }
}

}  // namespace OrbDBus

__attribute__((weak)) void logfwd::receive(logfwd::level level, const std::string& module, const std::string& file,
                                           uint32_t line, const std::string& function, const std::string& message) {}
