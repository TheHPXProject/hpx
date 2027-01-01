..
    Copyright (c) 2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _supervision_dispatch:

====================
Supervision dispatch
====================

The supervision dispatch component (``hpx::supervision``, built on top
of the :ref:`modules_supervision` module) lets a locality discover its peers,
detect when one of them has gone silent, and safely stop dispatching work to a
peer that has latched a terminal lifecycle event - all without every caller
needing to make an authoritative, synchronous round-trip for every dispatch.

This page describes the initialization and shutdown ordering applications must
follow, the one-shot nature of peer discovery, the distinction between the
locally cached peer state and the registry's authoritative state, and how that
distinction shows up in the two-tier admission check used by fenced dispatch.
For the detailed semantics of individual lifecycle events, :hpx:func:`check_admission <hpx::supervision::check_admission>`,
and :hpx:enum:`dispatch_outcome <hpx::supervision::dispatch_outcome>` values, see :ref:`modules_supervision`; this page does
not repeat that reference material. For the API reference of the
dispatch-specific types and functions this component introduces -
:hpx:class:`registry <hpx::supervision::registry>`, :hpx:func:`discover_and_join <hpx::supervision::discover_and_join>`, and
:hpx:func:`dispatch_work <hpx::supervision::dispatch_work>` - see :ref:`modules_supervision_dispatch`.

Initialization and shutdown ordering
=====================================

Supervision dispatch is brought up with a single call to
:hpx:func:`hpx::supervision::init` and torn down with a single call to
:hpx:func:`hpx::supervision::finalize`:

.. code-block:: c++

    #include <hpx/supervision_dispatch.hpp>

    // Blocking, one-shot startup for this locality.
    hpx::supervision::init(hpx::launch::sync);

    // ... application runs, dispatching fenced work to peers ...

    // Cooperative, one-shot shutdown for this locality.
    hpx::supervision::finalize();

:hpx:func:`init() <hpx::supervision::init>` performs, in order:

#. Creation of a local :hpx:class:`registry <hpx::supervision::registry>` component for this locality.
#. Publication of ``event::started`` on the locality - *before* the
   component's symbol name is registered with AGAS, so that no peer can
   discover and join a not-yet-started locality.
#. Registration of the symbol name,
   ``/0/supervision_dispatch/registry/<locality id>`` (see
   :hpx:func:`registry_name() <hpx::supervision::registry_name>`). All registry names are kept by locality 0,
   which hosts the AGAS root, rather than by the locality the registry lives
   on, so the names of lost localities stay resolvable and can be removed.
   A name still bound to the registry of an earlier cycle, whose
   :hpx:func:`finalize() <hpx::supervision::finalize>` couldn't unregister it
   (e.g. because locality 0 couldn't be reached then), is stale: it is
   replaced by the new registry.
#. A single :hpx:func:`hpx::supervision::discover_and_join` pass that joins
   every peer registry discovered and joined within ``discovery_timeout``,
   on the localities its discovery policy selects (all remote localities by
   default, see :ref:`supervision_dispatch_discovery_policy`).
   Its result is a list of :hpx:struct:`discovered_peer <hpx::supervision::discovered_peer>` (the peer's locality paired
   with the ``join_epoch`` its :hpx:func:`join() <hpx::supervision::registry::join>` call returned); peers that time out
   during discovery or during their :hpx:func:`join() <hpx::supervision::registry::join>` call are omitted from that
   list entirely rather than leaving a gap in it. Peers that did join stay in
   the result even if the final visibility poll runs out of time before
   :hpx:func:`snapshot_peers() <hpx::supervision::registry::snapshot_peers>` reflects them.
#. Once the runtime is active, an announcement to every peer the
   discovery pass joined, so that those asking for it join this locality in
   turn (see :ref:`supervision_dispatch_auto_join`).

:hpx:func:`init() <hpx::supervision::init>` is idempotent: calling it while already active is a no-op, and
concurrent callers attach to a single in-flight initialization rather than
racing to create duplicate registries. :hpx:func:`finalize() <hpx::supervision::finalize>` mirrors this
ordering in reverse - it publishes ``event::completed`` for the local
locality, unregisters the symbol name, and releases the :hpx:class:`registry <hpx::supervision::registry>` component -
and is always safe to call speculatively (e.g. during shutdown) even if :hpx:func:`init() <hpx::supervision::init>`
was never called, since it is a no-op unless the runtime is currently active.
:hpx:func:`finalize() <hpx::supervision::finalize>` records
``event::completed`` before it goes on, and waits for the observers of the
locality to get it at most one heartbeat interval (a fourth of the
failure-detection timeout): an observer that doesn't answer (its
locality may have died without its connection reporting an error) doesn't hold
up the leave, the delivery goes on in the background until the runtime shuts
down. The observers on one
locality are notified one after the other, so such an observer still delays
the others on its locality, in the background. The peers supervising the locality latch ``completed`` in
its shadow, stop probing it, and pass it on to the observers of the shadow
(see "Ongoing synchronization" below).

Applications should treat :hpx:func:`init() <hpx::supervision::init>`/:hpx:func:`finalize() <hpx::supervision::finalize>` as a matched pair around
the portion of the program that performs supervised, fenced dispatch, and
should not assume any lifecycle event is visible to peers before :hpx:func:`init() <hpx::supervision::init>`'s
future (or synchronous call) has completed.

Calling :hpx:func:`init() <hpx::supervision::init>` again after it has already succeeded is a documented
no-op: it returns an already-ready future without repeating any of the
steps above, and in particular does **not** re-run :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>`.
Peers that started, or otherwise became discoverable, after the first
:hpx:func:`init() <hpx::supervision::init>` call completed are *not* retroactively added to the registry by a
second call -- the one-shot discovery behavior described below applies
equally to repeated :hpx:func:`init() <hpx::supervision::init>` calls, not just the first one. To pick up such
a peer, join it explicitly via :hpx:func:`registry::join() <hpx::supervision::registry::join>`, or let :hpx:func:`init() <hpx::supervision::init>` join such peers
automatically (see :ref:`supervision_dispatch_auto_join`). Calling :hpx:func:`init() <hpx::supervision::init>` while
a previous call is still in progress attaches to that same in-flight
initialization rather than starting a second one; calling it while
:hpx:func:`finalize() <hpx::supervision::finalize>` is concurrently in progress fails immediately with
``hpx::error::invalid_status`` rather than queuing behind it.

.. _supervision_dispatch_discovery_policy:

Choosing the localities to discover
-----------------------------------

:hpx:func:`init() <hpx::supervision::init>` takes its parameters as an
:hpx:struct:`init_params <hpx::supervision::init_params>`, modeled after
``hpx::init_params``: every member has a default, so a caller names only the
ones it changes. ``init_params::discovery`` is a
:hpx:class:`discovery_policy <hpx::supervision::discovery_policy>` selecting
the localities the discovery pass looks at:

- ``discovery_policy::all()`` (the default): every remote locality, which is
  what :hpx:func:`init() <hpx::supervision::init>` always did.
- ``discovery_policy::none()``: no locality: the discovery pass looks up
  nobody and doesn't wait for any peer (:hpx:func:`init()
  <hpx::supervision::init>` still creates and registers its own registry).
  With ``init_params::auto_join``, the peers that announce themselves while
  :hpx:func:`init() <hpx::supervision::init>` runs are still joined, see
  below.
- ``discovery_policy::only(localities)``: only the given localities.

A locality started while the application runs (e.g. with
``hpx::components::process::launch_connecting_locality()``) usually needs to
supervise only the locality that started it. Discovering just that one, its
:hpx:func:`init() <hpx::supervision::init>` neither waits for nor joins the registries of the other localities:

.. code-block:: c++

    // on a locality started later
    hpx::supervision::init(hpx::launch::sync,
        {.discovery = hpx::supervision::discovery_policy::only(
             {hpx::find_root_locality()})});

The overloads taking just a ``discovery_timeout`` stay as they were; they
discover all remote localities. The policy can be passed to
:hpx:func:`discover_peers() <hpx::supervision::discover_peers>` and
:hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` as
well.

