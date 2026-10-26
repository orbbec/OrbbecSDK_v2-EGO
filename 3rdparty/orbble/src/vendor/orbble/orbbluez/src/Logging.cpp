#include "Logging.h"
#include "kvn/logfwd.hpp"

#ifndef ORBBLUEZ_LOG_LEVEL
#warning "ORBBLUEZ_LOG_LEVEL not defined, using default value: FATAL"
#define ORBBLUEZ_LOG_LEVEL FATAL
#endif

static const logfwd::level log_level = logfwd::level::ORBBLUEZ_LOG_LEVEL;

namespace OrbBluez {

void log_fatal(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::FATAL) {
        logfwd::receive(logfwd::level::FATAL, "OrbBluez", file, line, function, message);
    }
}

void log_error(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::ERROR) {
        logfwd::receive(logfwd::level::ERROR, "OrbBluez", file, line, function, message);
    }
}

void log_warn(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::WARN) {
        logfwd::receive(logfwd::level::WARN, "OrbBluez", file, line, function, message);
    }
}

void log_info(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::INFO) {
        logfwd::receive(logfwd::level::INFO, "OrbBluez", file, line, function, message);
    }
}

void log_debug(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::DEBUG) {
        logfwd::receive(logfwd::level::DEBUG, "OrbBluez", file, line, function, message);
    }
}

void log_verbose(const std::string& file, uint32_t line, const std::string& function, const std::string& message) {
    if (log_level >= logfwd::level::VERBOSE) {
        logfwd::receive(logfwd::level::VERBOSE, "OrbBluez", file, line, function, message);
    }
}

}  // namespace OrbBluez

__attribute__((weak)) void logfwd::receive(logfwd::level level, const std::string& module, const std::string& file,
                                           uint32_t line, const std::string& function, const std::string& message) {}
