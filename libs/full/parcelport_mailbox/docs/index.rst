..
    Copyright (c) 2026 TheHPXProject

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

The rings and the counters are in ``mailbox_array<Transport>``. The transport is
what differs between the communication libraries, it has

* ``name``, for messages, and ``report_stalls``: report a locality that doesn't
  return pages for a long time,
* ``allocate(layout)``: the zeroed memory for the mailbox, freed by the
  destructor, and ``scratch_bytes(num_pes)``: additional space the parcelport
  needs at its beginning,
* ``private_tx`` (optional, ``false`` if missing): ``true`` if the transport
  can send from memory the other localities can't reach. The pages a message
  is staged in are then kept in ordinary memory instead of in the mailbox,
  which is half as large then,
* ``direct_tx`` (optional, ``false`` if missing): ``true`` if the transport
  can write aligned words from any memory into a page. Its ``batch`` then has
  ``put_words(k, to, words, n)`` instead of ``put_page``: it writes ``n``
  words to the address ``to`` in page ``k`` and has read them when it
  returns. The pages aren't staged, there is no copy of a message into staging
  pages, and no staging pages at all. ``put_page_words``
  (``message_page.hpp``) writes a page from the pieces of a message in one
  pass, computing the checksum on the way: long aligned runs are written where
  they are, short ones are gathered first, and a page that fits into the
  gathering buffer, 4 KB, is one call of ``put_words``,
* ``dynamic_membership`` (optional, ``false`` if missing): ``true`` if
  localities may join a running application, leave it or die. The mailbox then
  keeps the state of each other locality (``membership.hpp``: absent, joining,
  member, leaving, gone), which the transport changes as it learns about them
  (its ``allocate`` gets it: ``allocate(layout, membership)``), and a locality
  is reached through the parcelport only while it is a member. Such a
  transport also has

  * ``finished(pe)``: a locality that leaves has sent all it will send (what
    it has published is read before it is gone),
  * ``stopped(pe)``: the run of a locality can't write into this memory
    anymore (its process has ended, a new run of it has started). A gone
    locality's counters are reset, and it becomes absent, only then: a late
    write of the old run would change what the next run starts from. That
    HPX has disconnected a locality doesn't tell this.

  Each run of a locality has a generation, a number other than 0 that tells
  its runs apart: the transport sets this run's with
  ``membership::set_my_generation`` while it allocates, and gives a joining
  locality's with ``membership::join(pe, generation)``. The parcelport's
  locality type then carries it: a constructor ``(rank, generation)`` and
  ``generation()``, compared and ordered with the rank. A locality names a
  run, so a parcel or a disconnect notification for a run that is over
  never reaches the next run on the same rank; generation 0 stands for
  whichever run is there (the AGAS locality, before it has registered).
  Without ``dynamic_membership`` every locality is a member from start to
  end, and nothing is kept or checked,
* ``batch``: sends up to ``max_pages`` pages (``put_page``), then the new value
  of the counter, which must not arrive before the pages (``publish``),
* ``send_ready(dst)``: false while the pages of the last batch are still needed,
* ``put_credit(src, counter, value)``: sends the number of consumed pages,
  ``credit_ready(src)`` is false while that is in flight. With
  ``dynamic_membership`` both are waited for also when the other locality is
  gone, before its counters are reset: they have to become true without its
  help, as the transfers complete here,
* ``credit_batch(slots)``: the number of consumed pages that are reported
  together,
* ``progress()`` is called before a scan of several localities,
  ``progress_probe(pe)`` before looking at each of them, and ``progress_to(pe)``
  before looking for news of one locality,
* ``describe(pe, buffer, size)``: its state, for the report written if the
  shutdown gives up waiting.

The transport gets the addresses in the memory of its own locality and writes to
the same place in the memory of the other one.

The module also provides the connections, which send and receive one message each
(``sender_connection``, ``receiver_connection``), and the queues that run them,
one at a time for each pair of localities (``sender``, ``receiver``), and the
base class of the parcelports (``parcelport_base``: settings, background work,
and waiting for the last messages at shutdown). They are templates on a policy a
parcelport has to supply:

* ``mailbox_type``: the ``mailbox_array`` with the transport of the parcelport,
* ``locality_type``: the locality of the parcelport,
* ``environment``: ``enabled()``, ``rank()``, ``size()`` and
  ``get_processor_name()`` of the job,
* ``thread_multiple()``: whether several threads may call the library at the same
  time; the thread that sends a parcel then starts the transfer itself,
* ``barrier()``: wait for all localities, and for all that was sent before,
* ``name``: its name, for messages and settings,
* ``verbose_variable``: the environment variable that has messages reported that
  are dropped while the runtime stops,
* ``deferred_dispatch``: received messages are kept until
  ``receiver::dispatch_received()`` is called, for parcelports that receive
  with a lock held,
* ``needs_poll`` and ``poll()``: progress the library regularly,
* ``discard_received``: set while the runtime stops, messages are received but
  dropped then.
