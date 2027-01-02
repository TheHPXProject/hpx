..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_supervision_dispatch:

===========================
Supervision dispatch module
===========================

The supervision dispatch module provides peer discovery, cooperative
lifecycle management, failure detection, and fenced action dispatch across
localities, built on top of the :ref:`supervision <modules_supervision>`
module's lifecycle events and admission checks. See that module's reference
for the semantics of :hpx:func:`hpx::supervision::check_admission` and
:hpx:type:`hpx::supervision::dispatch_outcome`; this page documents only the
dispatch-specific surface layered on top of them. For the narrative on
initialization ordering, one-shot discovery, shadow-state semantics, and
client-side filtering versus fenced-dispatch admission, see
:doc:`/manual/supervision_dispatch`.

Overview
========

Functions
---------

.. table:: `hpx::supervision` dispatch functions

   ===============================================  ===========================================================================================
   Function                                         Description
   ===============================================  ===========================================================================================
   :hpx:func:`hpx::supervision::init`               :ref:`One-shot, idempotent runtime initialization. <supervision_dispatch_init>`
   :hpx:func:`hpx::supervision::finalize`           :ref:`One-shot, idempotent runtime teardown. <supervision_dispatch_init>`
   :hpx:func:`hpx::supervision::is_initialized`     :ref:`Whether the runtime is currently active. <supervision_dispatch_init>`
   :hpx:func:`hpx::supervision::discover_peers`     :ref:`One-time discovery pull across localities. <supervision_dispatch_peer_discovery>`
   :hpx:func:`hpx::supervision::fan_out_join`       :ref:`Fan out join() calls to discovered peers. <supervision_dispatch_peer_discovery>`
   :hpx:func:`hpx::supervision::discover_and_join`  :ref:`Composed discovery-and-join pass. <supervision_dispatch_peer_discovery>`
   :hpx:func:`hpx::supervision::registry_name`      :ref:`AGAS symbol name of a locality's registry. <supervision_dispatch_registry_client>`
   :hpx:func:`hpx::supervision::current_epoch`      :ref:`Dispatch-cycle epoch of a locality's runtime. <supervision_dispatch_state_query>`
   :hpx:func:`hpx::supervision::dispatch_work`      :ref:`Dispatch an action under supervision fencing. <supervision_dispatch_fenced_dispatch>`
   ===============================================  ===========================================================================================

Types
-----

.. table:: `hpx::supervision` dispatch types

   =======================================================  ===============================================================================================
   Type                                                     Description
   =======================================================  ===============================================================================================
   :hpx:class:`hpx::supervision::registry`                  :ref:`Client handle mirroring a peer's lifecycle state. <supervision_dispatch_registry_client>`
   :hpx:struct:`hpx::supervision::server::peer_snapshot`    :ref:`Point-in-time view of a joined peer. <supervision_dispatch_registry_client>`
   :hpx:struct:`hpx::supervision::joined_peer`              :ref:`Dispatch target and join epoch returned by join(). <supervision_dispatch_registry_client>`
   :hpx:struct:`hpx::supervision::discovered_peer`          :ref:`A discovered peer with locality and join epoch. <supervision_dispatch_peer_discovery>`
   :hpx:class:`hpx::supervision::discovery_policy`          :ref:`The localities a discovery pass looks at. <supervision_dispatch_peer_discovery>`
   :hpx:struct:`hpx::supervision::init_params`              :ref:`The parameters of init(). <supervision_dispatch_init>`
   :hpx:struct:`hpx::supervision::fenced_action`            :ref:`Action wrapper that runs the authoritative re-check. <supervision_dispatch_fenced_dispatch>`
   :hpx:struct:`hpx::supervision::make_fenced_action`       :ref:`Derives the fenced_action type for an action. <supervision_dispatch_fenced_dispatch>`
   =======================================================  ===============================================================================================

Root locality
-------------

.. table:: `hpx::supervision` root locality functions and types

   ==================================================================  ==============================================================================================
   Function or type                                                    Description
   ==================================================================  ==============================================================================================
   :hpx:func:`hpx::supervision::set_root_locality_failed_handler`      :ref:`Set what happens once locality 0 was found failed. <supervision_dispatch_root_locality>`
   :hpx:func:`hpx::supervision::default_root_locality_failed_handler`  :ref:`End the process, the default reaction. <supervision_dispatch_root_locality>`
   :hpx:type:`hpx::supervision::root_locality_failed_handler_type`     :ref:`The type of the handler. <supervision_dispatch_root_locality>`
   :hpx:var:`hpx::supervision::root_locality_failed_exit_code`         :ref:`The exit code of the default reaction (69). <supervision_dispatch_root_locality>`
   ==================================================================  ==============================================================================================

.. _supervision_dispatch_init:

Lifecycle initialization and shutdown
-------------------------------------

