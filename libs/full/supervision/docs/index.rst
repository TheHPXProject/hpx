..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_supervision:

==================
Supervision module
==================

The supervision module provides lifecycle event publication, state querying,
and observer registration for actors/components running on local or remote
localities.

Failure detection (heartbeats, time limits, fencing of silent peers) is
built on top of it by the :ref:`supervision dispatch <modules_supervision_dispatch>` component, which also
lets a locality react to the root locality (locality 0) failing, see
:hpx:func:`hpx::supervision::set_root_locality_failed_handler`.

Overview
========

Several core operations are exposed, each with a local (synchronous) call and
a remote (locality-qualified, future-returning or ``launch::sync_policy``)
call:

Functions
---------

.. table:: `hpx::supervision` functions

   ===========================================================  ===================================================================================================================
   Function                                                     Description
   ===========================================================  ===================================================================================================================
   :hpx:func:`hpx::supervision::publish_event`                  :ref:`Publish a lifecycle event for a target. <supervision_publish_event>`
   :hpx:func:`hpx::supervision::query_state`                    :ref:`Query the most recently observed lifecycle state. <supervision_query_state>`
   :hpx:func:`hpx::supervision::register_observer`              :ref:`Register an observer for a target's lifecycle events. <supervision_register_observer>`
   :hpx:func:`hpx::supervision::unregister_observer`            :ref:`Unregister a previously registered lifecycle observer. <supervision_unregister_observer>`
   :hpx:func:`hpx::supervision::remove_target`                  :ref:`Clear all locally tracked state for a target. <supervision_remove_target>`
   :hpx:func:`hpx::supervision::await_terminal`                 :ref:`Wait for a target to reach a terminal lifecycle event. <supervision_await_terminal>`
   :hpx:func:`hpx::supervision::check_admission`                :ref:`Check whether a target currently admits new dispatch. <supervision_check_admission>`
   :hpx:func:`hpx::supervision::get_failure_detection_timeout`  :ref:`Get this locality's failure-detection timeout. <supervision_failure_detection_timeout>`
   :hpx:func:`hpx::supervision::set_failure_detection_timeout`  :ref:`Set this locality's failure-detection timeout. <supervision_failure_detection_timeout>`
   :hpx:func:`hpx::supervision::register_activity_observer`     :ref:`Register an observer for activity-state transitions of all targets. <supervision_register_activity_observer>`
   :hpx:func:`hpx::supervision::unregister_activity_observer`   :ref:`Unregister a previously registered activity observer. <supervision_unregister_activity_observer>`
   ===========================================================  ===================================================================================================================

.. _supervision_publish_event:

Publishing events
-----------------