Whatever the policy, a discovery pass never looks at its own locality, and
skips the localities known to be lost: those whose local supervision state
latched ``event::failed``, because failure detection fenced them, or because
they reported the failure themselves, and whose registry name is not
registered. A lost locality never registers its registry name again, so waiting
for it would only hold the pass for its whole timeout. A locality whose state
latched ``event::failed``, but whose name is registered (it was fenced while
still alive, or it was initialized again since), is looked at as any other. A
join that creates the locality's entry in the registry seeds its state anew,
which clears the latched state. A join that finds the entry still in place
(the locality was fenced, but not evicted yet) reuses it: it returns that
entry's join epoch and leaves the latched state as it is, until the eviction
removed the entry and a later join creates a new one.

:hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` looks up every selected locality's registry and joins it
as soon as its own name resolved, it doesn't wait for the names of the others
first. A slow locality (one that runs :hpx:func:`init() <hpx::supervision::init>` late, or never) or one that died
but isn't known to be lost yet therefore doesn't delay the joins of the
others: a joined locality's lifecycle events are mirrored as soon as its join
completed. It holds the pass itself, which returns once all localities are
joined or its timeout is used up, and with it everything that waits for the
pass: the failure detection and heartbeat loops of
:hpx:func:`init() <hpx::supervision::init>` start only once its discovery
pass returned. Until then, :hpx:func:`init() <hpx::supervision::init>`
republishes ``event::started`` at the heartbeat interval: the locality's
registry name is registered before the pass, so peers may join it and watch
it with their failure detection meanwhile, and a pass longer than their
detection window must not look like silence to them. A locality whose name
has not resolved within the first half of the timeout is given up, so that
the joins of the others still have the second half.

.. _supervision_dispatch_auto_join:

Joining localities that show up later
-------------------------------------

Every locality announces itself once its :hpx:func:`init() <hpx::supervision::init>` succeeded, to the peers its
discovery pass joined: its registry is registered then, and its supervision
runtime is active. A locality whose :hpx:func:`init() <hpx::supervision::init>` set ``init_params::auto_join``
joins the peers announcing themselves to it, until :hpx:func:`finalize() <hpx::supervision::finalize>`. So
a locality started while the application runs, and discovering locality 0,
is joined by locality 0 right after its :hpx:func:`init() <hpx::supervision::init>`, if locality 0 asked for it,
without locality 0 waiting for its registry name:

.. code-block:: c++

    // on locality 0: supervise the localities started later as well
    hpx::supervision::init(hpx::launch::sync, {.auto_join = true});

    // start a locality, which then runs init(), discovering only locality 0
    // (see above); locality 0 joins it once that init() succeeded
    auto worker = hpx::components::process::launch_connecting_locality(exe);

The same holds for a locality whose registry the discovery pass of
:hpx:func:`init() <hpx::supervision::init>` did not find in time, as long as that locality's own discovery pass
finds this one. Announcements arriving while a locality is still initializing
are joined once its :hpx:func:`init() <hpx::supervision::init>` succeeded. Each automatic join belongs to the
:hpx:func:`init() <hpx::supervision::init>`/:hpx:func:`finalize() <hpx::supervision::finalize>` cycle that accepted the announcement: a join still in
flight when that cycle ends is withdrawn from the registry that issued it,
also if a new cycle started meanwhile, and the new cycle never joins a peer
that announced itself to the old one. A locality that discovers nobody
(``discovery_policy::none()``) announces itself to nobody.

HPX has no notification for a locality that connects to the application. The
alternative to the announcements, polling the list of localities
(``hpx::find_remote_localities()``) and looking up the registry name of every
new one, would send requests to a locality that may still be starting up. The
announcements come from the new locality itself, once it is up, and only go
to localities known to be up: their registries were just joined.

The join happens in the background. To learn when it has happened, for
instance to report a new locality as supervised only once it is, call
:hpx:func:`registry::join() <hpx::supervision::registry::join>` for that locality. A locality that is joined
already, or is being joined, is not joined again: the call returns the
``joined_peer`` of that join, with the join epoch an observer needs. A join
that succeeded doesn't guarantee that the locality is still supervised: one
that reported a terminal event while the join registered its observers may be
evicted already when the join returns. The observer registered with the join
epoch learns of that event:

.. code-block:: c++

    // the registry returned by init() on locality 0, and the id of the
    // locality that was started
    hpx::supervision::joined_peer const joined =
        registry.join(new_locality).get();
    // registered on new_locality itself, where its lifecycle events are
    // published; blocks until it is registered
    hpx::supervision::register_observer(hpx::launch::sync, new_locality,
        new_locality, callback, joined.join_epoch);

Each ``join()`` holds a reference to the locality's entry in the registry, and
each :hpx:func:`registry::leave() <hpx::supervision::registry::leave>`, given
what its ``join()`` returned, releases one. The locality is left once the last
reference is released, so a ``leave()`` by one party never removes a join of
another. A ``leave()`` finds the entry by the generation the ``join()``
returned, so it releases the reference also after the locality started a new
lifecycle, at a newer epoch:

.. code-block:: c++

    // once the application is done with the locality
    registry.leave(new_locality, joined).get();

Several registries on one locality share the state it mirrors for a peer. That
state is removed only when the last of them has left the peer.

``auto_join`` is off by default: it makes a locality supervise, and so
possibly fence, localities it did not supervise before, which existing
applications may not expect. The announcements are always sent; a locality
that did not set ``auto_join`` ignores them.

What is a target, and how is it introduced
=============================================

A "target" is nothing more than an :hpx:class:`hpx::id_type <hpx::id_type>` - the id of any locality or
component whose lifecycle should be tracked. It is not a distinct kind of
object, and there is no separate handle or wrapper type: the same id you'd
use to invoke an action on a component is what you pass as ``target`` to
:hpx:func:`publish_event() <hpx::supervision::publish_event>`, :hpx:func:`check_admission() <hpx::supervision::check_admission>`, :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>`, and the rest
of the supervision API.

Because :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` resolves ``target`` via :hpx:func:`hpx::colocated() <hpx::colocated>` to
find the locality to dispatch to, a target must also be independently
resolvable by AGAS to some locality - this is a separate requirement from
having recorded supervision state, and it is not something supervision
dispatch itself grants. Any id obtained the ordinary way (creating a
component, :hpx:func:`hpx::find_here() <hpx::find_here>`, a symbolic-name lookup, a peer's joined
registry id) already satisfies this. If a target id can no longer be
resolved to a locality - for instance, because the underlying component was
already destroyed and unregistered - :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` fails when
:hpx:func:`hpx::colocated() <hpx::colocated>` cannot resolve it, *before* either admission check
runs; this is a distinct failure mode from ``hpx::error::target_fenced`` and
is not something publishing ``event::started`` can paper over.

In practice, two kinds of ids show up as targets in this component:

- The registry id of peer localities, once joined via
  :hpx:func:`hpx::supervision::registry::join` - these are the targets whose
  shadow state feeds :hpx:func:`registry::snapshot_peers() <hpx::supervision::registry::snapshot_peers>` and local admission
  filtering.