.. cpp:function:: hpx::shared_future<hpx::supervision::registry> hpx::supervision::init(hpx::chrono::steady_duration const& discovery_timeout = hpx::supervision::default_discovery_timeout)
.. cpp:function:: hpx::supervision::registry hpx::supervision::init(hpx::launch::sync_policy, hpx::chrono::steady_duration const& discovery_timeout = hpx::supervision::default_discovery_timeout)

    Performs one-shot, idempotent initialization of the supervision-dispatch
    runtime for this locality: creates a local registry, publishes
    ``event::started`` before its symbol name is registered, registers that
    name, and performs a single :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` pass over all
    remote localities. Once active, it announces itself to the peers it
    joined (see ``init_params::auto_join``). Calling
    :hpx:func:`init() <hpx::supervision::init>` while already active is a no-op; concurrent callers during
    ``initializing`` attach to the in-flight operation instead of racing it.

.. cpp:function:: hpx::shared_future<hpx::supervision::registry> hpx::supervision::init(hpx::supervision::init_params const& params)
.. cpp:function:: hpx::supervision::registry hpx::supervision::init(hpx::launch::sync_policy, hpx::supervision::init_params const& params)

    The same, with the given parameters: the :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` pass looks
    only at the localities ``params.discovery`` selects, and with
    ``params.auto_join`` set this locality joins the peers announcing
    themselves to it, until :hpx:func:`finalize() <hpx::supervision::finalize>`. Like the other overloads, a
    successful call announces this locality to the peers it joined. The
    parameters of a call that
    attaches to an :hpx:func:`init() <hpx::supervision::init>` in flight, or that finds the runtime active
    already, are ignored.

.. cpp:struct:: hpx::supervision::init_params

    The parameters of :hpx:func:`init() <hpx::supervision::init>`, modeled after ``hpx::init_params``; every
    member has a default, so a caller names only the ones it changes, e.g.
    ``init(hpx::launch::sync, {.auto_join = true})``.

    .. cpp:member:: hpx::supervision::discovery_policy discovery

        The localities the discovery pass looks at. Defaults to all remote
        localities.

    .. cpp:member:: hpx::chrono::steady_duration discovery_timeout = hpx::supervision::default_discovery_timeout

        The maximum duration of the discovery pass.

    .. cpp:member:: bool auto_join = false

        Whether this locality joins the peers that announce themselves to it,
        until :hpx:func:`finalize() <hpx::supervision::finalize>`. Every locality announces itself once its
        :hpx:func:`init() <hpx::supervision::init>` succeeded, to the peers its discovery pass joined, so a
        locality started later that discovers this one is joined right after
        its :hpx:func:`init() <hpx::supervision::init>`. Announcements arriving while this locality is still
        initializing are joined once its :hpx:func:`init() <hpx::supervision::init>` succeeded. Off by
        default, since it makes this locality supervise, and so possibly
        fence, localities it did not supervise before; the announcements are
        always sent, and ignored by a locality that did not set it.

.. cpp:function:: void hpx::supervision::finalize()

    Performs one-shot, idempotent teardown of the runtime previously started
    by :hpx:func:`init() <hpx::supervision::init>`: publishes ``event::completed`` at the current/unchanged
    epoch, unregisters the registry's symbol name, and releases the
    registry. A no-op unless the runtime is currently ``active``. It returns
    promptly even while a failure detection sweep is still waiting on
    unresponsive peers, and ``hpx::disconnect()`` or ``hpx::stop()`` may
    follow right away: the sweep's outstanding waits are resolved at the
    latest during runtime shutdown and do no further work once the
    supervision runtime has been finalized. A locality doesn't have to call
    :hpx:func:`finalize() <hpx::supervision::finalize>` for the application
    to shut down: its failure detection and heartbeat loops end on their own
    as soon as the locality learns that the application is shutting down
    (with ``hpx::finalize()`` on the root locality, or when it disconnects,
    also if another locality removes it with ``hpx::force_disconnect()``),
    which matters for connecting localities that can't know when the
    application ends. The dispatcher of such a locality is reset when its
    runtime shuts down, without publishing ``event::completed``, so that a
    runtime started later in the same process can call
    :hpx:func:`init() <hpx::supervision::init>` again. Its registry ends with
    the runtime, so its name is unregistered then, as by
    :hpx:func:`finalize() <hpx::supervision::finalize>`.

.. cpp:function:: bool hpx::supervision::is_initialized() noexcept

    Returns whether the runtime is currently ``active``. Never blocks; safe
    to call from any thread, including while :hpx:func:`init() <hpx::supervision::init>`/:hpx:func:`finalize() <hpx::supervision::finalize>` is in
    flight.

.. _supervision_dispatch_root_locality:

Losing the root locality
------------------------

Without locality 0, and AGAS there, no other locality can do anything useful
anymore, but nothing in the runtime tells it that locality 0 is gone, and its
shutdown would only wait for locality 0. A locality other than locality 0
that has joined locality 0 under supervision (:hpx:func:`init() <hpx::supervision::init>` with discovery
reaching locality 0, or an explicit :hpx:func:`registry::join() <hpx::supervision::registry::join>`) therefore
watches it with its failure detection, as every other peer, and reacts once
it fences it: by calling the handler the application has set, or, without
one, by ending the process.

