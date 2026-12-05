..
    Copyright (c) 2026 TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_parcel_tuning:

=============
parcel_tuning
=============

This module measures how fast the parcel layer moves data between two
localities in the configurations it can use, and derives the parcel layer's
settings from what it measured. Which parcelport is fastest, and whether a
device conduit pays off below a parcelport, depends on the network and its
libraries more than on the application: on an InfiniBand network the UCX
device conduit makes the TCP parcelport about as fast as the MPI parcelport
for large host data, and gains nothing below the MPI parcelport, which already
moves each chunk over the same network.

As in the ``tuning`` module, whose structures it uses (``summary``,
``tuned_setting``, ``ini_section``), the measurements and the rules are plain
functions; they neither write files nor start processes. The tool
``hpx_tune`` (``tools/tuners``) calls them with ``--parcel``: it starts a
child of two localities for every configuration it measures, and writes the
settings the rules return to an ini file, to be passed to applications with
``--hpx:config``. All declarations are in the namespace ``hpx::tuning`` and
are available through ``#include <hpx/modules/parcel_tuning.hpp>``. The
module exists only where |hpx| is built with networking.

The module has three parts:

1. :ref:`modules_parcel_tuning_transfers`: the round trips of vectors
   between two localities, and the passes of one configuration combined.
2. :ref:`modules_parcel_tuning_rules`: the rules that turn the measurements
   of each parcelport into the parcel layer's settings.
3. :ref:`modules_parcel_tuning_peers`: what the fingerprint of a file
   records about the network and the other node of a measurement.

This is the first version of the parcel area of ``hpx_tune``: host data with
the TCP and MPI parcelports, with and without the UCX device conduit. Device
data, the other parcelports and the settings that depend on the application
(message coalescing, connection counts) are not tuned yet.

.. _modules_parcel_tuning_transfers:

Measuring transfers
===================

.. code-block:: c++

    struct transfer_options
    {
        std::vector<std::size_t> sizes;
        std::size_t rounds = 50;
        std::size_t warmup = 3;
        double limit_s = 5.0;
        std::size_t min_rounds = 5;
        std::function<void(transfer_point const&)> progress;
    };

    struct transfer_point
    {
        std::size_t size = 0;
        summary get_us;
        summary set_us;
        double conduit_chunks_per_round = 0.0;
        double conduit_chunks_per_get = 0.0;
        double conduit_chunks_per_set = 0.0;
        std::size_t errors = 0;
    };

    std::vector<std::size_t> default_transfer_sizes();

    std::vector<transfer_point> measure_transfers(
        hpx::id_type const& remote, transfer_options const& options);

``measure_transfers`` measures the round trips of vectors of each of
``options.sizes``, in that order, between this locality and ``remote``, which
must be a locality: ``get_us`` is the time for ``remote`` to return a vector
of the size, ``set_us`` the time for a vector sent as an argument to arrive
and be checked there, both in microseconds. Every round is checked; rounds
whose data arrived wrong are counted in ``errors``, which should be 0. Each
size and direction runs ``warmup`` rounds that aren't measured and then
``rounds`` measured ones, or fewer once they took ``limit_s`` seconds and at
least ``min_rounds`` were measured. ``progress``, if set, is called with each
size's ``transfer_point`` as soon as it is done.

``conduit_chunks_per_round`` is the number of chunks the device conduit moved
per round on this locality, sent and received: about 1 where every vector
went through the conduit, 0 where none did; ``conduit_chunks_per_get`` and
``conduit_chunks_per_set`` are the same for each direction on its own, which a
check of the routing needs (half the chunks per round can be one direction
through the conduit and the other not). Before the first size,
``measure_transfers`` sends vectors to ``remote`` and has ``remote`` return
them until the device conduit moves host chunks in both directions, if it does
at all, for at most a few seconds: the conduit checks that it reaches a
destination first, on each side, and the parcelport moves the chunks until
then. ``default_transfer_sizes`` returns the powers of 2
from 1 KiB to 64 MiB.

