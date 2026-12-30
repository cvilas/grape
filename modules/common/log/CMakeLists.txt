# =================================================================================================
# Copyright (C) 2023 GRAPE Contributors
# =================================================================================================

declare_module(
  NAME log
  DEPENDS_ON_MODULES "base;utils"
  DEPENDS_ON_EXTERNAL_PROJECTS "")

# library sources
set(HEADERS
    include/grape/log/formatters/default_formatter.h
    include/grape/log/sinks/sink.h
    include/grape/log/sinks/console_sink.h
    include/grape/log/sinks/file_sink.h
    include/grape/log/config.h
    include/grape/log/logger.h
    include/grape/log/record.h
    include/grape/log/severity.h
    include/grape/log/syslog.h)

set(SOURCES src/default_formatter.cpp src/logger.cpp src/sink.cpp src/syslog.cpp)

# library target
define_module_library(
  NAME log
  PUBLIC_LINK_LIBS "grape::base;grape::utils"
  PRIVATE_LINK_LIBS ""
  SOURCES ${SOURCES}
  PUBLIC_HEADERS ${HEADERS}
  PRIVATE_INCLUDE_PATHS ""
  SYSTEM_PRIVATE_INCLUDE_PATHS "")

# Subprojects
add_subdirectory(tests)
add_subdirectory(examples)