- The ids of individual localities/components that fenced work is dispatched
  against via :hpx:func:`hpx::supervision::dispatch_work`
  (``dispatch_work(target, epoch, ...)``) - these need not be peers'
  localities at all; any component id can be dispatched to. Its dispatch is
  fenced by the lifecycle state of the locality hosting it, not by lifecycle
  events published for the component itself (see "Epochs and when to change
  them" below).

Unlike joining a peer registry, there is no explicit "register this target"
call for the underlying supervision manager. A target is introduced
implicitly, purely as a side effect of publishing its first event: the
supervision manager tracks targets in a map keyed by id, and a lookup miss is
treated as "this target has never been seen," with an implicit current epoch
of ``0`` and a default event of ``unknown``. The lifecycle-transition
validation then requires that the *first* event ever published for a target
open with ``started`` - publishing anything else for a target with no prior
recorded state is rejected as an invalid transition. Put simply:

.. code-block:: c++

    // Introduces `some_actor` as a tracked target under epoch 0. This is the
    // only step required - no prior registration call exists.
    hpx::supervision::publish_event(some_actor, hpx::supervision::event::started, 0);

    // From this point on, `some_actor` has recorded state: query_state() and
    // check_admission() against it now reflect that state rather than
    // "unknown." dispatch_work() to it checks the state of the locality
    // hosting it, which is `some_actor` itself only if it is a locality.

Before a target's first ``started`` publication, it has no recorded state at
all: :hpx:func:`query_state() <hpx::supervision::query_state>` reports it as ``unknown`` rather than as any specific
lifecycle stage, and :hpx:func:`check_admission() <hpx::supervision::check_admission>` for an epoch-0, never-published
target behaves as admitting (there is nothing latched to fence against yet).
Once introduced, a target's tracked state persists on the supervision manager
that owns it until either it reaches a terminal event that is superseded by a
higher epoch (see "Epochs and when to change them" below), or it is
explicitly forgotten via :hpx:func:`remove_target() <hpx::supervision::remove_target>` - typically done by callers
that know a given id will never be queried or observed again locally, e.g.
after a failed registration attempt or once a peer has been evicted from the
registry, to avoid accumulating unbounded per-target state.

Removing a target
-----------------

:hpx:func:`hpx::supervision::remove_target` is the counterpart to
introducing a target: it unconditionally erases whatever supervision state
is locally recorded for a target id, on a single locality.

.. code-block:: c++

    // Synchronous version, target on a possibly remote locality:
    hpx::supervision::remove_target(hpx::launch::sync, locality, target);

See :ref:`modules_supervision` for the full semantics of :hpx:func:`remove_target <hpx::supervision::remove_target>`,
and :ref:`modules_supervision_dispatch` for this component's own API
reference.

A few points worth calling out:

- **It is a forget operation, not a lifecycle event.** It erases the
  target's tracked state (epoch, current event, sequence number) and any
  observers still registered for it, without publishing an event of any
  kind. This is different from a target reaching a terminal event --
  removal discards history rather than recording an outcome.
- **It is local only.** Removal only clears state held on the given
  ``locality`` (or the calling locality, for the local-only overload). It
  does not touch ``target``'s state on any other locality, and it does not
  affect AGAS registration or symbolic names for that id.
- **It is safe to call on a target with no recorded state.** This is a
  documented no-op rather than an error, so callers do not need to first
  check whether a target was ever introduced before removing it.
- **Republishing afterward reintroduces the target from scratch.** After
  removal, publishing ``event::started`` for the same id behaves exactly as
  if the id had never been seen before - epoch resets to whatever the new
  ``started`` publication specifies.
- **Safe to call from within the target's own observer callback.** Calling
  :hpx:func:`remove_target() <hpx::supervision::remove_target>` on ``target`` from inside one of ``target``'s own
  observer callbacks is supported and does not deadlock.

Removing a target is the natural cleanup step once it is known to be
permanently done with - for example, once a peer has been evicted from the
registry, or once a fenced target has reached a terminal event and will not
be reincarnated under a new epoch - so that per-target state does not
accumulate indefinitely over the lifetime of a long-running application.

Application-visible state machines
====================================

Applications observe two distinct, overlapping state machines.

Per-locality dispatcher lifecycle
---------------------------------

Tracked once per locality (``dispatch_api.cpp``), driven by :hpx:func:`init() <hpx::supervision::init>`/
:hpx:func:`finalize() <hpx::supervision::finalize>`:

.. code-block:: text

    uninitialized -> initializing -> active -> finalizing -> uninitialized

- ``uninitialized``: no local registry exist.
- ``initializing``: registry creation, ``event::started``
  publication, symbol registration, and the one-shot :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>`
  pass are in progress. Concurrent callers attach to the same in-flight
  initialization rather than racing.
- ``active``: heartbeat and failure-detection background tasks are running.
- ``finalizing``: background tasks are being stopped, ``event::completed`` is
  published, and the symbol name is being unregistered before component
  release.

:hpx:func:`init() <hpx::supervision::init>`/:hpx:func:`finalize() <hpx::supervision::finalize>` are idempotent no-ops when already in the target
state. A failure during ``initializing`` unregisters any names already
registered and returns to ``uninitialized`` rather than leaving the locality
stuck mid-transition.

Per-target lifecycle event
--------------------------

Reported by an actor about itself (:hpx:enum:`hpx::supervision::event <hpx::supervision::event>`), tracked per
epoch and mirrored into peer shadows:

.. code-block:: text

    unknown -> started -> running -> suspending -> completed
                        \-> failed
                        \-> losing_locality -> running
                                            \-> completed
                                            \-> failed

``completed`` and ``failed`` are terminal: once published for a target/epoch,
later terminal publications for that same target/epoch are rejected as
already-terminal, and publications carrying a lower epoch are rejected as
stale. ``losing_locality`` is a non-terminal warning that the hosting locality
may become unavailable. Failure detection publishes it into the shadow of a
peer that has missed two heartbeat intervals, or that a parcelport has lost, as
a suspicion (see "Suspicion before the fence" below): the peer's next heartbeat
clears it again (``running``), a suspected peer may still leave normally
(``completed``), and one that stays silent is fenced (``failed``).

How they interact
-----------------

The dispatcher-lifecycle state machine governs whether *this locality* can
participate at all. The per-target event state machine governs whether *a
specific peer* remains eligible for fenced dispatch. Failure detection moves
a peer's locally cached shadow toward ``failed`` only when a timeout on
:hpx:func:`await_terminal <hpx::supervision::await_terminal>` coincides with an unchanged event sequence number - a
timeout alone is not sufficient, since the peer may simply still be
``running``. This local ``failed`` marking never touches the peer's own
authoritative state; it only affects what this locality's client-side
filtering sees, per the shadow/authoritative distinction above.

Heartbeats: distinguishing idle from dead
=========================================

While a locality is ``active`` (see "Application-visible state machines"
above), a background heartbeat task runs alongside the failure-detection
loop. Its job is narrow but essential: periodically republish
``event::running`` against the locality, purely to keep
that localty's event sequence number and timestamp advancing even when the
application itself has nothing new to report.

Why this is needed
---------------------

Failure detection works by calling :hpx:func:`await_terminal() <hpx::supervision::await_terminal>` with a timeout
against each joined peer's shadow. On its own, a bare timeout on that call is
ambiguous: it fires identically whether the peer has crashed, or the peer is
simply alive and quietly idle -- ``running`` is a stable state that can
legitimately persist for a long time with no events published at all. Without
some independent signal of liveness, failure detection would have no way to
tell these two situations apart, and would either fence peers that are
perfectly healthy but quiet, or fail to fence peers that have genuinely died.

The heartbeat resolves this by giving every alive peer a steady, low-cost
source of forward progress -- its event sequence number -- independent of
whatever the application is actually doing. This lets
``peer_is_alive_but_silent()`` compare a peer's sequence number immediately
before and after an :hpx:func:`await_terminal() <hpx::supervision::await_terminal>` timeout:

- If the sequence number **advanced** during the timeout window, the peer's
  heartbeat kept running, so the peer is alive but simply not reporting a
  terminal event - no action is taken.
- If the sequence number **did not change**, the peer's own heartbeat task
  has itself gone silent, which is treated as genuine evidence of a stall,
  and the failure-detection loop fences the peer locally by publishing
  ``event::failed`` against its shadow (never against the peer's own,
  remote, authoritative state - see "Shadow state versus the authoritative
  registry" above). Calls to that peer that still wait for a result at this
  point, supervised or not, fail with
  ``hpx::error::locality_was_disconnected``, as a crashed peer will never
  send it. If the peer is alive after all, its late results are dropped.
  This doesn't cover ``hpx::async_continue``, nor calls to an object
  that supports migration if the caller didn't know the object's current
  locality when it made the call: these may still wait forever.

Suspicion before the fence
--------------------------

Fencing a peer takes about two poll timeouts of silence, so that a slow
peer is not fenced by mistake. Observers that would rather know earlier that
something is wrong with a peer get a suspicion first: once nothing has been
mirrored into a peer's shadow for two heartbeat intervals (one missed interval
is not enough, a heartbeat often arrives a little late), failure detection
publishes ``event::losing_locality`` into the shadow. Only a peer whose
shadow is ``running`` (or ``suspending``) is suspected: its heartbeat
publishes ``running``, which clears the suspicion. The observers of the
shadow (see "Ongoing synchronization" below) are told in the background, in
order with the other changes of the shadow, and get the way out of the
suspicion as well:

- the peer's next heartbeat in the same epoch clears it
  (``losing_locality -> running``);
- a suspected peer may still leave normally
  (``losing_locality -> completed``);
- a peer that stays silent is fenced as before (``losing_locality ->
  failed``), the suspicion doesn't change when: failure detection doesn't
  take the suspicion it published itself for a sign of life.

A peer that is still initializing (its shadow is ``started``) is not
suspected: it pulses ``started``, which can't follow ``losing_locality``. If
it stops pulsing, it is fenced without a suspicion first.

A parcelport that notices by itself that it has lost a peer (e.g. by a heartbeat
of its transport) tells failure detection. The peer is then suspected at once,
and fenced after about one poll timeout of silence from then on instead of two:
the parcelport has found it unresponsive as well. A peer that is still alive
clears the suspicion with its next heartbeat, and isn't fenced.

A known limit: failure detection decides on the suspicion with the shadow as
it reads it right before the publication, but the supervision manager has no
conditional publication, so a heartbeat that is mirrored between that read
and the publication of the suspicion is overwritten by it. The
observers then see the peer suspected although it just sent a heartbeat,
until its next heartbeat clears the suspicion again (one heartbeat interval
later). Failure detection itself is not misled: it counts the heartbeat as a
sign of life all the same.

A suspected peer is still admitted (:hpx:func:`check_admission()
<hpx::supervision::check_admission>` refuses terminal states only): it may
only be late. It is up to the observers whether they stop handing it new work
early.

Operational properties
----------------------

- **Best-effort.** A failed heartbeat publication attempt does not stop or
  crash the loop; it is simply retried on the next interval.
- **Fixed interval, tied to detection timing.** The heartbeat republishes at
  a fourth of the failure-detection poll timeout, so that under
  normal conditions several heartbeats land within any single detection
  window -- making a missed heartbeat a meaningful signal rather than noise
  from timing jitter.
- **Started and stopped in lockstep with failure detection.** Both
  background tasks are started together, immediately after the one-shot
  :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` pass inside :hpx:func:`init() <hpx::supervision::init>`, and both are signaled to
  stop and joined together during :hpx:func:`finalize() <hpx::supervision::finalize>`, before ``event::completed``
  is published and either symbol name is unregistered.
- **Repairs the registry name.** Each heartbeat also looks up this
  locality's own registry name (one AGAS lookup, answered by locality 0) and
  binds it to the registry again if a locality that fenced this one removed
  it (see "Ongoing synchronization" below). The lookup runs on a thread of
  its own, so it never delays the heartbeat itself, and a heartbeat skips it
  while the previous one is still running. A name bound to anything else is
  left alone, and :hpx:func:`finalize() <hpx::supervision::finalize>` waits
  for a running lookup before it unregisters the name, so the name is never
  bound again after that.
- **Entirely internal.** Applications do not start, stop, or configure the
  heartbeat directly, and do not need to publish any events themselves to
  keep it running -- it is a side effect of calling :hpx:func:`init() <hpx::supervision::init>`, and requires
  no ongoing application action beyond staying inside the
  :hpx:func:`init() <hpx::supervision::init>`/:hpx:func:`finalize() <hpx::supervision::finalize>` bracket.

In short, the heartbeat is what makes failure detection's timeout-based
stall check meaningful at all: without it, a timeout by itself would not be
able to distinguish "no news" from "no pulse."

This is also why fenced dispatch depends on the heartbeat working correctly,
not just on failure detection running. :hpx:func:`check_admission() <hpx::supervision::check_admission>` - whether
called as the caller's local, non-authoritative early-out or as the target's
own authoritative re-check inside :hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>` - ultimately
answers "is this target still available" by consulting whatever lifecycle
state has been latched for it, which for peers is only ever updated to
``failed`` once failure detection has genuine evidence of a stall. Without
the heartbeat, that evidence would not exist: a silent-but-alive peer and a
genuinely dead one would look identical to :hpx:func:`await_terminal() <hpx::supervision::await_terminal>`, and
admission would have no reliable basis for deciding whether it is safe to
keep dispatching work to that locality. In short, the heartbeat is not just
an internal detail of failure detection - it is what makes the fencing
decisions applications rely on throughout this page trustworthy in the first
place.

Losing the root locality
========================

Locality 0 is special: it hosts the AGAS root (and usually the console), so
no other locality can do anything useful once it is gone. Yet nothing in the
runtime tells the other localities that it is gone, and their shutdown
(``hpx::finalize()``, ``hpx::disconnect()``) would only wait for it. Without
help, a locality whose locality 0 died just hangs, or has to call
locality 0 every so often and end itself if no answer comes.

(This is about a locality that runs. One that is still starting is ended by
``hpx.startup_timeout`` instead, see :ref:`the settings of HPX <ini_hpx>`.)

Supervision notices it instead, with the heartbeats and time limits it has
anyway. A locality other than locality 0 that has joined locality 0 (with
:hpx:func:`init() <hpx::supervision::init>` while locality 0 is supervised, or an explicit :hpx:func:`registry::join() <hpx::supervision::registry::join>`)
watches it with its failure detection as every other peer. Once it fences
locality 0 (locality 0's heartbeats stopped arriving, or it could not be
reached several times in a row), it makes the calls still waiting for a
reply from there fail with ``hpx::error::locality_was_disconnected`` (they
complete on HPX threads of their own, possibly while the handler below
already runs; as for every other fenced peer, this doesn't cover
``hpx::async_continue``, nor calls to an object that supports migration
whose current locality the caller didn't know, which may still wait
forever), and then:

- calls the handler the application has set with
  :hpx:func:`set_root_locality_failed_handler() <hpx::supervision::set_root_locality_failed_handler>`, on an HPX thread of its own, or
- without a handler, ends the process with
  :hpx:var:`root_locality_failed_exit_code <hpx::supervision::root_locality_failed_exit_code>` (69) through
  :hpx:func:`default_root_locality_failed_handler() <hpx::supervision::default_root_locality_failed_handler>`: it writes a message,
  flushes the standard streams and calls ``std::quick_exit()``, without
  the runtime's shutdown, which would only wait for locality 0.

.. code-block:: c++

    // on a locality started by locality 0 (hpx::launch_connecting_locality)
    hpx::supervision::set_root_locality_failed_handler(
        [](hpx::supervision::lifecycle_state const& state) {
            save_checkpoint();    // nothing that needs locality 0
            hpx::supervision::default_root_locality_failed_handler(state);
        });
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

The handler runs at most once per process. If it returns, supervision does
nothing more: the process keeps running, and ending it is up to the
application. A handler may be set at any time, also before the runtime is
started.

Locality 0 itself does nothing of this. Neither does a locality that leaves
normally: once :hpx:func:`finalize() <hpx::supervision::finalize>` has started on it, or its runtime is shutting
down (``hpx::disconnect()`` of the locality, or ``hpx::finalize()`` of the
application, which locality 0 starts and which makes every locality run its
shutdown functions before locality 0 ends last), a failure of locality 0 is
ignored, also one that was found before but whose handler hasn't started
yet. If locality 0 leaves supervision first, it publishes
``event::completed``, and the other localities stop watching it without
taking it for a failure.

How fast a failure is found depends on the failure detection's poll
timeout: locality 0 is fenced about two poll timeouts after its last
heartbeat. The poll timeout is the supervision module's failure-detection
timeout, 60 s unless the configuration entry
``hpx.supervision.failure_detection_timeout`` (in milliseconds) or
:hpx:func:`hpx::supervision::set_failure_detection_timeout()
<hpx::supervision::set_failure_detection_timeout>` sets another one (see
:ref:`supervision_failure_detection_timeout`); set the same one on all
localities. A locality that sends to locality 0 itself meanwhile (calls
actions there, for instance) should also set ``hpx.enable_fault_tolerance``
(or ``hpx::get_config().tolerate_node_faults(true)``), so that failing to
send to locality 0 doesn't end it before supervision finds the failure.

Every locality has to leave supervision (:hpx:func:`finalize()
<hpx::supervision::finalize>`) before the application ends: the
termination detection ``hpx::finalize()`` runs on locality 0 before anything
else waits for all localities to run out of work, and the background loops
of supervision never do. Leaving supervision in a pre-shutdown or shutdown
function is too late for that. The order in which the localities leave
doesn't matter for the handler: neither a locality 0 that left before the
others nor one that left after them is taken for a failure.

One-shot discovery and staleness
=================================

The :hpx:func:`discover_and_join() <hpx::supervision::discover_and_join>` pass performed by :hpx:func:`init() <hpx::supervision::init>` runs exactly once. It
finds whichever peer registries are reachable *at that moment* and
joins them; it does not re-run periodically, and peers that join the system
later are not automatically discovered by localities that have already
initialized, unless those asked for it with ``init_params::auto_join`` (see
:ref:`supervision_dispatch_auto_join`). Without it, this has two practical
implications:

- A locality's set of known peers is fixed at :hpx:func:`init() <hpx::supervision::init>` time (plus any peers
  joined explicitly afterwards via :hpx:func:`registry::join() <hpx::supervision::registry::join>`). It does not grow on
  its own as new peers appear.
- Because failure detection (see below) only tracks peers that have actually
  been joined, a peer that starts too late to be discovered is invisible to
  both admission filtering and fencing until it is joined explicitly.

Applications that need a stable, complete peer set at some later point should
join peers explicitly (:hpx:func:`registry::join() <hpx::supervision::registry::join>`) rather than relying on rediscovery
after :hpx:func:`init() <hpx::supervision::init>`.

Shadow state versus the authoritative registry
==============================================

Once a peer is joined, its lifecycle state is mirrored locally into a
*shadow* target owned by the joining registry - a lightweight, locally
readable copy of that peer's most recently observed state, updated as
lifecycle and heartbeat events arrive. This shadow state is what
:hpx:func:`registry::snapshot_peers() <hpx::supervision::registry::snapshot_peers>` and the local admission check consult.

It is important to keep two things distinct:

- **Shadow state** (local): a locally cached view of a peer's lifecycle,
  updated asynchronously as events are received. It can lag reality by however
  long it takes an event to propagate, and can go stale entirely if the peer's
  heartbeat has stopped but failure detection has not yet timed out.
- **Registry state** (remote, authoritative): the actual lifecycle/fencing
  state tracked by the peer's own supervision manager, on the peer's own
  locality. This is the only state that is authoritative for admission
  decisions.

Failure detection narrows - but does not eliminate - the gap between the
two: a background loop periodically checks each joined peer's shadow for
silence and marks it accordingly, but there is always a window between a
peer actually going silent and that silence being locally observed.

How registries stay synchronized
=================================================

The shadow-mirroring described above is not maintained by polling. It is
driven entirely by event-based observer callbacks, registered once at
:hpx:func:`registry::join() <hpx::supervision::registry::join>` time and then firing automatically for the lifetime of
the joined peer.

Registration, at join time
--------------------------

When :hpx:func:`registry::join(peer_locality) <hpx::supervision::registry::join>` is called for a peer that is not
already fully joined, the local registry does two things before returning a
:hpx:struct:`joined_peer <hpx::supervision::joined_peer>` to the caller. A peer's identity *is* its locality since
exactly one registry exists per locality, so ``joined_peer::target`` is
``peer_locality`` itself, paired with the ``join_epoch`` it was joined at;
the shadow id below is internal to the registry and never returned. If the
peer is already fully joined, :hpx:func:`join() <hpx::supervision::registry::join>` returns the existing
:hpx:struct:`joined_peer <hpx::supervision::joined_peer>` without repeating either step.

#. **Seeds the shadow with the peer's current state.** It performs a single,
   synchronous :hpx:func:`query_state() <hpx::supervision::query_state>` call against ``peer_locality`` to read
   whatever epoch the peer is currently in, then publishes ``event::started``
   for that epoch onto a freshly minted shadow id. This seed step exists so
   the shadow reflects the peer's state as of joining, rather than starting
   from ``unknown`` and waiting for the first subsequent event to arrive.
#. **Registers a lifecycle-event observer** on ``peer_locality`` (via
   :hpx:func:`hpx::supervision::register_observer() <hpx::supervision::register_observer>`), along with an
   activity-transition observer (via :hpx:func:`register_activity_observer() <hpx::supervision::register_activity_observer>`,
   currently a no-op placeholder reserved for future use). These
   registrations live on the peer's own locality and are what make the
   subsequent synchronization automatic: no further polling or explicit
   refresh call from the local registry is needed.

Both registrations are made atomically with respect to concurrent
:hpx:func:`join() <hpx::supervision::registry::join>` calls for the same peer (a reservation is taken in ``peers_``
before either remote call is issued), and either observer failing to
register cleanly rolls back the other, so a peer is never left half-joined.

Ongoing synchronization
-----------------------

From then on, every event the peer publishes for itself - including the
heartbeat's periodic ``event::running`` republication (see "Heartbeats:
distinguishing idle from dead" above) -- invokes the registered lifecycle
observer callback on the *peer's* locality, which in turn calls back into
the joining registry to mirror that event onto the local shadow, at the same
epoch it actually occurred in. No round trip is initiated by the joining
side to "check in" on a peer; synchronization is entirely push-driven by
whichever locality actually observes the peer's own state changing.

Every change mirrored into the shadow is passed on to the observers
registered for it, on the joining locality, e.g. a hub that watches all peers
of a locality through their shadows: they learn about a peer's events (its
``completed`` when it leaves, its suspicion and its fence, see above) just as
the peer's own observers do. The callback records each change in the shadow
and lets the observers be notified in the background (the asynchronous
:hpx:func:`publish_event() <hpx::supervision::publish_event>`), in the order
the changes were recorded, so an observer that doesn't answer holds up
neither the mirroring of the peer's later events nor the removal of the peer.
A repeated event (a heartbeat) is passed on as a heartbeat; an observer that
is still busy skips it. A heartbeat that changes the shadow (the ``running``
that clears a suspicion) isn't skipped, it is passed on in order with the
other changes. The fence is not part of that ordered stream: it
overtakes the events still being delivered, so it may reach an observer before
a suspicion (or the heartbeat that cleared it) of the same epoch that was
recorded earlier.
Such an event is dropped for an observer once that observer got the terminal
event of the epoch, unless its callback was already entered (or admitted)
before: such a callback may still run after the fence's, as the fence doesn't
wait for callbacks that may block. The fence stays final, the shadow is
``failed``. The shadow of a registry that joined its
own locality is the locality's own state: its observers were told already,
nothing is passed on then.

The peer's own events don't all reach the registry in the order the peer
published them either: those it publishes with the asynchronous
:hpx:func:`publish_event() <hpx::supervision::publish_event>` are delivered
in the background, those it publishes synchronously are not ordered against
them. A terminal event that arrives while the shadow still lacks the
``running`` the peer published before it (the shadow is still ``started``,
which can't go to ``completed`` directly) is preceded by that ``running`` in
the shadow, which the callback fills in: the peer evidently ran. The
``running`` that arrives later is refused, the shadow is terminal by then.
The same is done for a ``suspending`` that arrives while the shadow is
``started`` or ``losing_locality``, neither of which can go to ``suspending``
directly. A ``running`` that arrives after that ``suspending`` is applied, as
the peer may resume, so the shadow is ``running`` then. A
terminal event evicts the peer only once the shadow holds a terminal state of
that epoch, which is the tombstone the eviction leaves behind.

If the mirrored event is terminal (``completed`` or ``failed``), the
callback additionally schedules - via :hpx:func:`hpx::post() <hpx::post>`, deferred rather than
inline, since the callback itself does not hold the registry's lock - the
peer's eviction from ``peers_``. Once evicted, the peer no longer appears in
:hpx:func:`registry::snapshot_peers() <hpx::supervision::registry::snapshot_peers>`, and its observer registrations are
unregistered on the peer's locality so nothing is left listening for further
events from a peer that has already reached a terminal state.

A peer fenced by failure detection never reports a terminal event of its
own, so no callback schedules its eviction. The failure-detection loop does
it instead: its next sweep finds the peer's shadow already terminal and
evicts the peer the same way, so it no longer appears in
:hpx:func:`registry::snapshot_peers() <hpx::supervision::registry::snapshot_peers>` either. In both cases the eviction keeps the
terminal shadow, so dispatch to the evicted peer stays fenced. The eviction
doesn't make the shadow immutable, though: where the shadow is shared (a
registry that joined its own locality, or several registries on one locality,
see below), a publication at a higher epoch can still supersede the terminal
state and admit dispatch again. Monitoring the peer is a different matter: the
removed observers are gone, so the registry follows the peer again only once
the peer is joined again.
The failure-detection loop does not wait for the eviction to unregister the
observers on the peer's locality, since that locality may be gone.
The eviction of a peer whose shadow latched ``event::failed`` also
unregisters the peer's registry name, which the lost peer can't do itself
anymore, so that later discovery passes, on any locality, don't find a dead
registry. The fence is the judgment of one locality only, though, and the name
is seen by all of them, so this is done only if the peer doesn't answer the
unregistration of the observers either: a fenced peer that answers is alive
and keeps its name. A failed unregistration doesn't prove that the peer is
lost, though: it also fails if only the connection between the evicting
locality and the peer broke, and the name of a live peer is removed then. The
peer repairs that itself: with each heartbeat (see "Operational properties"
above), a locality checks that its own registry name is still bound, and binds
it to its registry again if it is missing. It never rebinds a name that is
bound to something else, and a locality that is finalizing (or has finalized)
doesn't rebind it at all. A lost peer has no heartbeat, so its name stays
removed, while a live one is discoverable again within about one heartbeat
interval. The same repair
covers a removal that arrives late, after the peer finalized and initialized
again. Every locality that evicts a lost peer tries this, and nothing waits
for the outcome. The removal goes by name: a late attempt finds the name
unbound, or, if the peer has registered it again meanwhile, removes the new
binding, which the peer's next heartbeat restores (a removal conditional on
the binding needs an AGAS operation that doesn't exist yet, see
`#8761 <https://github.com/TheHPXProject/hpx/issues/8761>`_). Locality 0,
which keeps the name, would be the natural single owner of this cleanup, but it
only learns about the loss if it supervises the peer itself. A peer that completed
removed its name itself in :hpx:func:`finalize() <hpx::supervision::finalize>`, its name is left alone.
Discovery also skips localities whose shadow latched ``event::failed`` and
whose registry name is not registered, so it doesn't wait for the registry
name of a locality known to be lost. A locality whose shadow latched
``event::failed`` but whose name is registered (it was fenced while still
alive, or initialized again since) is looked up and joined as any other. A
join that creates a new entry for it reseeds the shadow, which clears the
latch; a join that reuses the entry still in place (fenced, not evicted yet)
returns that entry's join epoch and leaves the shadow failed until the
eviction removed the entry and a later join creates a new one.

A fenced peer can come back with a new epoch while the failure-detection loop
evicts it. The eviction checks whether a lifecycle event of the peer was
mirrored between its check of the shadow and the removal of the peer, and if
one was, or is being mirrored right then, it does not remove the peer; the
next sweep evicts it if its shadow is still terminal. A lifecycle event that
arrives after the peer was removed is not mirrored at all, so the tombstone
stays in place and the peer has to be joined again, as after any other
eviction.

The shadow can also change before the observer that mirrors a lifecycle
event runs: a registry that joined its own locality shares the shadow with
the peer's own lifecycle events, and several registries on one locality
joining the same peer share it with each other's mirroring. So, right before
it removes the peer, the eviction checks the shadow again and removes the peer
only if the shadow is still exactly the terminal state it checked first. A new
epoch that changed the shadow before that second check is therefore seen even
if its event was not mirrored yet, and the peer stays joined and monitored
(:hpx-issue:`8030`). A new epoch that changes the shadow after the second
check, and whose event is not being mirrored yet when the peer is removed,
overlaps the eviction and ends exactly as if it had started right after it:
its event is not mirrored, and the peer has to be joined again.

What this does and does not cover
---------------------------------

This automatic synchronization keeps the shadow up to date with whatever the
peer *chooses to publish* - it is not a substitute for failure detection.
A peer that stops publishing anything at all (e.g. because it crashed)
generates no event, so no observer callback fires, and the shadow simply
stops advancing. Detecting that silence, and deciding whether it means the
peer is dead rather than merely idle, is exactly the job of the
heartbeat/failure-detection pairing described earlier in this page -- the
observer-based synchronization described here and the polling-with-timeout
failure detection described earlier are complementary, not overlapping,
mechanisms.

The reverse case matters as well: the observers a joining locality
registered live on the *peer's* locality, so they outlive the joining
locality if it dies. When the peer next sends a notification to such an
observer and the send fails because the joining locality is lost (see
``hpx::parcelset::is_locality_lost_error``; a refused connection to the dead
locality counts as well), or the joining locality was disconnected from the
peer, the observer is unregistered on the peer. A failed delivery never
changes the peer's own state, whatever the error, so it keeps admitting
dispatch as before.

The joining locality is not told that its observer was dropped. A single
failed send is enough to drop it, so this can also happen to a joining
locality that is still alive, for instance after a connection reset. Its
shadow of the peer then stops advancing, and its failure detection treats
that like any other silent peer:
:hpx:func:`await_terminal() <hpx::supervision::await_terminal>` times out with an unchanged sequence number and the joining locality fences
its own shadow of the peer. That only changes the joining locality's view;
the peer's own state, and every other locality's view of it, is unaffected.

Because ``observers_`` is keyed per target and holds a list rather than a
single callback, this fan-out is genuinely one-to-many: if several
localities have each independently joined the same peer, a single event
published by that peer notifies every one of their registries in the same
pass, each mirroring the event onto its own local shadow. This reach is
scoped to the publishing target, however -- only localities that have
actually called :hpx:func:`join() <hpx::supervision::registry::join>` against that specific peer are registered as
observers and receive its events. A locality that has not joined a given
peer is not notified when that peer publishes, regardless of whether it
participates in supervision dispatch generally.

Client-side filtering versus fenced-dispatch admission
=========================================================

This shadow/authoritative distinction is exactly why fenced dispatch performs
*two* admission checks rather than one:

- **Client-side filtering** (:hpx:func:`check_admission() <hpx::supervision::check_admission>` called directly by the
  caller, or peer filtering based on :hpx:func:`registry::snapshot_peers() <hpx::supervision::registry::snapshot_peers>`) consults
  only the locally cached shadow state. It is fast and involves no remote
  round-trip, but its answer can be stale: it may say a peer is admitted when
  the peer has, in fact, already latched a terminal event that just hasn't
  propagated back yet. This check is an optimization - a cheap way to avoid
  dispatching work that is *already known locally* to be pointless - and
  must never be treated as authoritative.
- **Fenced-dispatch admission** (the re-check performed inside
  :hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>`, once the dispatched action has actually reached
  the target's own locality via :hpx:func:`hpx::colocated <hpx::colocated>`) runs on the same
  locality/thread that owns the target's authoritative supervision state, with
  no suspension point between the check and the action invocation that
  follows it. This is the check that actually decides whether the wrapped
  action runs, and it is what closes the race between a stale client-side
  "admitted" result and a peer that has since gone terminal.

In short: use client-side filtering to avoid *obviously* wasted dispatches;
rely only on the fenced-dispatch outcome to know whether work actually ran.

Epochs and when to change them
=================================

Every lifecycle event and every fenced dispatch is scoped to an epoch
(``std::uint64_t``, defaulting to ``0``). The epoch is what lets a target be
"un-fenced" and reused after it has latched a terminal event, instead of
being permanently unusable once it completes or fails once.

A target's epoch only ever increases, and publications are compared against
whatever epoch is currently in effect for that target:

- A publication for the **same** epoch as the target's current one is normal
  progression (``started`` -> ``running`` -> ... -> a terminal event), subject
  to the terminal/already-terminal rule described above.
- A publication for a **lower** epoch than the target's current one is
  rejected as stale (``publish_result::stale_epoch``) and has no effect -
  this guards against a delayed or reordered event from an earlier
  generation of the target clobbering newer state.
- A publication for a **higher** epoch than the target's current one resets
  the target: it becomes the new current epoch, the event sequence number
  resets, and any previously latched terminal event (``completed``/
  ``failed``) under the old epoch no longer fences new dispatches. This is
  the only way to make a target eligible for fenced dispatch again after it
  has gone terminal.

The same epoch value is consulted end-to-end: ``check_admission(target,
epoch)`` compares the *epoch you pass in* against the target's current epoch,
not just whether the target is terminal in some absolute sense. A lower epoch
than the current one is rejected, since the generation of the target it refers
to is gone; the current epoch is rejected once the target is terminal; and a
higher epoch is admitted. Since ``check_admission()``'s ``epoch`` defaults to
``0``, leaving it out is only correct for a target that never left epoch 0.

Fenced dispatch applies this rule to the *locality* hosting ``target``, not to
``target`` itself: both :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>`'s local check and
:hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>`'s remote re-check call ``check_admission()`` for
that locality. The ``epoch`` passed to :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` is therefore the
epoch of the target's locality - for a peer, its ``join_epoch`` - even if
``target`` is a component that publishes lifecycle events, and so has an epoch,
of its own; that epoch is not consulted. A locality whose
:hpx:func:`init() <hpx::supervision::init>` has completed is at epoch 1 or later, so dispatch to it under
epoch ``0`` is fenced, as long as its state stays recorded (after
:hpx:func:`remove_target() <hpx::supervision::remove_target>` erased it, epoch ``0`` is admitted again until the
next ``started`` event). A ``join_epoch`` is the epoch last observed for the
peer; calling :hpx:func:`registry::join() <hpx::supervision::registry::join>` again for a peer that is already joined
returns that same value rather than asking the peer.

The locality :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>`'s local check uses is the one
``target``'s id names. For a component that supports migration, that is the
locality managing it - the one that created it, or the home given to
:hpx:func:`hpx::named_target() <hpx::named_target>` - not the one it lives on, so the local check is left
out for such a target. The remote re-check still runs where the component
lives, as :hpx:func:`hpx::colocated() <hpx::colocated>` resolves it there; pass the epoch of that
locality, for a peer its ``join_epoch``. If that locality is lost, the re-check
can't run, and nothing fences the call: the returned future gets another error
once the loss is noticed, or may not become ready at all. Wait for it with a
timeout, for instance with :hpx:func:`hpx::wait_or_handle_timeout() <hpx::wait_or_handle_timeout>`, which throws
``hpx::error::future_wait_timed_out`` once it has passed:

.. code-block:: c++

    // throws hpx::error::target_fenced, the error of a lost locality, or
    // hpx::error::future_wait_timed_out after 60 s
    int const result = hpx::wait_or_handle_timeout(
        hpx::supervision::dispatch_work<worker::work_action>(worker, epoch),
        "work", std::chrono::seconds(60));

``query_state(locality, locality)`` asks the locality itself for its current
epoch, and even that epoch can be superseded before the dispatch arrives, in
which case the dispatch is fenced. This is why both checks take an explicit
``epoch`` argument rather than operating on "the" state of the target.

When to keep the epoch the same
----------------------------------

Use the same epoch value across all fenced dispatches that belong to the same
logical run/incarnation of the target - e.g. repeated or retried calls
against a target that is still expected to be ``started``/``running`` under
the epoch it was initialized with. Fencing is only meaningful when related
dispatches share an epoch: if a target has already latched ``failed`` for
epoch ``N``, every further dispatch under epoch ``N`` is correctly rejected,
which is the intended behavior - it stops work from continuing to target
something that has already terminated in this generation.

When to bump the epoch
----------------------

Bump to a new, higher epoch when you are intentionally starting a new
generation of the target and want prior terminal state to stop fencing new
work - typically when a target is restarted/reincarnated after failing or
completing, and you want dispatch to resume against the restarted instance
rather than remain permanently fenced by the old generation's terminal event.
Concretely: publish the target's own ``event::started`` under the new epoch
as part of bringing the restarted instance up, then use that same, higher
epoch value for subsequent dispatches and admission checks against it.

Do not reuse an old epoch value after bumping, and do not bump the epoch
merely to "clear" a fence for the *same* running instance - if the target
has not actually restarted, admission is correctly rejecting dispatch because
the target is genuinely terminal, and forcing an epoch bump only defeats that
protection rather than fixing the underlying condition.

How fenced work is invoked
==========================

``hpx::supervision::dispatch_work<Action>(target, epoch, args...)``
is the entry point callers use. It performs two distinct steps, on two different localities:

#. **Local, non-authoritative early-out (caller's locality).**
   :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` first calls ``check_admission()`` for the locality
   encoded in the GID of ``target``
   (``check_admission(get_locality_from_id(target), epoch)``) against the
   caller's own locally cached shadow state of that locality. For a component
   that supports migration, that id names the locality managing it, not
   necessarily the one hosting it, so this check is left out for such a
   target (see "Epochs and when to change them" above), and only the
   re-check described next is made. If this reports
   ``dispatch_outcome::rejected_fenced``, :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` returns an
   already-exceptional future carrying ``hpx::error::target_fenced``
   immediately - no parcel is ever sent, and the wrapped action is never
   invoked. This is purely an optimization to avoid a wasted round trip; it
   is not authoritative, since the shadow state it consults can be stale (see
   the sections above).

#. **Colocated dispatch and authoritative re-check (target's locality).**
   If the local check does not reject, :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` wraps the caller's
   action in a generated :hpx:struct:`fenced_action <hpx::supervision::fenced_action>` and dispatches it via
   :hpx:func:`hpx::async <hpx::async>` to ``hpx::colocated(target)`` - i.e. it runs on the same
   locality that hosts ``target`` and owns its authoritative supervision
   state. The action body that actually runs there is
   :hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>`, which performs a *second*
   ``check_admission()`` call, for the locality it runs on
   (``check_admission(find_here(), epoch)``). Because this call executes on
   the same locality/thread that owns that locality's supervision state, with
   no suspension point before the wrapped action runs immediately afterward
   (via :hpx:func:`hpx::sync <hpx::sync>`, invoked directly/locally with no further parcel hop),
   this second check is authoritative. If it also reports
   ``rejected_fenced`` - meaning the target's locality latched a terminal
   event for this epoch, or moved on to a newer one, without the caller's
   shadow state reflecting it yet -
   :hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>` throws ``hpx::error::target_fenced`` instead of
   invoking the action.

   Note that "dispatched to the target's locality" does not imply a network
   round-trip: ``hpx::colocated(target)`` resolves to whichever locality
   actually hosts ``target``, including the invoking locality itself when
   ``target`` happens to be local. In that case no parcel is sent, but
   :hpx:func:`invoke_fenced_action() <hpx::supervision::invoke_fenced_action>` - and, if admitted, the wrapped action inside
   it - still each run on a newly spawned HPX thread rather than inline on the
   calling thread, exactly as an unfenced ``hpx::async<Action>(target, args...)``
   call behaves when ``target`` is local: it schedules a new thread rather than
   invoking the action synchronously in place. The one exception, on both sides,
   is an action explicitly declared as a ``direct_action``, which HPX is
   permitted to invoke inline when the target is local; :hpx:struct:`fenced_action <hpx::supervision::fenced_action>` itself
   is an ordinary action, and the wrapped user ``Action`` follows whatever
   declaration the caller gave it. Either way, fenced dispatch adds only the
   two-tier admission check described above - it does not change whether or
   where the action is scheduled to run relative to unfenced dispatch.

Both the local early-out and the remote re-check surface failure as the same
exception type/message shape (``hpx::error::target_fenced``), so callers
handle a single error regardless of which side detected the fence:

.. code-block:: text

    caller locality                          target locality
    ----------------                         ---------------
    dispatch_work(action, target, epoch, args...)
      check_admission(locality of target, epoch)   (not if migratable)
                                       <-- reads local shadow (non-authoritative)
        rejected -> exceptional future, done (no dispatch sent)
        admitted -> hpx::async(fenced_action, hpx::colocated(target), ...)
                                          |
                                          v
                                    invoke_fenced_action(action, target, epoch)
                                      check_admission(find_here(), epoch)
                                                    <-- authoritative,
                                                        same locality/thread
                                        rejected -> throw target_fenced
                                        admitted -> hpx::sync(action, target, ...)

Only ``target`` (not ``epoch``) is forwarded into the wrapped action's own
argument list; the epoch is fencing metadata consumed entirely by the
dispatch machinery. A convenience overload of :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` accepts an
action instance directly rather than only an action type, but follows the
identical two-check flow described above.

Relationship to unfenced dispatch
---------------------------------

From the caller's point of view, converting an unfenced dispatch into a
fenced one requires exactly two changes to the call site:

.. code-block:: c++

    // Unfenced:
    hpx::future<result_type> f = hpx::async<Action>(target, args...);

    // Fenced:
    hpx::future<result_type> f =
        hpx::supervision::dispatch_work<Action>(target, epoch, args...);

#. Replace the call to ``hpx::async<Action>`` with
   ``hpx::supervision::dispatch_work<Action>``.
#. Insert the fencing ``epoch`` as the second argument, ahead of the
   action's own arguments (``args...`` is otherwise unchanged and is
   forwarded to ``Action`` verbatim).

Both a template-argument form and an instance-argument form are available for
:hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>`, mirroring the two ways :hpx:func:`hpx::async <hpx::async>` can be called:

.. code-block:: c++

    // Action specified as an explicit template argument (as above):
    hpx::future<result_type> f =
        hpx::supervision::dispatch_work<Action>(target, epoch, args...);

    // Convenience overload: action passed as an instance, deduced instead of
    // spelled out explicitly. Note the action instance comes *first*, ahead
    // of `target` and `epoch`.
    hpx::future<result_type> f =
        hpx::supervision::dispatch_work(Action(), target, epoch, args...);

The instance-argument overload is a thin wrapper that simply forwards to the
template-argument overload above; the two are otherwise identical in
behavior (same two-check admission flow, same exception on fencing, same
argument forwarding to ``Action``). It exists purely so that call sites
already holding an action instance - rather than naming the action type
directly -- don't need an extra step to obtain one, the same convenience
:hpx:func:`hpx::async <hpx::async>` itself offers by accepting either an action type or an action
instance.

A further overload, ``dispatch_work(Action, discovered_peer const&,
args...)``, takes a peer returned by ``discover_and_join()`` in place of an
explicit ``target``/``epoch`` pair and forwards to
``dispatch_work<Action>(peer.locality, peer.join_epoch, args...)``. A peer
that was never joined (``join_epoch == unjoined_epoch``, e.g. one returned by
:hpx:func:`discover_peers() <hpx::supervision::discover_peers>` alone) is rejected up front with the same
``hpx::error::target_fenced`` exceptional future.

Everything else - ``target``, the returned ``hpx::future<result_type>``, and
how the caller consumes it (``.get()``, continuations, etc.) - stays the
same. The only additional caller-side responsibility is handling
``hpx::error::target_fenced`` on that future (see below), since a fenced
dispatch never invokes ``Action`` at all, whereas an unfenced
``hpx::async<Action>`` call has no equivalent rejection path.

Observing whether an action was fenced
--------------------------------------

From the caller's point of view, :hpx:func:`dispatch_work() <hpx::supervision::dispatch_work>` always returns an
:hpx:class:`hpx::future <hpx::future>`. Whether the fence was detected locally (early-out, no
dispatch sent) or remotely (authoritative re-check on the target's own
locality), the future becomes exceptional in exactly the same way, so callers
do not need to special-case which side caught it:

.. code-block:: c++

    hpx::future<result_type> f =
        hpx::supervision::dispatch_work(action, target, epoch, args...);

    try
    {
        result_type result = f.get();
        // Admitted on both checks; action ran and produced `result`.
    }
    catch (hpx::exception const& e)
    {
        if (e.get_error() == hpx::error::target_fenced)
        {
            // Fenced - either the caller's local admission check rejected
            // it before any dispatch was sent, or the target's own
            // authoritative re-check rejected it just before invocation.
            // The wrapped action was NOT invoked in either case.
        }
        else
        {
            throw;    // some other failure (e.g. transport, target action
                      // itself threw)
        }
    }

Two points worth calling out explicitly:

- ``e.get_error() == hpx::error::target_fenced`` is the single, reliable
  signal that an action was fenced. Matching on the exception's ``what()``
  text is unnecessary and discouraged, since the message wording is not part
  of the stable contract; only the error code is.
- A fenced result and a "the action itself threw" result are both surfaced
  through the same future/exception mechanism, so callers must check
  ``get_error()`` to distinguish "not invoked because fenced" from "invoked,
  but failed." There is no separate return value, flag, or callback that
  reports fencing independently of the future's exceptional state.

Because ``f.get()`` throws synchronously the moment either check rejects, a
caller waiting with a timeout (see below) sees ready-with-exception rather
than ready-with-result if either side fenced the dispatch before the timeout
elapsed.

Worked examples
================

Fencing a silent peer
---------------------

.. code-block:: c++

    #include <hpx/supervision_dispatch.hpp>

    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    std::vector<hpx::supervision::discovered_peer> const peers =
        hpx::supervision::discover_and_join(handle);

    // ... time passes; one peer's heartbeat stops ...

    for (auto const& peer : peers)
    {
        // Client-side filtering: cheap, but only as fresh as the last
        // heartbeat/lifecycle event mirrored onto this peer's local shadow.
        if (hpx::supervision::check_admission(peer.locality, peer.join_epoch) ==
            hpx::supervision::dispatch_outcome::rejected_fenced)
        {
            // Skip obviously-dead peers before even attempting dispatch.
            continue;
        }

        // Attempt fenced dispatch anyway; the target-side re-check inside
        // invoke_fenced_action() is authoritative and rejects the action
        // with hpx::error::target_fenced if the peer has latched a terminal
        // event we haven't observed locally yet.
        try
        {
            hpx::supervision::dispatch_work(action, peer, args...).get();
        }
        catch (hpx::exception const& e)
        {
            if (e.get_error() != hpx::error::target_fenced)
            {
                throw;
            }
        }
    }

Waiting on a dispatch outcome with a timeout
--------------------------------------------

.. code-block:: c++

    #include <hpx/async_combinators/wait_all_for.hpp>
    #include <hpx/supervision_dispatch.hpp>

    hpx::future<result_type> f =
        hpx::supervision::dispatch_work(action, target, epoch, args...);

    // wait_all_for() rethrows if `f` becomes ready with an exception, so it
    // has to sit inside the try block along with f.get().
    try
    {
        if (hpx::wait_all_for(std::chrono::seconds(5), f) ==
            hpx::future_status::ready)
        {
            result_type result = f.get();
        }
        else
        {
            // Dispatch did not complete within the timeout; the target may
            // be slow, unreachable, or the shadow state used for client-side
            // filtering may be stale.
        }
    }
    catch (hpx::exception const& e)
    {
        if (e.get_error() == hpx::error::target_fenced)
        {
            // Fenced, the action did not run: either the caller's own
            // admission check rejected it (based on its local view, which
            // can be stale), or the target's authoritative re-check found
            // that the target's locality latched a terminal event for this
            // epoch or moved on to a newer one.
        }
        else
        {
            throw;    // the dispatch or the action itself failed
        }
    }

Querying state and publishing events through a handle
-----------------------------------------------------

The handle returned by :hpx:func:`init() <hpx::supervision::init>` also doubles as the argument to a small
family of convenience overloads of :hpx:func:`query_state() <hpx::supervision::query_state>`/:hpx:func:`publish_event() <hpx::supervision::publish_event>`
that resolve locality and target automatically, instead of requiring the
caller to extract ``handle.get_id()`` and :hpx:func:`hpx::find_here() <hpx::find_here>` manually:

.. code-block:: c++

    #include <hpx/supervision_dispatch.hpp>

    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    // Recover the epoch init() started this handle's locality at, for use
    // with dispatch_work()/publish_event() later on.
    std::uint64_t const epoch =
        hpx::supervision::query_state(hpx::launch::sync, handle).epoch;

    // ... later, e.g. once this locality's own supervised work completes ...
    hpx::supervision::publish_event(
        hpx::launch::sync, handle, hpx::supervision::event::completed, epoch);

Querying a peer's state after joining it follows the same pattern, using a
:hpx:struct:`discovered_peer <hpx::supervision::discovered_peer>` in place of an explicit locality/target pair:

.. code-block:: c++

    for (auto const& peer :
        hpx::supervision::discover_and_join(handle))
    {
        hpx::supervision::lifecycle_state const peer_state =
            hpx::supervision::query_state(hpx::launch::sync, handle, peer);
        // `handle` is only needed here for overload resolution; `peer`
        // alone carries the locality/target this call actually queries.
    }

There is no peer-publishing overload: a locality only ever publishes
lifecycle events it self, never on behalf of a peer's.

A worked example combining this with a supervised worker loop - covering
when to publish ``started``/``running``/a terminal event for a worker's own
locality, and how a supervisor queries peer worker state through the handle
above - is available in ``components/supervision_dispatch/examples/plain_worker.cpp``.

See :ref:`modules_supervision` for the full semantics of :hpx:func:`check_admission <hpx::supervision::check_admission>`,
:hpx:enum:`dispatch_outcome <hpx::supervision::dispatch_outcome>`, and the individual lifecycle events referenced above,
and :ref:`modules_supervision_dispatch` for the API reference of this
component's own types and functions (:hpx:class:`registry <hpx::supervision::registry>`, :hpx:func:`discover_and_join <hpx::supervision::discover_and_join>`,
and :hpx:func:`dispatch_work <hpx::supervision::dispatch_work>`).