.. code-block:: c++

    struct combined_curve
    {
        std::vector<transfer_point> points;
        std::vector<std::size_t> unstable;
        std::size_t errors = 0;
    };

    combined_curve combine_passes(
        std::vector<std::vector<transfer_point>> const& passes,
        double max_spread = 0.10, std::size_t requested = 0);

``combine_passes`` combines the measurements of several passes of one
configuration. At each size measured in every pass, the passes whose medians
(get and set together) lie within ``max_spread`` of each other, relative to
the smallest of them, are combined if they are a majority of the passes
requested (``requested``, at least the passes given, so that a pass that
failed counts against the majority); the others are outvoted. A combined
``transfer_point`` holds the median over the passes of each value, the
conduit's chunks per round included; the rounds with wrong data are added up,
those of an outvoted pass too. A size at which no majority agrees is left out
of ``points`` and listed in ``unstable``: a rule must not decide on it. With
two passes, that is where they differ by more than ``max_spread``.
``errors`` counts the rounds with wrong data of every pass at every size, also
at the sizes left out. A single pass, of a single one requested, is returned
as it is.

.. _modules_parcel_tuning_rules:

The rules
=========

A size counts as faster for a configuration if its median, get and set
together, is lower than the other configuration's by more than 5% and lower
than the other configuration's lower quartile. Measured in more than one pass,
a size counts only where the passes agree within 10% and they are a majority;
otherwise it is left out.

- **Host chunks through the conduit, per parcelport**
  (``hpx.parcel.<parcelport>.conduit_host_chunks``): ``1`` if the conduit is
  faster from some size on, up to the largest size measured; ``0`` if it isn't
  faster at the largest size. A size left out in that range leaves the
  decision open, and nothing is written.
- **The threshold** (``hpx.parcel.conduit_host_threshold``): one for the
  process, the largest of the sizes from which the conduit is faster for the
  parcelports that get ``1``, at least the zero-copy threshold. Nothing is
  written if no parcelport gets ``1``.
- **The fastest configuration by size** (parcelport, with or without the
  conduit): only reported, in the comments of the file and in the report;
  choosing the parcelport is left to the user.

A rule whose measurements are missing, wrong in a round, or didn't go through
the conduit (no host chunks support in this build, or the destination not
reachable through it) writes nothing and says why. The rules run once for the
destinations on the same node and once for those on other nodes; how
``hpx_tune`` writes the two results is described in :ref:`hpx_tune_parcel`.

The functions
-------------

.. code-block:: c++

    struct parcelport_measurements
    {
        std::string parcelport;
        std::vector<transfer_point> plain;
        std::vector<transfer_point> conduit;
        std::vector<std::size_t> unstable;
        std::size_t plain_errors = 0;
        std::size_t conduit_errors = 0;
    };

    struct layout_measurements
    {
        std::string layout;
        std::vector<parcelport_measurements> measured;
    };

    struct parcel_rule_options
    {
        double min_gain = 0.05;
        std::size_t default_host_threshold = std::size_t(1) << 20;
        std::size_t zero_copy_threshold = 8192;
        double min_conduit_chunks = 0.9;
    };

    struct parcel_rules_result
    {
        std::vector<tuned_setting> settings;
        std::vector<std::string> report;
    };

A ``parcelport_measurements`` holds the combined curves of one parcelport,
named as its settings name it (``tcp``, ``mpi``): ``plain`` through the
parcelport alone, and ``conduit`` with the device conduit moving the host
chunks of at least the zero-copy threshold. ``conduit`` is empty where it
wasn't measured (no conduit that moves host memory in this build, or the
measurement failed). ``unstable`` lists the sizes left out of either curve by
``combine_passes``, ``plain_errors`` and ``conduit_errors`` the rounds with
wrong data of each curve, also at the sizes left out of it
(``combined_curve::errors``): a rule doesn't decide on a curve that has any. A
``layout_measurements`` holds the measurements of one layout of the localities
on a node (the cores and NUMA domains each locality runs on), with the layout's
name for the report.

