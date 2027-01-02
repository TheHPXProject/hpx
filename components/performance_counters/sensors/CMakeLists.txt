# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_DISTRIBUTED_RUNTIME)
  return()
endif()

# The sensors are read from Linux' /sys/class/hwmon, the energy of the
# processors through its perf events
if(NOT "${CMAKE_SYSTEM_NAME}" STREQUAL "Linux")
  return()
endif()

set(HPX_COMPONENTS
    ${HPX_COMPONENTS} sensors
    CACHE INTERNAL "list of HPX components"
)

set(sensors_headers
    hpx/components/performance_counters/sensors/energy_reader.hpp
    hpx/components/performance_counters/sensors/sensor.hpp
    hpx/components/performance_counters/sensors/sensor_reader.hpp
)

set(sensors_sources energy_reader.cpp sensor.cpp sensor_reader.cpp sensors.cpp)

add_hpx_component(
  sensors INTERNAL_FLAGS
  FOLDER "Core/Components/Counters"
  INSTALL_HEADERS PLUGIN PREPEND_HEADER_ROOT
  INSTALL_COMPONENT runtime
  HEADER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/include"
  HEADERS ${sensors_headers}
  PREPEND_SOURCE_ROOT ${HPX_WITH_UNITY_BUILD_OPTION}
  ${HPX_WITH_CXX_MODULES_OPTION}
  SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src"
  SOURCES ${sensors_sources}
)

# A thread whose read hangs may return after HPX has unloaded its components
if(NOT HPX_WITH_STATIC_LINKING)
  target_link_options(sensors_component PRIVATE "LINKER:-z,nodelete")
endif()

add_hpx_pseudo_dependencies(
  components.performance_counters.sensors sensors_component
)

add_subdirectory(tests)
