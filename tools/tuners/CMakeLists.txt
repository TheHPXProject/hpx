# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# hpx_tune: measures the machine and writes HPX settings for it as an ini file,
# by area (see the tuning module, libs/core/tuning)

# the parcel area (with networking) starts the localities of its measurements
# with hpxrun.py
if(HPX_WITH_NETWORKING AND NOT (Python_FOUND OR PYTHONINTERP_FOUND))
  hpx_error("hpx_tune's parcel area needs a Python interpreter: it starts the "
            "localities of its measurements with hpxrun.py (configure with "
            "HPX_WITH_TUNING_TOOL=OFF to build without the tool)"
  )
endif()

add_hpx_executable(
  hpx_tune INTERNAL_FLAGS
  SOURCES area.cpp child.cpp chunk_area.cpp hpx_tune.cpp idle_area.cpp
          memory_area.cpp
  HEADERS area.hpp child.hpp chunk_area.hpp idle_area.hpp memory_area.hpp
  NOLIBS
  FOLDER "Tools/Tuners"
)

target_include_directories(hpx_tune PRIVATE ${PROJECT_BINARY_DIR})

# the areas added from outside the tool with hpx_add_tuner_area before it was
# configured (later ones go into it directly), for instance by modules of other
# repositories; their sources include area.hpp and child.hpp from here
get_property(external_area_sources GLOBAL PROPERTY HPX_TUNER_AREA_SOURCES)
if(external_area_sources)
  target_sources(hpx_tune PRIVATE ${external_area_sources})
endif()
target_include_directories(hpx_tune PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# the full library (the areas start the runtime with hpx/init.hpp, the parcel
# area runs children of two localities), without wrapping main (NOLIBS): the
# tool's own process doesn't start the runtime
target_link_libraries(hpx_tune PRIVATE HPX::hpx)
if(HPX_WITH_NETWORKING)
  target_sources(hpx_tune PRIVATE parcel_area.cpp parcel_area.hpp)
  # where hpxrun.py is: with multi-configuration generators the tool is in
  # <build>/<config>/bin, hpxrun.py in <build>/bin
  target_compile_definitions(
    hpx_tune
    PRIVATE
      HPX_TUNE_PYTHON="${Python_EXECUTABLE}"
      HPX_TUNE_HPXRUN_BUILD="${PROJECT_BINARY_DIR}/bin/hpxrun.py"
      HPX_TUNE_HPXRUN_INSTALL="${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/hpxrun.py"
  )
endif()

add_hpx_pseudo_dependencies(tools.tuners hpx_tune)

# the smoke tests start the tool and HPX applications: built with the tool
# (HPX_WITH_TUNING_TOOL)
if(HPX_WITH_TESTS AND HPX_WITH_TESTS_UNIT)
  add_subdirectory(tests)
endif()