``parcel_rule_options`` holds |hpx|'s defaults and the margins of the rules:
``min_gain`` is the margin by which a configuration is faster (see above, and
slower in neither direction: neither its get nor its set median higher by
more than ``min_gain`` and higher than the other's upper quartile);
``default_host_threshold`` is the default of
``hpx.parcel.conduit_host_threshold``, ``zero_copy_threshold`` that of
``hpx.parcel.<parcelport>.zero_copy_serialization_threshold`` (smaller chunks
are copied into the message and never reach the conduit). A curve counts as
moved through the conduit at a size if the conduit moved at least
``min_conduit_chunks`` chunks per round there.

``parcel_rules_result derive_parcel_settings(std::vector<parcelport_measurements> const& measured, parcel_rule_options const& = {})``
    The rules above for the measurements of each parcelport. ``settings``
    holds the settings with the reason for each, ``report`` the lines for the
    report and the comments of the file: the fastest configuration by size,
    and why a rule wrote nothing.

``parcel_rules_result derive_parcel_settings(std::vector<layout_measurements> const& layouts, parcel_rule_options const& = {})``
    The rules for the destinations on one node, which must hold in every
    layout, as it isn't known which layout an application uses. A
    parcelport's host chunks are on where they are on in every layout, from
    the largest of the layouts' sizes; off where they are off in any; not
    written where the rule of any layout writes nothing. The threshold
    follows from the combined result as above. The report holds the
    decision of each layout and the combination; the fastest configuration
    by size is left to the results of the layouts. With one layout the
    result is that of ``derive_parcel_settings(layouts[0].measured)``.

``std::size_t faster_from(std::vector<transfer_point> const& faster, std::vector<transfer_point> const& slower, double min_gain)``
    The smallest size from which ``faster`` stays faster than ``slower`` up
    to the largest size both measured, 0 if there is none. Sizes measured by
    only one of the curves are ignored.

``std::vector<tuned_setting> settings_per_class(std::vector<tuned_setting> const& same_node, std::vector<tuned_setting> const& other_nodes)``
    The settings to write where |hpx| has settings per destination class,
    from the results of the rules for the same node and for other nodes.
    Where both have a value for a setting, the value for other nodes goes
    into the plain setting, and the value for the same node into the
    section for the same node (``hpx.parcel.tcp.same_node``,
    ``hpx.parcel.same_node``) only if it differs. Where only one has a
    value, it goes into the section of its class only if it isn't |hpx|'s
    default. The settings for other nodes come first, in their order.

``std::vector<ini_section> to_sections(std::vector<tuned_setting> const& settings)``
    The settings grouped into ini sections by their keys
    (``hpx.parcel.tcp.conduit_host_chunks`` into ``hpx.parcel.tcp``), in the
    order of their first setting.

.. _modules_parcel_tuning_peers:

The network and the other node
==============================

.. code-block:: c++

    using locality_entries =
        std::vector<std::pair<std::string, std::string>>;

    std::string describe_network();

    std::size_t add_peer_nodes(host_fingerprint& fingerprint,
        std::vector<locality_entries> const& localities);

``describe_network`` returns the network adapters of this node as the
parcel layer's settings depend on them: each active InfiniBand port (device,
adapter and rate, for instance ``mlx4_0 MT4099 56 Gb/sec (4X FDR)``) and each
network interface that is up with a known speed (``eno1 10000 Mb/s``), in
name order, joined by ``; ``, at most 120 characters so that it fits one line
of an ini file. It is empty where it isn't known (not Linux, no sysfs).
``hpx_tune`` records it in the fingerprint as ``parcel_network``.

``add_peer_nodes`` records in ``fingerprint`` the nodes of a measurement's
localities that aren't the host the fingerprint describes (the one the tool
runs on, which need not be one of them). Each element of ``localities`` holds
the core fingerprint entries of one locality (key and value, see
``describe_host`` in :ref:`modules_tuning`). For each locality whose
``host_name`` differs from the fingerprint's and from the nodes recorded
before, the entries whose values differ from the fingerprint's are added as
``parcel_peer_<key>``, those of a second such node as ``parcel_peer2_<key>``,
and so on; ``host_name`` is always added and isn't compared. An entry of the
parcel area's own, ``parcel_<name>``, is added as ``parcel_peer_<name>``. It
returns the number of nodes recorded.
