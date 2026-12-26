# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

if(NOT HPX_WITH_NETWORKING)
  return()
endif()

set(parcelport_mailbox_headers
    hpx/parcelport_mailbox/mailbox_array.hpp
    hpx/parcelport_mailbox/membership.hpp
    hpx/parcelport_mailbox/message_page.hpp
    hpx/parcelport_mailbox/parcelport_base.hpp
    hpx/parcelport_mailbox/peer_reset.hpp
    hpx/parcelport_mailbox/reach_report.hpp
    hpx/parcelport_mailbox/receiver.hpp
    hpx/parcelport_mailbox/receiver_connection.hpp
    hpx/parcelport_mailbox/sender.hpp
    hpx/parcelport_mailbox/sender_connection.hpp
    hpx/parcelport_mailbox/version_gate.hpp
)

include(HPX_AddModule)
add_hpx_module(
  full parcelport_mailbox
  GLOBAL_HEADER_GEN ON
  HEADERS ${parcelport_mailbox_headers}
  DEPENDENCIES hpx_core
  MODULE_DEPENDENCIES hpx_parcelset hpx_parcelset_base
  CMAKE_SUBDIRS tests
)