.. cpp:function:: hpx::future<hpx::supervision::publish_result> hpx::supervision::publish_event(hpx::id_type const& locality, hpx::id_type const& target, hpx::supervision::event ev, std::uint64_t epoch = 0)
.. cpp:function:: hpx::supervision::publish_result hpx::supervision::publish_event(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& target, hpx::supervision::event ev, std::uint64_t epoch = 0, hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::supervision::publish_result hpx::supervision::publish_event(hpx::id_type const& target, hpx::supervision::event ev, std::uint64_t epoch = 0, hpx::error_code& ec = hpx::throws)

    Publish a lifecycle event for ``target``. Events are visible immediately
    to local observers; remote observers are notified within roughly one to
    two parcel round-trips. Publishing non-terminal events is not idempotent
    - each call creates a distinct, timestamped record. ``event::completed``
    and ``event::failed`` are latched: the first terminal publication for a
    target returns ``publish_result::applied``; every later terminal
    publication for that target is a no-op that returns
    ``publish_result::already_terminal``.

    The future returned by the asynchronous overload becomes ready once the
    event is recorded by the supervision manager on ``locality`` (before the
    call returns if that is the calling locality); the observers are notified
    in the background then, in the order the events were recorded, the
    observers on each locality after the events published before in the
    background or as heartbeats. A failed delivery is logged. The synchronous
    overloads return only once all observers were notified, except for a
    non-terminal event published while earlier events of the target are still
    being delivered in the background (e.g. the ``started`` of a locality that
    joins again while its ``completed`` is on the way): it is delivered after
    them, in the background as well, and the call doesn't wait for it.

    The observers on one locality are notified one after the other. An
    observer that never returns therefore keeps all others on its locality
    from being notified (except of terminal events that overtake it),
    including the registry of that locality: its failure detection then takes
    the target for silent, and fences it.

.. _supervision_query_state:

Querying lifecycle state
------------------------

.. cpp:function:: hpx::future<hpx::supervision::lifecycle_state> hpx::supervision::query_state(hpx::id_type const& locality, hpx::id_type const& target)
.. cpp:function:: hpx::supervision::lifecycle_state hpx::supervision::query_state(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& target, hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::supervision::lifecycle_state hpx::supervision::query_state(hpx::id_type const& target, hpx::error_code& ec = hpx::throws)

    Query the most recently observed lifecycle state for ``target``. Includes
    a sequence number for gap detection and a staleness error code for remote
    queries whose result may lag the latest event.

.. _supervision_register_observer:

Registering observers
---------------------

.. cpp:function:: hpx::future<hpx::id_type> hpx::supervision::register_observer(hpx::id_type const& locality, hpx::id_type const& target, hpx::supervision::lifecycle_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt)
.. cpp:function:: hpx::id_type hpx::supervision::register_observer(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& target, hpx::supervision::lifecycle_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt, hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::id_type hpx::supervision::register_observer(hpx::id_type const& target, hpx::supervision::lifecycle_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt, hpx::error_code& ec = hpx::throws)

    Register ``callback`` to be invoked on lifecycle events of ``target``,
    returning an observer handle usable with ``unregister_observer``. Local
    callbacks fire synchronously within the publish call; remote callbacks
    fire via a retried parcel. If ``epoch_filter`` is set, the observer only
    receives notifications (including the initial state snapshot delivered
    at registration time) whose epoch matches; by default the observer
    receives notifications for every epoch.

    Events are published on the locality that tracks ``target`` and only
    redistributed to the observers through their callbacks, so a failure to
    deliver a notification never changes the lifecycle state recorded for
    ``target``, and never fences dispatch to it. If ``callback`` lives on a
    locality other than the one tracking ``target``, and sending a
    notification to it fails because that locality is lost (see
    ``hpx::parcelset::is_locality_lost_error``; for instance, it was
    killed), the observer is unregistered. Any other failure, including an
    exception thrown by ``callback`` itself, is logged; the observer stays
    registered.

    Publishing an event notifies the observers on one locality one after the
    other, and different localities at the same time. An observer that
    doesn't return, or whose locality doesn't reply, therefore delays only
    the observers on its own locality. The heartbeats a locality publishes
    for itself (see ``hpx::supervision::init``) aren't delivered to a locality
    that hasn't replied to all earlier events yet, so its observers may see a
    gap in the sequence numbers. A heartbeat that changes the state of the
    target (e.g. ``running`` after ``losing_locality``) is not skipped, it is
    delivered in order with the events published in the background. A
    callback that handles a heartbeat must not call ``publish_event`` for the
    same target and wait for it (the synchronous overloads do): that event is
    delivered to the observers on the callback's locality only after the
    callback has returned. The same holds for a callback that handles the
    state the target had when the observer was registered. If the observers
    have to be notified, publish the event once the callback has returned. If
    they don't, and the target lives on the callback's locality, the callback
    can use ``publish_event_no_notify``, which notifies nobody and is available
    on the target's locality only.

    The supervision dispatcher passes the changes of the state it mirrors for
    a peer it supervises on to the observers registered for that state, with
    the asynchronous ``publish_event``, so it doesn't wait for them. A
    locality that leaves (``hpx::supervision::finalize``) records
    ``event::completed`` before it goes on, and waits for its observers to get
    it at most one heartbeat interval, the delivery goes on in the
    background. The dispatcher also publishes
    ``event::losing_locality`` into the mirrored state of a peer that has
    missed two heartbeat intervals, or that a parcelport has lost, as a
    suspicion before it fences the peer;
    the peer's next heartbeat clears it (``event::running``), and a suspected
    peer may still leave normally (``event::completed``).

    A new observer is told the current state of the target right away, without
    waiting for the other observers on its locality: one that doesn't return
    must not keep it from learning that state. Its callback may therefore run
    at the same time as the callback of another observer that is still
    handling an earlier event. Observers that share data have to protect it.

    An event published while that state is still on its way to the new
    observer is delivered to it only after the observer has handled the state
    (a terminal event may come first if it fences the target, or if earlier
    events are still being delivered in the background; the outdated state is
    dropped then).
    If the observer's locality dies after it got the state, but before it
    replied, no send fails that would tell. While an event waits for that
    reply from an observer on another locality, the locality tracking
    ``target`` therefore checks about once a second whether the observer's
    locality can still be reached, with one check for all events that wait.
    Once it can't, or once that locality was disconnected, the observer is
    unregistered, and the event is delivered to the other observers on that
    locality without waiting any longer. At most four checks are outstanding
    at a time: if all of them were sent before the locality died and are never
    answered, only the disconnection of that locality (failure detection or
    :hpx:func:`hpx::force_disconnect`) ends the wait.

    This check starts only once the event is ready to go to that locality. If
    an earlier heartbeat to the same locality is still unanswered when it
    dies, the event waits for that heartbeat first, and only failure detection
    or :hpx:func:`hpx::force_disconnect` ends that wait.

    Events that are published for one target at the same time, by different
    threads, may reach an observer in any order. Their epochs and sequence
    numbers tell the order in which they were applied: compare the epochs
    first, as the sequence numbers start again with each new epoch. Events
    published synchronously aren't ordered against those published in the
    background either, so a terminal event may overtake an earlier one of
    its epoch. A non-terminal event of an epoch that arrives after the
    terminal event of that epoch is dropped for the observer, as is any event
    of an earlier epoch, a terminal one included. This applies
    to events whose callback hasn't started yet: a callback that was already
    entered, or admitted just before the terminal event arrived, may still
    run after the callback for the terminal event, as a terminal event
    doesn't wait for callbacks that may block. The terminal event stays
    final: :hpx:func:`hpx::supervision::query_state` reports it.

    A failed send is told apart from an exception thrown by ``callback`` by
    the locality the error was raised on: an exception thrown by a remote
    callback carries the callback's locality. The one case this cannot tell
    apart is a callback that rethrows a
    ``hpx::error::locality_was_disconnected`` error raised on the locality
    tracking ``target`` (for instance, from a call it made back to that
    locality). That is taken for a failed send, and the observer is
    unregistered although it is still reachable.

.. _supervision_unregister_observer:

Unregistering observers
-----------------------

.. cpp:function:: hpx::future<void> hpx::supervision::unregister_observer(hpx::id_type const& locality, hpx::id_type const& observer_handle)
.. cpp:function:: void hpx::supervision::unregister_observer(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& observer_handle, hpx::error_code& ec = hpx::throws)
.. cpp:function:: void hpx::supervision::unregister_observer(hpx::id_type const& observer_handle, hpx::error_code& ec = hpx::throws)

    Unregister a previously registered observer. ``observer_handle`` must
    have been obtained from ``register_observer``; a handle obtained from
    ``register_activity_observer``, or any handle never returned by either
    registration function, is rejected.

.. _supervision_remove_target:

Removing target state
---------------------

.. cpp:function:: hpx::future<void> hpx::supervision::remove_target(hpx::id_type const& locality, hpx::id_type const& target)
.. cpp:function:: void hpx::supervision::remove_target(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& target, hpx::error_code& ec = hpx::throws)
.. cpp:function:: void hpx::supervision::remove_target(hpx::id_type const& target, hpx::error_code& ec = hpx::throws)

    Clear all locally tracked state for ``target``. Unlike
    ``unregister_observer``, which removes a single previously registered
    observer handle, ``remove_target`` unconditionally forgets every piece of
    local state held for ``target`` - its recorded lifecycle state and
    current epoch, and any observers still registered for it - regardless of
    any specific observer handle. Intended for callers that know ``target``
    will never be queried or observed again locally (e.g. after a failed
    registration that seeded some state for it, or once a peer has been
    evicted), so that local state does not accumulate indefinitely.

.. _supervision_await_terminal:

Waiting for terminal events
---------------------------

.. cpp:function:: hpx::future<hpx::supervision::lifecycle_state> hpx::supervision::await_terminal(hpx::id_type const& locality, hpx::id_type const& target, std::uint64_t epoch = 0, std::chrono::steady_clock::duration timeout = std::chrono::steady_clock::duration::max())
.. cpp:function:: hpx::supervision::lifecycle_state hpx::supervision::await_terminal(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& target, std::uint64_t epoch = 0, std::chrono::steady_clock::duration timeout = std::chrono::steady_clock::duration::max(), hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::future<hpx::supervision::lifecycle_state> hpx::supervision::await_terminal(hpx::id_type const& target, std::uint64_t epoch = 0, std::chrono::steady_clock::duration timeout = std::chrono::steady_clock::duration::max())

    Asynchronously wait, one-shot and without blocking a worker thread, and the
    ``launch::sync_policy`` overload waits synchronously until ``target`` reaches
    a terminal event (``event::completed`` or ``event::failed``) within ``epoch``.
    If a terminal event has already been recorded for
    ``target`` in ``epoch``, the returned future is immediately satisfied
    with that state. Waits are scoped to a single epoch: if ``target``'s
    epoch advances past ``epoch`` before a terminal event occurs, any
    outstanding waiter for the stale epoch is invalidated. A waiter that
    reaches neither of these outcomes is bounded by ``timeout`` (or, if
    ``timeout`` is left at its sentinel value
    ``std::chrono::steady_clock::duration::max()``, by the failure-detection
    timeout of the locality the waiter is registered on, see
    :ref:`supervision_failure_detection_timeout`), after which it is
    swept and invalidated. Waiters still pending when the runtime starts
    shutting down are invalidated with ``hpx::error::invalid_status`` as a
    pre-shutdown step, while the runtime is still active, and any later call
    that would have to wait is rejected the same way. Dispatch is routed
    locally when ``target``'s supervision manager lives on the calling
    locality, and remotely (via a registered distributed action) otherwise.

.. _supervision_failure_detection_timeout:

The failure-detection timeout
-----------------------------

.. cpp:var:: constexpr std::chrono::milliseconds hpx::supervision::default_failure_detection_timeout
.. cpp:var:: constexpr std::chrono::milliseconds hpx::supervision::max_failure_detection_timeout
.. cpp:function:: std::chrono::milliseconds hpx::supervision::get_failure_detection_timeout() noexcept
.. cpp:function:: void hpx::supervision::set_failure_detection_timeout(std::chrono::milliseconds timeout) noexcept

    The failure-detection timeout sets supervision's timing on a locality:
    how long failure detection waits for a sign of life of a peer before it
    suspects it (a peer is fenced about two timeouts after its last
    heartbeat), how often the locality sends its own heartbeat (a fourth of
    the timeout), and how long :hpx:func:`await_terminal()
    <hpx::supervision::await_terminal>` waits if no timeout is given.

    It is read from the configuration entry
    ``hpx.supervision.failure_detection_timeout`` (in milliseconds, 60000 by
    default, or the environment variable
    ``HPX_SUPERVISION_FAILURE_DETECTION_TIMEOUT``) each time it is needed,
    unless ``set_failure_detection_timeout()`` has set it. Set it on
    the command line of all localities, for instance
    ``--hpx:ini=hpx.supervision.failure_detection_timeout=120000``: each
    locality judges its peers by its own timeout, but sends heartbeats at the
    rate its own timeout sets. ``set_failure_detection_timeout()`` changes it
    on the calling locality only, and takes precedence over the
    configuration from then on; call it before
    :hpx:func:`hpx::supervision::init()` so that the heartbeat uses it from
    the start. A timeout that isn't positive is ignored. A timeout longer
    than ``max_failure_detection_timeout`` (a day) is used as that one, so
    that the deadlines supervision computes from it can be represented.

    An application whose calls to supervised localities may take long (a
    long computation, for instance) waits for their results with a timeout
    that is clearly longer than the time failure detection needs (about two
    failure-detection timeouts), so that a lost locality is found by failure
    detection first, and the application's timeout only catches what failure
    detection can't. Long computations on HPX threads should yield from time
    to time (``hpx::this_thread::yield()``), so that the heartbeat finds a
    worker thread to run on, and a busy locality isn't taken for a lost one.

.. _supervision_check_admission:

Checking dispatch admission
---------------------------

.. cpp:function:: hpx::supervision::dispatch_outcome hpx::supervision::check_admission(hpx::id_type const& target, std::uint64_t epoch = 0)

    Check whether ``target`` currently admits new dispatch under ``epoch``,
    i.e. whether it is safe to schedule or route work to it right now. This
    is a pure, ``noexcept`` local read of the same terminal latch state
    consulted by ``await_terminal``: it returns
    ``dispatch_outcome::rejected_fenced`` if ``target`` has already latched a
    terminal event (``event::completed`` or ``event::failed``) under
    ``epoch``, or if ``epoch`` is older than ``target``'s current epoch, and
    ``dispatch_outcome::admitted`` otherwise. An epoch newer than the current
    one is admitted. Unlike ``publish_result``, which reports how a
    publication was resolved, ``dispatch_outcome`` answers the separate,
    consumer-side question of whether dispatch should proceed; it must only
    be called on the locality ``target`` lives on.

    Pass the epoch the dispatch belongs to, normally ``target``'s current one
    as reported by ``query_state(target)``, or, for a peer locality, the join
    epoch last observed for it. The default of ``0`` only makes sense for a
    target that never left epoch 0: once ``target`` has moved on to a newer
    epoch, as any locality has once its ``hpx::supervision::init()`` has
    completed, epoch 0 is rejected as an outdated epoch.

    This admission fence is scoped to a single locality's latch state: it
    reflects only terminal events published to the supervision manager
    hosting ``target``, and it fails open (returns ``admitted``) when
    ``target`` is unknown locally, including when its terminal event was
    only ever published elsewhere. There is no built-in mechanism that
    propagates terminal latch state across localities - observer
    registration delivers notifications, not admission state. Any
    additional locality that needs to fence its own dispatch decisions on
    ``target`` must independently mirror or route to the owning locality's
    state; this module does not provide that for you.

.. _supervision_register_activity_observer:

Registering activity observers
------------------------------

.. cpp:function:: hpx::future<hpx::id_type> hpx::supervision::register_activity_observer(hpx::id_type const& locality, hpx::supervision::activity_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt)
.. cpp:function:: hpx::id_type hpx::supervision::register_activity_observer(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::supervision::activity_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt, hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::id_type hpx::supervision::register_activity_observer(hpx::supervision::activity_callback const& callback, std::optional<std::uint64_t> epoch_filter = std::nullopt, hpx::error_code& ec = hpx::throws)

    Register ``callback`` to observe activity-state transitions (between
    ``hpx::supervision::activity_state::inactive`` and ``active``) of *all*
    targets tracked by a locality's supervision manager. Unlike
    ``register_observer``, none of these overloads take a ``target``
    parameter: the feature reports on every target the addressed manager
    tracks rather than on a single one.

    Registering an activity observer for an already-active target triggers a
    replay of its current state. The snapshot of tracked state and the
    insertion of the observer are performed atomically under the manager's
    internal lock, which guarantees exactly-once delivery: the observer
    receives either the replay or a live transition that raced with
    registration, but never both and never neither.

    Note that the notification itself (replay or live) is delivered after the
    lock is released. Its delivery order relative to any other concurrent live
    notification for the same target is *not* guaranteed, only the
    exactly-once property is guaranteed, not relative ordering.

    Activity notifications are a pure discovery/notification signal: unlike
    ``publish_event``, registering or unregistering an activity observer
    never feeds the terminal latch consulted by ``check_admission``.

    If ``epoch_filter`` is set, ``callback`` only receives notifications -
    including the registration-time replay - whose epoch matches; by
    default it receives notifications regardless of epoch.

.. _supervision_unregister_activity_observer:

Unregistering activity observers
--------------------------------

.. cpp:function:: hpx::future<void> hpx::supervision::unregister_activity_observer(hpx::id_type const& locality, hpx::id_type const& observer_handle)
.. cpp:function:: void hpx::supervision::unregister_activity_observer(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::id_type const& observer_handle, hpx::error_code& ec = hpx::throws)
.. cpp:function:: void hpx::supervision::unregister_activity_observer(hpx::id_type const& observer_handle, hpx::error_code& ec = hpx::throws)

    Unregister a previously registered activity observer. ``observer_handle``
    must have been obtained from ``register_activity_observer``; a
    handle obtained from ``register_observer``, or any handle never returned
    by either registration function, is rejected.

See the :ref:`API reference <modules_supervision_api>` of this module for
more details.
