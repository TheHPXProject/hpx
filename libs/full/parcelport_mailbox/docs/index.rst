..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_mailbox:

==================
parcelport_mailbox
==================

The common parts of the parcelports that send their messages through a mailbox
in memory the other localities can write to (GASNet-EX and OpenSHMEM). This
module is not a parcelport itself.

A message is cut into pages of equal size (``hpx.parcel.<name>.mtu``), each with
a header (``message_page.hpp``). Every locality has a ring of pages
(``hpx.parcel.<name>.slots``) for each other locality. The sender writes pages
into its ring on the receiving locality and then updates the counter of the
pages it has ``produced``. The receiver updates the counter of the pages it has
``consumed`` on the sending locality, which may then reuse them.

The module provides the connections, which send and receive one message each
(``sender_connection``, ``receiver_connection``), and the queues that run them,
one at a time for each pair of localities (``sender``, ``receiver``). They are
templates on a policy a parcelport has to supply:

* ``mailbox_type``: the rings and counters, with

  * ``num_pes()``, ``my_pe()``, ``mtu()``, ``checksum_enabled()``,
    ``next_message_id()``,
  * for sending ``send_credits(dst)`` (how many pages can be sent now),
    ``tx_page_at(dst, k)`` (where to prepare them), ``page_batch`` (sends them),
    and ``send_ready(dst)`` (false while the last batch is in flight),
  * for receiving ``try_detect_pe_notification(arena, arenas)`` (a locality that
    has sent something), ``page_ready(src)``, ``peek_page(src)`` (the next page
    or ``nullptr``), ``release_page(src)`` and ``flush_credits(src)`` (return
    it), and ``credit_ready(src)`` (false while that is in flight),

* ``locality_type``: the locality of the parcelport,
* ``name``: its name, for messages and settings,
* ``verbose_variable``: the environment variable that has messages reported that
  are dropped while the runtime stops,
* ``drain_all_pages``: receive all pages that have arrived in one step, or one
  page per step,
* ``deferred_dispatch``: received messages are kept until
  ``receiver::dispatch_received()`` is called, for parcelports that receive
  with a lock held,
* ``needs_poll`` and ``poll()``: progress the library regularly,
* ``discard_received``: set while the runtime stops, messages are received but
  dropped then.
