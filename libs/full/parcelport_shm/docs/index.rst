..
    Copyright (c) 2026 TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcelport_shm:

==============
parcelport_shm
==============

A parcelport for the localities of an application that run on the same node: it
sends their messages through POSIX shared memory, with the mailbox of
``parcelport_mailbox``. Localities may start after the others
(``--hpx:connect``), leave (``hpx::disconnect``) or die while the others go on.

The parcelport can't start an application: TCP does that, and connects the
localities on other nodes. Once the localities on a node know each other, this
parcelport is preferred over TCP for them (its priority is 1001). It is built
with ``HPX_WITH_PARCELPORT_SHM=ON``, on Linux only.

How it works
============

* **The directory.** The localities of an application on a node share a
  shared-memory object, ``/hpx-shm-<uid>-<key>``, with a table of
  ``hpx.parcel.shm.peers`` slots. A slot holds the generation of the run in it
  (0: free) and its process id. A locality takes a slot under the lock
  (``flock``) of the directory when it starts: a free one, or one whose run has
  ended. The slot is its rank in the mailbox. The key tells the applications on
  a node apart, by default it is made of ``hpx.agas.address`` and
  ``hpx.agas.port``, which all localities of an application share; the user id
  keeps the applications of two users with the same key apart. A directory in
  which no run is alive anymore (all processes of the application were killed)
  is made anew when the next application opens it, also with another number of
  slots.
* **The node id.** When the directory is made, a random number is written into
  its header. The localities that use the directory carry it: a locality on
  another node, or in another container on the same machine (which has a
  ``/dev/shm`` of its own), is never reached through this parcelport.
* **A segment per run.** Each run of a locality creates its own segment,
  ``/hpx-shm-<uid>-<key>-<slot>-<generation>``, as large as the mailbox,
  zeroed, with all of its memory reserved (``posix_fallocate``): a full
  ``/dev/shm`` would otherwise kill the process that writes the first page that
  can't be had. A write of an earlier run goes to the segment of that run, which
  nobody reads anymore: nothing has to be cleared. The generation is a random
  number, which the locality carries.
* **Whether a run has ended: a file lock.** Each run holds an exclusive lock on
  its segment for as long as it runs. Another locality asks whether it can take
  a shared lock on a descriptor of its own: it can't while the run goes on (also
  while its process is only stopped, e.g. in a debugger), and it can once the
  process has ended, however it ended. There are no heartbeats and no time
  limits. A child process that was forked and hasn't called ``exec`` holds the
  lock as well (e.g. a worker of Python's ``multiprocessing``): while it lives,
  the end of the locality isn't seen through the lock, only by HPX's own
  failure detection.
* **Joining.** A run greets each running peer by writing its generation into
  its control block in the peer's segment. The peer's control thread maps the
  new segment, makes the new run a member and answers (the echo); the new run's
  control thread, on the echo, makes the peer a member. A locality registers
  with AGAS only once all running peers have answered it
  (``hpx.parcel.shm.connect_timeout``).
* **Leaving.** A run that leaves writes, in its final barrier, that it has
  finished into its control block in the segment of each peer, and doesn't
  wait for them: what it has sent is in their segments already. They read it,
  and then start the pair over. A run that has ended without finishing is gone
  at once; a message that a peer was sending to it fails. After
  ``hpx::force_disconnect``, when both runs go on, the one that drops the other
  tells it so, and the link between the two is down. Whoever finds a run that
  has ended removes its segment; a run that ends normally removes its own.
* **Sends.** A page is copied into the mapped segment of the destination, and
  the counter after it is written with a release store, which the receiver
  reads with acquire.
* **Nothing ends the program.** A locality that can't use the parcelport (all
  slots are taken, ``/dev/shm`` is full, the directory was made by another
  version of HPX or is in use with another number of slots) goes on without
  it, with a warning, and TCP connects it with the others. Only peers that run
  with other settings (mtu, slots, checksum) end its start.

The control thread of each locality sleeps ``hpx.parcel.shm.control_period``
milliseconds between its steps, in which it answers the peers that greet it and
tests the locks of the peers it exchanges messages with.

Settings
========

.. list-table::
   :header-rows: 1

   * * Setting
     * Default
     * Meaning
   * * ``hpx.parcel.shm.peers``
     * ``16``
     * The number of slots: how many localities of an application may run on
       a node at the same time. All of them have to use the same value. A
       locality that finds all slots taken doesn't use the parcelport.
   * * ``hpx.parcel.shm.key``
     * empty
     * Tells the applications on a node apart. Empty: ``hpx.agas.address`` and
       ``hpx.agas.port``.
   * * ``hpx.parcel.shm.mtu``
     * ``65536``
     * The size of a page in bytes, a multiple of 8. The same for all
       localities.
   * * ``hpx.parcel.shm.slots``
     * ``8``
     * The number of pages in flight for each pair of localities, a power of
       two. The same for all localities.
   * * ``hpx.parcel.shm.checksum``
     * ``1``
     * 0: don't test the pages that arrive, for measurements only. The same
       for all localities.
   * * ``hpx.parcel.shm.control_period``
     * ``10``
     * Milliseconds the control thread sleeps between its steps.
   * * ``hpx.parcel.shm.connect_timeout``
     * ``60``
     * Seconds a locality that starts waits for the running ones to answer.
       One that hasn't answered by then (e.g. it is stopped in a debugger)
       exchanges messages with it once it has.
   * * ``hpx.parcel.shm.worker_progress``
     * ``1``
     * 1: the worker threads progress the transport from their background
       work, 0: the io threads of the parcelport do.

See the API reference of this module for more details.
