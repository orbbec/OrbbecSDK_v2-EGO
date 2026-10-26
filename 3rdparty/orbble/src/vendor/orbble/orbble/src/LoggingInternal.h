#pragma once

#include <fmt/core.h>
#include "orbble/Logging.h"

#define ORBBLE_LOG_LEVEL_NONE 0
#define ORBBLE_LOG_LEVEL_FATAL 1
#define ORBBLE_LOG_LEVEL_ERROR 2
#define ORBBLE_LOG_LEVEL_WARN 3
#define ORBBLE_LOG_LEVEL_INFO 4
#define ORBBLE_LOG_LEVEL_DEBUG 5
#define ORBBLE_LOG_LEVEL_VERBOSE 6

#ifndef ORBBLE_LOG_LEVEL
#define ORBBLE_LOG_LEVEL ORBBLE_LOG_LEVEL_VERBOSE
#endif

// clang-format off

#if ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_VERBOSE

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Error, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_WARN(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Warn, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_INFO(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Info, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_DEBUG(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Debug, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_VERBOSE(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::VERBOSE, "OrbBle", __FILE__, __LINE__, __func__, msg)

#elif ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_DEBUG

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Error, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_WARN(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Warn, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_INFO(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Info, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_DEBUG(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Debug, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_VERBOSE(msg)

#elif ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_INFO

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Error, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_WARN(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Warn, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_INFO(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Info, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_DEBUG(msg) 
#define ORBBLE_LOG_VERBOSE(msg)

#elif ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_WARN

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Error, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_WARN(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Warn, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_INFO(msg) 
#define ORBBLE_LOG_DEBUG(msg) 
#define ORBBLE_LOG_VERBOSE(msg)

#elif ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_ERROR

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Error, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_WARN(msg)
#define ORBBLE_LOG_INFO(msg) 
#define ORBBLE_LOG_DEBUG(msg) 
#define ORBBLE_LOG_VERBOSE(msg)

#elif ORBBLE_LOG_LEVEL == ORBBLE_LOG_LEVEL_FATAL

#define ORBBLE_LOG_FATAL(msg) OrbBle::Logging::Logger::get()->log(OrbBle::Logging::Level::Fatal, "OrbBle", __FILE__, __LINE__, __func__, msg)
#define ORBBLE_LOG_ERROR(msg)
#define ORBBLE_LOG_WARN(msg)
#define ORBBLE_LOG_INFO(msg) 
#define ORBBLE_LOG_DEBUG(msg) 
#define ORBBLE_LOG_VERBOSE(msg)

#else

#define ORBBLE_LOG_FATAL(msg)
#define ORBBLE_LOG_ERROR(msg)
#define ORBBLE_LOG_WARN(msg)
#define ORBBLE_LOG_INFO(msg) 
#define ORBBLE_LOG_DEBUG(msg) 
#define ORBBLE_LOG_VERBOSE(msg)

#endif

// clang-format on