.. cpp:var:: constexpr int hpx::supervision::root_locality_failed_exit_code = 69

    The exit code of a process ended by the default handler. 69 is
    ``EX_UNAVAILABLE`` of the BSD ``sysexits.h`` ("a service is
    unavailable"), distinct from the codes an HPX application ends with
    otherwise.

.. cpp:type:: hpx::supervision::root_locality_failed_handler_type = hpx::function<void(hpx::supervision::lifecycle_state const&)>

    The type of the handler. It is called with the lifecycle state this
    locality recorded for locality 0: ``actor`` is locality 0,
    ``last_event`` is ``event::failed``, and ``epoch`` is the epoch of
    locality 0 that was found to have failed.

.. cpp:function:: hpx::supervision::root_locality_failed_handler_type hpx::supervision::set_root_locality_failed_handler(hpx::supervision::root_locality_failed_handler_type f)

    Sets the handler that is called once supervision on this locality finds
    locality 0 failed, and returns the one set before (empty if none was
    set). An empty function restores the default handler. Like
    :hpx:func:`hpx::set_parcel_write_handler`, it may be called at any time,
    also before the runtime is started or before :hpx:func:`init() <hpx::supervision::init>`: the handler is
    looked up only right before it is called, shortly after locality 0 was
    found failed: the one set then is called. Thread safe.

    - The handler is called at most once in the lifetime of the process, on
      an HPX thread of its own (on the thread of failure detection if no HPX
      thread can be created anymore), with no lock of supervision held,
      after the calls still waiting for a reply from locality 0 were made to
      fail with ``hpx::error::locality_was_disconnected``. These calls are
      completed on HPX threads of their own, some possibly only while the
      handler runs; the handler can wait for them. This covers only the
      calls the runtime tracks as waiting for locality 0: the future of an
      ``hpx::async_continue``, or of a call to an object that supports
      migration made while the caller didn't know the object's current
      locality, may still wait forever, so the handler must not wait for
      these. It may use HPX, but
      nothing that needs locality 0 (AGAS, ``hpx::finalize()``,
      ``hpx::disconnect()``, calls to locality 0), as that would wait
      forever.
    - It is meant to save what the application needs and to end the
      process, for instance with :hpx:func:`default_root_locality_failed_handler() <hpx::supervision::default_root_locality_failed_handler>`.
      If it returns, supervision does nothing more: the process keeps
      running, locality 0 stays fenced and is no longer watched, and ending
      the process is up to the application. An exception that escapes the
      handler ends the process like the default handler.
    - It is never called on locality 0 itself, nor if this locality leaves
      supervision (:hpx:func:`finalize() <hpx::supervision::finalize>` has started) or its runtime is not running
      anymore (``hpx::finalize()`` of the application or
      ``hpx::disconnect()`` of this locality have started) by the time it
      would be called, also if the failure was found before. A handler that
      has started is not stopped by these. Whether the handler starts or
      :hpx:func:`finalize() <hpx::supervision::finalize>` leaves first is
      decided once, under a lock both take; a failure whose handler didn't
      start is dropped then, and a failure found once supervision is
      initialized again is reported anew.
      A failure that locality 0 reports for itself, as opposed to one this
      locality found, doesn't call it either.

.. cpp:function:: void hpx::supervision::default_root_locality_failed_handler(hpx::supervision::lifecycle_state const& state)

    The default handler: writes a message to ``std::cerr`` and the HPX log,
    flushes the standard streams of C and C++, and ends the process with
    ``std::quick_exit(root_locality_failed_exit_code)`` (``std::_Exit()``
    where ``std::quick_exit()`` isn't available), without shutting down the
    runtime, which would only wait for locality 0. Functions registered
    with ``std::at_quick_exit()`` are called (only by ``std::quick_exit()``,
    not by the ``std::_Exit()`` fallback), those registered with
    ``std::atexit()`` or ``hpx::register_shutdown_function()`` aren't, and
    static objects aren't destroyed. Log messages still queued for the
    console (locality 0) are lost. Never returns.

.. _supervision_dispatch_peer_discovery:

Peer discovery
--------------

.. cpp:var:: constexpr std::chrono::milliseconds hpx::supervision::default_discovery_timeout

    Default timeout (60 seconds) used by :hpx:func:`init() <hpx::supervision::init>`, :hpx:func:`discover_peers() <hpx::supervision::discover_peers>`,
    :hpx:func:`fan_out_join() <hpx::supervision::fan_out_join>`, and :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>`.

.. cpp:var:: constexpr std::uint64_t hpx::supervision::unjoined_epoch

    Sentinel (``std::numeric_limits<std::uint64_t>::max()``) stored in
    ``discovered_peer::join_epoch`` for a peer that has not been joined yet.
    ``0`` cannot serve this purpose because it is a legitimate join epoch.

.. cpp:struct:: hpx::supervision::discovered_peer

    A peer whose registry symbol name resolved during a
    :hpx:func:`discover_peers() <hpx::supervision::discover_peers>` call. Holds ``locality``, ``registry_client``, and
    ``join_epoch``. :hpx:func:`discover_peers() <hpx::supervision::discover_peers>` leaves ``join_epoch`` at
    :hpx:var:`hpx::supervision::unjoined_epoch <hpx::supervision::unjoined_epoch>` (never ``0``, which is a legitimate
    join epoch); :hpx:func:`fan_out_join() <hpx::supervision::fan_out_join>` fills it in with the epoch recorded by
    :hpx:func:`registry::join() <hpx::supervision::registry::join>`. ``locality`` is cached for convenience but is
    never independently resolved or validated: it is always derived from
    ``registry_client`` itself (see :hpx:func:`registry::get_locality() <hpx::supervision::registry::get_locality>`), since
    exactly one registry exists per locality.

.. cpp:enum-class:: hpx::supervision::discovery_mode

    The selections a :hpx:class:`discovery_policy <hpx::supervision::discovery_policy>` can make: ``all``, ``none``,
    ``only``.

.. cpp:class:: hpx::supervision::discovery_policy

    Selects the localities a discovery pass (:hpx:func:`discover_peers() <hpx::supervision::discover_peers>`,
    :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>`, :hpx:func:`init() <hpx::supervision::init>`) looks at. Whatever the
    selection, a pass never looks at its own locality, and skips the
    localities known to be lost: those whose local supervision state latched
    ``event::failed`` and whose registry name is not registered.

    .. cpp:function:: static discovery_policy all()

        Every remote locality (the default).

    .. cpp:function:: static discovery_policy none()

        No locality at all.

    .. cpp:function:: static discovery_policy only(std::vector<hpx::id_type> localities)

        Only the given localities; this locality and duplicates are ignored,
        and so is the order.

    .. cpp:function:: discovery_mode mode() const noexcept
    .. cpp:function:: std::vector<hpx::id_type> const& localities() const noexcept

        The selection, and the localities given to ``only()``.

    .. cpp:function:: std::vector<hpx::id_type> candidates() const

        The localities a pass following this policy looks at right now,
        without this locality, duplicates, and the localities known to be
        gone, in ascending order of their locality ids.

.. cpp:function:: std::vector<hpx::supervision::discovered_peer> hpx::supervision::discover_peers(hpx::supervision::discovery_policy const& policy, hpx::chrono::steady_duration const& timeout = hpx::supervision::default_discovery_timeout)
.. cpp:function:: std::vector<hpx::supervision::discovered_peer> hpx::supervision::discover_peers(hpx::chrono::steady_duration const& timeout = hpx::supervision::default_discovery_timeout)

    Performs a one-time discovery pull: concurrently resolves the registry
    name (see :hpx:func:`registry_name() <hpx::supervision::registry_name>`) of every locality ``policy``
    selects (all remote localities for the second overload), bounded by a
    single wait for ``timeout``. Localities that have not yet called
    :hpx:func:`init() <hpx::supervision::init>` are silently excluded rather than causing a hang or failure.
    Localities whose local supervision state latched ``event::failed`` and
    whose registry name is not registered, i.e. that this locality knows to
    be lost, are skipped without being looked up. A locality whose state
    latched ``event::failed`` while its name is registered (it was fenced
    while still alive, or initialized again since) is looked up as any
    other.

.. cpp:function:: std::vector<hpx::supervision::discovered_peer> hpx::supervision::fan_out_join(hpx::supervision::registry const& local_registry, std::vector<hpx::supervision::discovered_peer> const& peers, hpx::chrono::steady_duration const& timeout = hpx::supervision::default_discovery_timeout)

    Fans out :hpx:func:`join() <hpx::supervision::registry::join>` calls from ``local_registry`` to every entry in
    ``peers``. Reuses :hpx:func:`registry::join() <hpx::supervision::registry::join>`'s reservation/idempotency
    machinery, so repeated or overlapping calls never create more than one
    shadow per peer locality.

    Returns a :hpx:struct:`discovered_peer <hpx::supervision::discovered_peer>` for each peer whose :hpx:func:`join() <hpx::supervision::registry::join>`
    call settled successfully within ``timeout``, in the same relative
    order as ``peers``, with ``join_epoch`` filled in. Peers whose :hpx:func:`join() <hpx::supervision::registry::join>`
    call did not settle in time, or settled with an exception, are omitted
    from the result (rather than left as gaps or defaulted entries), so the
    returned vector is a same-order *subset* of ``peers``, not index-aligned
    with it. A join that timed out is retracted via :hpx:func:`registry::leave() <hpx::supervision::registry::leave>` if
    it later succeeds; a join that failed has nothing to retract. Either way,
    :hpx:func:`snapshot_peers() <hpx::supervision::registry::snapshot_peers>` never reports a peer this call dropped.

.. cpp:function:: std::vector<hpx::supervision::discovered_peer> hpx::supervision::discover_and_join(hpx::supervision::registry const& local_registry, hpx::supervision::discovery_policy const& policy, hpx::chrono::steady_duration const& timeout = hpx::supervision::default_discovery_timeout)
.. cpp:function:: std::vector<hpx::supervision::discovered_peer> hpx::supervision::discover_and_join(hpx::supervision::registry const& local_registry, hpx::chrono::steady_duration const& timeout = hpx::supervision::default_discovery_timeout)

    Performs a single discovery-and-join pass over the localities ``policy``
    selects (all remote localities for the second overload): looks up the
    registry name of each of them and joins it to ``local_registry`` as soon
    as its own name resolved, without waiting for the names of the others,
    so one slow or dead locality doesn't delay the joins of the others
    (whose lifecycle events are mirrored from then on). It does delay this
    call, and so the failure detection and heartbeat loops
    :hpx:func:`init() <hpx::supervision::init>` starts after its discovery
    pass returned. While that pass runs, ``init()`` republishes
    ``event::started`` at the heartbeat interval instead, so that peers
    which joined the locality meanwhile don't take the pass for silence and
    fence it, however long ``timeout`` is. Then polls
    ``local_registry.snapshot_peers()`` shortly until every joined peer is
    visible there. ``timeout`` is a single budget for all of that; a
    locality whose name has not resolved within its first half is given up.
    Introduces no background thread, timer, or repeated broadcast. Joins
    that did not complete in time are retracted once they do, as
    :hpx:func:`fan_out_join() <hpx::supervision::fan_out_join>` does. A
    lookup that is given up keeps no reference to ``local_registry``, even
    if it never completes.

    Returns a :hpx:struct:`discovered_peer <hpx::supervision::discovered_peer>` for every peer that was joined, in
    ascending order of their locality ids, with ``join_epoch`` filled in.
    If the visibility poll runs out of time, the peers that did join are
    still returned, even though :hpx:func:`snapshot_peers() <hpx::supervision::registry::snapshot_peers>` may not list them yet.

.. _supervision_dispatch_state_query:

State query and event publication
---------------------------------

.. cpp:function:: hpx::future<std::uint64_t> hpx::supervision::current_epoch(hpx::id_type const& locality)
.. cpp:function:: std::uint64_t hpx::supervision::current_epoch(hpx::launch::sync_policy, hpx::id_type const& locality, hpx::error_code& ec = hpx::throws)

    Returns the dispatch-cycle epoch of the supervision-dispatch runtime on
    ``locality``: the counter :hpx:func:`init() <hpx::supervision::init>` increments once per initialization
    sequence (before registration and discovery, so a sequence that later
    fails still advances it) and publishes ``event::started`` under. ``0``
    if no initialization sequence has run on ``locality``. This is unrelated
    to any target's ``lifecycle_state::epoch``; :hpx:func:`registry::join() <hpx::supervision::registry::join>` uses it
    to seed a new peer's shadow from the peer's real epoch.

.. cpp:function:: hpx::future<hpx::supervision::lifecycle_state> hpx::supervision::query_state(hpx::supervision::registry const& handle)
.. cpp:function:: hpx::supervision::lifecycle_state hpx::supervision::query_state(hpx::launch::sync_policy, hpx::supervision::registry const& handle, hpx::error_code& ec = hpx::throws)
.. cpp:function:: hpx::future<hpx::supervision::lifecycle_state> hpx::supervision::query_state(hpx::supervision::registry const& handle, hpx::supervision::discovered_peer const& peer)
.. cpp:function:: hpx::supervision::lifecycle_state hpx::supervision::query_state(hpx::launch::sync_policy, hpx::supervision::registry const& handle, hpx::supervision::discovered_peer const& peer, hpx::error_code& ec = hpx::throws)

    The self variants resolve both locality and target to
    :hpx:func:`hpx::find_here() <hpx::find_here>` and query it on the local locality; the peer
    variants resolve both locality and target from ``peer.locality`` instead
    - ``handle`` is accepted only for overload resolution and symmetry with
    the self variants, and is otherwise unused in that case. Each overload
    is a thin forwarder over the corresponding raw-id :hpx:func:`query_state() <hpx::supervision::query_state>`
    overload in :ref:`modules_supervision`; see that module's reference for
    the fields of the returned :hpx:struct:`lifecycle_state <hpx::supervision::lifecycle_state>`, including the ``epoch``
    value useful for recovering the epoch a handle's locality was started
    at.

.. cpp:function:: hpx::future<hpx::supervision::publish_result> hpx::supervision::publish_event(hpx::supervision::registry const& handle, hpx::supervision::event ev, std::uint64_t epoch = 0)
.. cpp:function:: hpx::supervision::publish_result hpx::supervision::publish_event(hpx::launch::sync_policy, hpx::supervision::registry const& handle, hpx::supervision::event ev, std::uint64_t epoch = 0, hpx::error_code& ec = hpx::throws)

    Handle-based convenience overloads of :hpx:func:`hpx::supervision::publish_event <hpx::supervision::publish_event>`
    that resolve both locality and target to :hpx:func:`hpx::find_here() <hpx::find_here>` instead of
    requiring the caller to name them explicitly. Thin forwarders over the
    raw-id :hpx:func:`publish_event() <hpx::supervision::publish_event>` overloads in :ref:`modules_supervision`.
    There is no peer variant: a locality publishes lifecycle events only for
    itself, never on behalf of a peer.
    The default epoch value of 0 is only correct for a locality's very first
    publication after :hpx:func:`init() <hpx::supervision::init>`; once the target's real epoch has advanced,
    0 is stale. Callers publishing events after the initial one should first
    obtain the current epoch - e.g. via
    ``query_state(hpx::launch::sync, handle).epoch`` - and pass it explicitly.

.. _supervision_dispatch_registry_client:

Registry client
---------------

.. cpp:class:: hpx::supervision::registry

    A lightweight, self-supervising client handle for pairing with peer
    localities; mirrors a peer's lifecycle state locally via :hpx:func:`join() <hpx::supervision::registry::join>` and
    can itself be discovered by name in AGAS.

    .. cpp:function:: registry() = default

        Constructs an empty client that is not connected to any component.
        Does not create a server-side component.

    .. cpp:function:: explicit registry(hpx::id_type const& target_locality)

        Creates a new registry component on ``target_locality``.

    .. cpp:function:: explicit registry(std::string const& symbolic_name)

        Connects to an existing registry component registered under
        ``symbolic_name`` (see :hpx:func:`register_name() <hpx::supervision::registry::register_name>`).

    .. cpp:function:: registry(hpx::future<hpx::id_type>&& f)

        Implicit conversion from a future holding a component id.

    .. cpp:function:: hpx::future<hpx::supervision::joined_peer> join(hpx::id_type const& peer_locality) const
    .. cpp:function:: hpx::supervision::joined_peer join(hpx::launch::sync_policy, hpx::id_type const& peer_locality, hpx::error_code& ec = hpx::throws) const

        Joins a peer locality: creates (or reuses) local supervision state
        mirroring the peer's lifecycle. The returned ``joined_peer::target``
        is ``peer_locality`` itself (not a generated local id) and is what
        :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` colocates against. Joining a peer that is already
        fully joined returns the existing :hpx:struct:`joined_peer <hpx::supervision::joined_peer>` without seeding or
        registering observers again.

    .. cpp:function:: void leave(hpx::id_type const& peer_locality, hpx::future<hpx::supervision::joined_peer>&& f) const

        Attaches a fire-and-forget continuation to a pending :hpx:func:`join() <hpx::supervision::registry::join>`
        future that retracts the join once it settles. Used by
        :hpx:func:`fan_out_join() <hpx::supervision::fan_out_join>` for joins that did not complete within its
        timeout. Exceptions from the underlying :hpx:func:`join() <hpx::supervision::registry::join>` are swallowed.

    .. cpp:function:: hpx::future<std::vector<hpx::supervision::server::peer_snapshot>> snapshot_peers() const
    .. cpp:function:: std::vector<hpx::supervision::server::peer_snapshot> snapshot_peers(hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws) const

        Returns a point-in-time snapshot of all fully joined, non-evicting
        peers.

    .. cpp:function:: void evict_fenced(hpx::id_type const& peer_locality, std::uint64_t generation) const

        Removes a joined peer whose local supervision state was fenced by
        failure detection, keeping the terminal state as a tombstone so the
        peer stays fenced until it is joined again. ``generation`` is the
        ``peer_snapshot::generation`` of the entry to remove; the call is a
        no-op if that entry is gone, or the peer's state is no longer
        terminal. Fire-and-forget. If a lifecycle event of the peer is being
        mirrored, or was mirrored, while the call checks the terminal state,
        it does not remove anything; the failure-detection loop calls it again
        on its next sweep. It also checks the local state a second time before
        the removal, so a new epoch that changed the state before then, for
        instance one a registry that joined its own locality published
        directly, keeps the peer even if it was not mirrored yet. A new epoch
        that changes the state after that check, and is not being mirrored
        yet, ends as if it started right after the removal: it is not
        mirrored, and the peer has to be joined again, see the manual.
        If the terminal state is ``event::failed`` and the peer doesn't
        answer the unregistration of the observers either (the peer was
        lost), the call also unregisters the peer's registry name,
        fire-and-forget, since the lost peer cannot do that itself anymore.
        A fenced peer that answers is alive and keeps its name.

    .. cpp:function:: hpx::future<bool> register_name()
    .. cpp:function:: bool register_name(hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws)

        Registers this registry under :hpx:func:`registry_name() <hpx::supervision::registry_name>` for the
        locality hosting its component.

    .. cpp:function:: hpx::future<hpx::id_type> unregister_name() const
    .. cpp:function:: hpx::id_type unregister_name(hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws) const

    .. cpp:function:: hpx::id_type get_locality() const

        Returns the locality hosting this registry's component.

.. cpp:function:: std::string hpx::supervision::registry_name(std::uint32_t locality_id)

    Returns the AGAS symbol name the registry of the locality
    ``locality_id`` is registered under:
    ``/0/supervision_dispatch/registry/<locality_id>``. The leading ``/0/``
    makes AGAS keep all registry names on locality 0 instead of on the
    locality each registry lives on, so a name stays resolvable, and
    removable, after its locality was lost.

.. cpp:struct:: hpx::supervision::joined_peer

    Returned by :hpx:func:`registry::join() <hpx::supervision::registry::join>`. Holds ``target``, the peer's locality
    (the value passed to :hpx:func:`join() <hpx::supervision::registry::join>`), ``join_epoch``, the epoch the peer
    was joined at, and ``generation``, the registry entry the join holds (see
    ``peer_snapshot::generation``). ``generation`` is used by
    :hpx:func:`registry::leave() <hpx::supervision::registry::leave>` to release
    the join's reference on that very entry: the peer's epoch may have moved on
    since, while a later re-join of the same locality has a new entry. Note that
    ``joined_peer::join_epoch`` defaults to ``0``, while
    ``discovered_peer::join_epoch`` defaults to :hpx:var:`unjoined_epoch <hpx::supervision::unjoined_epoch>`.

.. cpp:struct:: hpx::supervision::server::peer_snapshot

    Plain-data view of a single joined peer: ``peer_locality``,
    ``join_epoch`` and ``generation``. ``generation`` identifies the registry
    entry itself, a peer that is left and joined again gets a new one even if
    its ``join_epoch`` is the same.

.. _supervision_dispatch_fenced_dispatch:

Fenced dispatch
---------------

.. cpp:function:: template <typename Action, typename... Ts> decltype(auto) hpx::supervision::dispatch_work(hpx::id_type const& target, std::uint64_t epoch, Ts&&... ts)

    Dispatches ``Action`` to ``target`` under supervision fencing. Performs a
    cheap, non-authoritative admission check on the caller's locality to
    short-circuit an already-known-fenced target, then dispatches to the
    target's own locality (via :hpx:func:`hpx::colocated <hpx::colocated>`) where an authoritative
    re-check against the same latch consulted by
    :hpx:func:`hpx::supervision::check_admission` runs immediately before the
    wrapped action executes, on the same thread, closing the
    admission/invocation race. See
    :doc:`/manual/supervision_dispatch` for the full client-side-filtering
    versus fenced-admission narrative and worked examples.

    :returns: A future holding the result of the dispatched action. If
              either admission check rejects the call, the future becomes
              exceptional with ``hpx::error::target_fenced`` (surfacing at
              ``get()``), and the wrapped action is not invoked.
              :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` itself does not throw for a fenced target.

    The caller checks the locality ``target``'s id names. The id of a
    component that supports migration doesn't say where it lives: it names
    the locality that created it, or the home given to
    :hpx:func:`hpx::named_target`. For such a target the caller's check is
    left out, and only the authoritative one is made, on the locality
    :hpx:func:`hpx::colocated <hpx::colocated>` resolves it to. If that locality is lost, nothing
    fences the call: the returned future gets another error once the loss is
    noticed, or may not become ready at all, so wait for it with a timeout,
    for instance with :hpx:func:`hpx::wait_or_handle_timeout`.

.. cpp:function:: template <typename Action, typename... Ts> decltype(auto) hpx::supervision::dispatch_work(Action, hpx::id_type const& target, std::uint64_t epoch, Ts&&... ts)

    Same as above, with the action passed as an instance instead of a
    template argument. Constrained to ``hpx::traits::is_action_v<Action>``.

.. cpp:function:: template <typename Action, typename... Ts> decltype(auto) hpx::supervision::dispatch_work(Action, hpx::supervision::discovered_peer const& peer, Ts&&... ts)

    Dispatches against a peer returned by :hpx:func:`fan_out_join() <hpx::supervision::fan_out_join>` or
    :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>`; forwards to
    ``dispatch_work<Action>(peer.locality, peer.join_epoch, ts...)``. A peer
    whose ``join_epoch`` is still :hpx:var:`unjoined_epoch <hpx::supervision::unjoined_epoch>` (e.g. one returned by
    :hpx:func:`discover_peers() <hpx::supervision::discover_peers>` alone) is rejected up front with the same
    ``target_fenced`` exceptional future.

.. cpp:function:: template <std::meta::info F, typename... Ts> decltype(auto) hpx::supervision::dispatch_work(hpx::id_type const& target, std::uint64_t epoch, Ts&&... ts)
.. cpp:function:: template <std::meta::info F, typename... Ts> decltype(auto) hpx::supervision::dispatch_work(hpx::supervision::discovered_peer const& peer, Ts&&... ts)

    Reflection-based overloads, available only when
    ``HPX_HAVE_CXX26_REFLECTION`` is defined. ``F`` is a reflection of a
    namespace-scope free function (``^^fn``); these forward to the
    corresponding overloads above with
    ``hpx::actions::reflect_action<F>`` as the action.

.. cpp:function:: template <typename Action, typename IdType, typename Epoch, typename... Ts> decltype(auto) hpx::supervision::invoke_fenced_action(Action act, IdType target, Epoch const epoch, Ts... ts)

    The body that runs on the target's locality once :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` has
    dispatched. Performs the authoritative :hpx:func:`check_admission() <hpx::supervision::check_admission>` re-check
    and, if admitted, invokes ``act`` via :hpx:func:`hpx::sync <hpx::sync>` with ``target`` and
    ``ts...`` (``epoch`` is not forwarded).

    :throws: :hpx:class:`hpx::exception <hpx::exception>` with ``hpx::error::target_fenced`` if the
             target has latched a terminal event for ``epoch`` or has moved on
             to a newer epoch; ``act`` is not invoked in that case. The caller of :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>`
             sees this as the exceptional state of the returned future.

.. cpp:struct:: template <typename Action, typename IdType, typename Epoch, typename... Ts> hpx::supervision::fenced_action

    HPX action wrapper for ``invoke_fenced_action<Action, IdType, Epoch,
    Ts...>``, dispatched by ``dispatch_work()`` via ``hpx::colocated``.

.. cpp:struct:: template <typename Action> hpx::supervision::make_fenced_action

    Type trait yielding the :hpx:struct:`fenced_action <hpx::supervision::fenced_action>` specialization for ``Action``,
    with ``IdType`` fixed to :hpx:class:`hpx::id_type <hpx::id_type>`, ``Epoch`` to
    ``std::uint64_t``, and the remaining arguments taken from
    ``Action::arguments_type``. Constrained to
    ``hpx::traits::is_action_v<Action>``. ``make_fenced_action_t<Action>``
    is shorthand for ``make_fenced_action<Action>::type``.

Fenced action registration macros
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Defined in ``hpx/supervision_dispatch/macros.hpp`` (also included by
``hpx/supervision_dispatch/dispatch_work.hpp`` and
``hpx/supervision_dispatch.hpp``). Each macro accepts either one argument
(``action``) when ``action`` is a plain identifier, or two arguments
(``action, actionname``) when ``action`` is namespace-qualified or a template
specialization. Template specializations containing commas (e.g. ``act<A, B>``)
must be aliased to a comma-free type alias first.

.. c:macro:: HPX_REGISTER_FENCED_ACTION_DECLARATION(...)

    Forward-declares the ``make_fenced_action_t<action>`` wrapper at global
    namespace scope. Must be visible in all translation units that register or
    dispatch the fenced action.

.. c:macro:: HPX_REGISTER_FENCED_ACTION(...)

    Instantiates and registers the ``make_fenced_action_t<action>`` wrapper
    once per executable at global namespace scope for actions that may be
    received via ``hpx::supervision::dispatch_work()``.

.. c:macro:: HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(...)

    Convenience macro equivalent to ``HPX_REGISTER_ACTION_DECLARATION(__VA_ARGS__)``
    followed by ``HPX_REGISTER_FENCED_ACTION_DECLARATION(__VA_ARGS__)``.

.. c:macro:: HPX_REGISTER_ACTION_AND_FENCED(...)

    Convenience macro equivalent to ``HPX_REGISTER_ACTION(__VA_ARGS__)``
    followed by ``HPX_REGISTER_FENCED_ACTION(__VA_ARGS__)``.

.. _supervision_dispatch_testing_support:

Testing support
---------------

The following are declared in ``hpx/supervision_dispatch/testing.hpp`` and are
**not** part of the stable public dispatch API; they exist solely to make
unit tests for this module deterministic:

.. cpp:function:: std::vector<hpx::supervision::server::peer_snapshot> hpx::supervision::testing::local_snapshot_peers()
.. cpp:function:: void hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(hpx::chrono::steady_duration const& timeout)
.. cpp:function:: hpx::id_type hpx::supervision::testing::last_join_locality()
.. cpp:function:: void hpx::supervision::testing::suspend_heartbeat_for_testing()
.. cpp:function:: bool hpx::supervision::testing::failure_detection_sweep_in_flight_for_testing()
.. cpp:function:: void hpx::supervision::testing::stop_background_loops()
.. cpp:function:: void hpx::supervision::testing::set_evict_fenced_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: void hpx::supervision::testing::set_lifecycle_mirror_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: void hpx::supervision::testing::set_evict_peer_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: void hpx::supervision::testing::set_lifecycle_observer_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: void hpx::supervision::testing::set_evict_peer_wait_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: void hpx::supervision::testing::set_join_hook_for_testing(hpx::function<void()> hook)
.. cpp:function:: std::size_t hpx::supervision::testing::evict_peers_waiting_for_mirrors_for_testing()

See the :ref:`API reference <modules_supervision_dispatch_api>` of this
module for more details, and :ref:`modules_supervision` for the underlying
lifecycle event, admission, and dispatch-outcome semantics this module
builds on.
