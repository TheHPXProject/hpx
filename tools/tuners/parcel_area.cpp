//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcel area of hpx_tune (--parcel): host data through the TCP and MPI
// parcelports, with and without the UCX device conduit (the first version of
// the parcel area, design/parcel.md of TheHPXProject/hpx-tuner-tool). Each
// configuration is measured in a child of two localities, started through
// hpxrun.py (or --launcher); the child is hpx_tune itself, run with
// --child=parcel:<parcelport>:<conduit>, the only part of the tool that starts
// the HPX runtime.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/parcel_tuning.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>

#include "area.hpp"
#include "child.hpp"
#include "parcel_area.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>    // environ
#endif

namespace po = hpx::program_options;
namespace tuning = hpx::tuning;

namespace hpx_tune_detail {

    // the core fingerprint of the locality it runs on, for a child to compare
    // its two localities' nodes
    std::vector<std::pair<std::string, std::string>> host_entries()
    {
        std::vector<std::pair<std::string, std::string>> entries;
        for (tuning::fingerprint_entry const& e :
            tuning::describe_host(hpx::threads::get_topology()).entries)
        {
            entries.emplace_back(e.key, e.value);
        }
        // the parcel area's part: the node's network (compared with the
        // tool's own, see add_peer_nodes)
        entries.emplace_back("parcel_network", tuning::describe_network());
        return entries;
    }

    // whether this HPX's device conduits can move host chunks (#8242 added
    // device_conduit::moves_host_memory); a key in the configuration can't
    // tell, as a file's keys are accepted whether HPX reads them or not
    template <typename Conduit, typename = void>
    struct has_moves_host_memory : std::false_type
    {
    };

    template <typename Conduit>
    struct has_moves_host_memory<Conduit,
        std::void_t<
            decltype(std::declval<Conduit const&>().moves_host_memory())>>
      : std::true_type
    {
    };

    template <typename Conduit>
    bool conduit_moves_host_memory(Conduit const* conduit)
    {
        if constexpr (has_moves_host_memory<Conduit>::value)
        {
            return conduit != nullptr && conduit->moves_host_memory();
        }
        else
        {
            (void) conduit;
            return false;
        }
    }

    // whether this HPX can move host chunks through a device conduit
    constexpr bool host_chunks_supported() noexcept
    {
        return has_moves_host_memory<hpx::parcelset::device_conduit>::value;
    }

    // whether this HPX has the host chunks' settings per destination class
    // (#8265 added the keys hpx.parcel.<parcelport>.same_node.
    // conduit_host_chunks, hpx.parcel.same_node.conduit_host_threshold and
    // their other_nodes counterparts, with
    // locality_capabilities::conduit_host_chunks_for(destination_class)).
    // Not parcelport::conduit_host_chunks: #8242 has it already, without the
    // classes, and an HPX with #8242 alone reads none of the keys per class.
    template <typename Capabilities, typename = void>
    struct has_destination_classes : std::false_type
    {
    };

    template <typename Capabilities>
    struct has_destination_classes<Capabilities,
        std::void_t<decltype(&Capabilities::conduit_host_chunks_for)>>
      : std::true_type
    {
    };

    constexpr bool destination_classes_supported() noexcept
    {
        return has_destination_classes<
            hpx::parcelset::locality_capabilities>::value;
    }

    // the destination class a placement measures: two-nodes the localities
    // on other nodes, every other placement (same-node, or one of its
    // layouts) those on the sender's node
    std::string class_of(std::string const& placement)
    {
        return placement == "two-nodes" ? "other_nodes" : "same_node";
    }

    // a setting's key for one destination class: the class's name before the
    // last part (hpx.parcel.tcp.conduit_host_chunks becomes
    // hpx.parcel.tcp.same_node.conduit_host_chunks)
    std::string key_for_class(std::string const& key, std::string const& cls)
    {
        auto const dot = key.rfind('.');
        return hpx::util::format(
            "{}.{}{}", key.substr(0, dot), cls, key.substr(dot));
    }

    // what the runtime of this locality took for the host chunks of the
    // parcelport it bootstraps with (a check's child, see verify_parcel)
    std::vector<std::pair<std::string, std::string>> verify_entries()
    {
        std::string const pp =
            hpx::get_config_entry("hpx.parcel.bootstrap", "");
        std::string const key = "hpx.parcel." + pp;
        auto const* conduit = hpx::parcelset::get_device_conduit();
        std::vector<std::pair<std::string, std::string>> entries = {
            {"host_chunk_support", host_chunks_supported() ? "1" : "0"},
            {"conduit", conduit != nullptr ? conduit->name() : "none"},
            {"conduit_moves_host_memory",
                conduit_moves_host_memory(conduit) ? "1" : "0"},
            {"parcelport", pp},
            {"device_conduit",
                hpx::get_config_entry("hpx.parcel.device_conduit", "")},
            {"conduit_host_chunks",
                hpx::get_config_entry("hpx.parcel.conduit_host_chunks", "")},
            {"parcelport_conduit_host_chunks",
                hpx::get_config_entry(key + ".conduit_host_chunks", "")},
            {"zero_copy_optimization",
                hpx::get_config_entry(key + ".zero_copy_optimization", "")},
            {"conduit_host_threshold",
                hpx::get_config_entry("hpx.parcel.conduit_host_threshold", "")},
            {"zero_copy_serialization_threshold",
                hpx::get_config_entry(
                    key + ".zero_copy_serialization_threshold", "")},
        };

        // the values per destination class, each by default the one value
        // (as the parcel layer reads them)
        if constexpr (destination_classes_supported())
        {
            std::string const chunks =
                hpx::get_config_entry(key + ".conduit_host_chunks", "");
            std::string const threshold =
                hpx::get_config_entry("hpx.parcel.conduit_host_threshold", "");
            for (std::string const cls : {"same_node", "other_nodes"})
            {
                entries.emplace_back(cls + "_parcelport_conduit_host_chunks",
                    hpx::get_config_entry(
                        hpx::util::format(
                            "{}.{}.conduit_host_chunks", key, cls),
                        chunks));
                entries.emplace_back(cls + "_conduit_host_threshold",
                    hpx::get_config_entry(
                        hpx::util::format(
                            "hpx.parcel.{}.conduit_host_threshold", cls),
                        threshold));
            }
        }
        return entries;
    }
}    // namespace hpx_tune_detail

HPX_PLAIN_ACTION(hpx_tune_detail::host_entries, hpx_tune_host_entries_action)
HPX_PLAIN_ACTION(
    hpx_tune_detail::verify_entries, hpx_tune_verify_entries_action)

namespace hpx_tune {

    namespace {

        ///////////////////////////////////////////////////////////////////////////
        // The parcel area: host data through the TCP and MPI parcelports, with
        // and without the UCX device conduit (the first version of the parcel
        // area, design/parcel.md of TheHPXProject/hpx-tuner-tool). Each
        // configuration is measured in a child of two localities, started
        // through a launcher (or by the tool itself, two processes on this node,
        // for the TCP parcelport); the child is this program, run with
        // --child=parcel:<parcelport>:<conduit>, and it reports its
        // measurements on its standard output.

        // a measurement with about three significant digits: 15626, 55.2, 1.31
        std::string number(double const value)
        {
            double const magnitude = value < 0 ? -value : value;
            int const decimals = magnitude >= 100.0 ? 0 :
                magnitude >= 10.0                   ? 1 :
                                                      2;
            std::ostringstream os;
            os << std::fixed << std::setprecision(decimals) << value;
            return os.str();
        }

        std::string describe(tuning::summary const& s, char const* unit)
        {
            return hpx::util::format("{} {} (quartiles {} to {})",
                number(s.median), unit, number(s.q1), number(s.q3));
        }

    }    // namespace

    po::options_description parcel_options()
    {
        po::options_description desc("Options of the parcel area (--parcel)");
        // clang-format off
        desc.add_options()
            ("hpxrun", po::value<std::string>(),
                "hpxrun.py, which starts the localities of a child (default: "
                "next to this program, ../../bin seen from it (the build "
                "tree's bin directory from <build>/<config>/bin), the build "
                "tree's bin directory, the installation's)")
            ("runwrapper", po::value<std::string>(),
                "hpxrun.py's run wrapper: none (the processes on this node), "
                "srun or mpi (default: inside a Slurm allocation none for "
                "TCP on one node, as HPX gives localities on one host "
                "different ports only when it starts them itself, srun "
                "otherwise; outside an allocation none for TCP and mpi "
                "for MPI)")
            ("wrapper-args-same-node", po::value<std::string>(),
                "srun's arguments for the same node ({threads} is replaced "
                "by --child-threads, {cpus} by half the node's PUs; "
                R"(default: "-N 1 -c {cpus} --overlap --cpu-bind=none" )"
                "(HPX binds its threads itself, each locality where its "
                "layout says, so the step needs the whole node); inside an "
                "allocation the job needs the whole node, and for TCP, "
                "whose localities the tool starts itself, the tool's own "
                "CPU set has to cover the node)")
            ("wrapper-args-two-nodes", po::value<std::string>(),
                R"(srun's arguments for two nodes (default: "-N 2 -c )"
                R"({threads} --overlap --cpu-bind=none"))")
            ("launcher", po::value<std::string>(),
                "instead of hpxrun.py: how to start a child of two "
                "localities, {} replaced by its command line, {nodes} by "
                "the number of nodes, {threads} by --child-threads and "
                "{cpus} by half the node's PUs")
            ("placement", po::value<std::vector<std::string>>(),
                "same-node, same-domain, cross-domain or two-nodes; may "
                "be given more than once. same-node is every layout of "
                "the two localities on this node that the topology allows: "
                "same-domain (both in the first NUMA domain, on different "
                "cores) and cross-domain (one in each of the first two "
                "domains); the rules for the same node hold in all of them "
                "(default: same-node, and two-nodes inside a Slurm "
                "allocation of at least two nodes)")
            ("parcel-configurations", po::value<std::vector<std::string>>(),
                "the parcelports to measure, tcp or mpi; may be given more "
                "than once (default: those compiled in)")
            ("sizes", po::value<std::string>()->default_value("1K:64M"),
                "the transfer sizes as <from>:<to> (bytes, or with the "
                "suffixes K and M), the powers of 2 between them")
            ("rounds", po::value<std::size_t>()->default_value(50),
                "measured rounds per size and direction")
            ("passes", po::value<std::size_t>()->default_value(3),
                "how many times every configuration is measured, in a new "
                "random order each time; at each size the rules use the "
                "median of the passes that agree within 10%, if they are a "
                "majority, and leave the size out otherwise")
            ("seed", po::value<unsigned>(),
                "the seed of the random order of the children (default: "
                "random, written into the file's comments)")
            ("progress",
                "print a line for every size a child has measured, while it "
                "runs (--verbose prints them too)")
            ("child-threads", po::value<std::size_t>()->default_value(4),
                "worker threads per locality of a child")
            ("child-timeout", po::value<std::size_t>()->default_value(600),
                "seconds after which a child and everything it started is "
                "stopped (0: never)")
            ("child", po::value<std::string>(),
                "internal: run as a child, <area>:<configuration>")
            ("destination-class", po::value<std::string>(),
                "internal: a check's child, the destination class of its "
                "placement (same_node, other_nodes)");
        // clang-format on
        return desc;
    }

    namespace {

        // a size in bytes: digits with an optional suffix (K, M or G, as
        // powers of 1024) at the end; a value that doesn't fit is refused
        std::size_t parse_size(std::string const& text)
        {
            auto const bad = [&]() {
                return std::invalid_argument(
                    hpx::util::format("bad size: '{}'", text));
            };
            std::size_t value = 0;
            char const* const end = text.data() + text.size();
            auto const [ptr, ec] = std::from_chars(text.data(), end, value);
            if (ec != std::errc() || ptr == text.data())
                throw bad();
            if (ptr == end)
                return value;
            if (ptr + 1 != end)
                throw bad();
            int shift = 0;
            switch (*ptr)
            {
            case 'K':
            case 'k':
                shift = 10;
                break;
            case 'M':
            case 'm':
                shift = 20;
                break;
            case 'G':
            case 'g':
                shift = 30;
                break;
            default:
                throw bad();
            }
            if (value > ((std::numeric_limits<std::size_t>::max)() >> shift))
                throw bad();
            return value << shift;
        }

        std::vector<std::size_t> parse_sizes(std::string const& text)
        {
            auto const colon = text.find(':');
            std::size_t const from = parse_size(text.substr(0, colon));
            std::size_t const to = colon == std::string::npos ?
                from :
                parse_size(text.substr(colon + 1));
            std::vector<std::size_t> sizes;
            for (std::size_t size = 1; size <= to; size *= 2)
            {
                if (size >= from)
                    sizes.push_back(size);
                // the next doubling would wrap around
                if (size > to / 2)
                    break;
            }
            if (sizes.empty())
            {
                throw std::invalid_argument(hpx::util::format(
                    "--sizes {}: no power of 2 in the range", text));
            }
            return sizes;
        }

        // the --hpx:ini settings of a child's configuration
        std::vector<std::string> child_settings(
            std::string const& parcelport, std::string const& conduit)
        {
            std::vector<std::string> ini;
            bool const tcp = parcelport == "tcp";
#if defined(HPX_HAVE_PARCELPORT_TCP)
            ini.push_back(
                std::string("hpx.parcel.tcp.enable=") + (tcp ? "1" : "0"));
            if (tcp)
                ini.push_back("hpx.parcel.tcp.priority=1000");
#endif
#if defined(HPX_HAVE_PARCELPORT_MPI)
            ini.push_back(
                std::string("hpx.parcel.mpi.enable=") + (tcp ? "0" : "1"));
            if (!tcp)
                ini.push_back("hpx.parcel.mpi.priority=1000");
#endif
#if defined(HPX_HAVE_PARCELPORT_LCI)
            ini.push_back("hpx.parcel.lci.enable=0");
#endif
#if defined(HPX_HAVE_PARCELPORT_LCW)
            ini.push_back("hpx.parcel.lcw.enable=0");
#endif
#if defined(HPX_HAVE_PARCELPORT_GASNET)
            ini.push_back("hpx.parcel.gasnet.enable=0");
#endif
            ini.push_back("hpx.parcel.bootstrap=" + parcelport);

            // a check's child: the conduit's settings are the file's
            if (conduit == "verify")
            {
                return ini;
            }
            if (conduit == "none")
            {
                ini.push_back("hpx.parcel.device_conduit=none");
                // the key exists only where host chunks can go through a
                // conduit (#8242); an unknown key on the command line stops
                // the runtime
                if (hpx_tune_detail::host_chunks_supported())
                    ini.push_back("hpx.parcel.conduit_host_chunks=0");
            }
            else
            {
                // every chunk of the zero-copy threshold or larger through the
                // conduit, so that the curve shows where it pays off
                ini.push_back("hpx.parcel.device_conduit=" + conduit);
                ini.push_back("hpx.parcel.conduit_host_chunks=1");
                ini.push_back(hpx::util::format(
                    "hpx.parcel.{}.conduit_host_chunks=1", parcelport));
                ini.push_back("hpx.parcel.conduit_host_threshold=8192");
            }
            return ini;
        }

        tuning::summary parse_summary(std::istream& is)
        {
            tuning::summary s;
            is >> s.count >> s.min >> s.q1 >> s.median >> s.q3 >> s.p90 >>
                s.max;
            return s;
        }

        // one child's result
        struct child_result
        {
            bool complete = false;
            bool host_chunk_support = false;
            // the core fingerprints of the child's two localities
            std::vector<std::pair<std::string, std::string>> here;
            std::vector<std::pair<std::string, std::string>> peer;
            std::vector<tuning::transfer_point> points;
            // a check's child: the settings each locality took, and the
            // chunks per round through the conduit at each size
            std::vector<std::pair<std::string, std::string>> local;
            std::vector<std::pair<std::string, std::string>> remote;
            struct checked_size
            {
                std::size_t size = 0;
                // the conduit's chunks per round of each direction
                double chunks_per_get = 0.0;
                double chunks_per_set = 0.0;
                std::size_t errors = 0;
            };
            std::vector<checked_size> checked;
        };

        // the value of an entry, empty if there's none
        std::string entry_of(
            std::vector<std::pair<std::string, std::string>> const& entries,
            std::string const& key)
        {
            for (auto const& [k, v] : entries)
            {
                if (k == key)
                    return v;
            }
            return {};
        }

        child_result parse_child(std::vector<std::string> const& lines)
        {
            child_result r;
            for (std::string const& line : lines)
            {
                std::istringstream is(line);
                std::string kind;
                is >> kind;
                if (kind == "point")
                {
                    tuning::transfer_point p;
                    is >> p.size;
                    p.get_us = parse_summary(is);
                    p.set_us = parse_summary(is);
                    is >> p.conduit_chunks_per_round >> p.errors >>
                        p.conduit_chunks_per_get >> p.conduit_chunks_per_set;
                    if (is)
                        r.points.push_back(p);
                }
                else if (kind == "host_chunk_support")
                {
                    int v = 0;
                    is >> v;
                    r.host_chunk_support = v != 0;
                }
                else if (kind == "checked")
                {
                    child_result::checked_size c;
                    is >> c.size >> c.chunks_per_get >> c.chunks_per_set >>
                        c.errors;
                    if (is)
                        r.checked.push_back(c);
                }
                else if (kind == "local" || kind == "remote")
                {
                    std::string key, value;
                    is >> key;
                    std::getline(is >> std::ws, value);
                    (kind == "local" ? r.local : r.remote)
                        .emplace_back(key, value);
                }
                else if (kind == "here" || kind == "peer")
                {
                    std::string key, value;
                    is >> key;
                    std::getline(is >> std::ws, value);
                    (kind == "here" ? r.here : r.peer).emplace_back(key, value);
                }
                else if (kind == "end")
                {
                    r.complete = true;
                }
            }
            return r;
        }

        struct parcel_run_options
        {
            std::string self;
            std::string python;
            std::string hpxrun;
            std::string runwrapper;    // empty: by parcelport and placement
            bool in_slurm = false;
            std::string wrapper_args_same_node;
            std::string wrapper_args_two_nodes;
            // whether the user gave the arguments of the placement (else the
            // defaults, to which MPI under srun adds --mpi=pmix)
            bool wrapper_args_same_node_given = false;
            bool wrapper_args_two_nodes_given = false;
            // {cpus}: the larger of the threads and half the node's PUs
            std::size_t cpus = 0;
            // the arguments that place the localities of a layout
            std::map<std::string, std::vector<std::string>> placement_args;
            std::string launcher;    // instead of hpxrun.py
            unsigned port = 7911;    // the next child's port
            std::string sizes;
            std::size_t rounds = 50;
            std::size_t threads = 4;
            std::size_t timeout = 600;
            bool verbose = false;
            bool progress = false;
            std::size_t child = 0;       // the child being measured, from 1
            std::size_t children = 0;    // the children to measure
            // a check's children: --hpx:config=<file> (see verify_parcel)
            std::vector<std::string> verify_args;
        };

        // inside a Slurm job step: "env -u SLURM_... " for every variable of the
        // step but SLURM_JOB_ID, so that an srun started by the child's launcher
        // sees the job's allocation, not the step's; empty otherwise
        // inside a job step srun sees only the step's nodes: the arguments of
        // env that remove the step's variables (all SLURM_ ones but the job's
        // number), empty outside a step
        std::vector<std::string> job_environment()
        {
            std::vector<std::string> env;
#if !defined(_WIN32)
            if (std::getenv("SLURM_STEP_ID") == nullptr ||
                std::getenv("SLURM_JOB_ID") == nullptr)
            {
                return env;
            }
            env.emplace_back("env");
            for (char** e = environ; *e != nullptr; ++e)
            {
                std::string const entry(*e);
                std::string const name = entry.substr(0, entry.find('='));
                if (name.rfind("SLURM_", 0) == 0 && name != "SLURM_JOB_ID")
                {
                    env.emplace_back("-u");
                    env.push_back(name);
                }
            }
#endif
            return env;
        }

        std::string as_text(std::vector<std::string> const& argv)
        {
            std::string text;
            for (std::string const& arg : argv)
                text += (text.empty() ? "" : " ") + in_quotes(arg);
            return text;
        }

        // starts one child and returns its measurements
        child_result run_child(parcel_run_options& o,
            std::string const& parcelport, std::string const& conduit,
            std::string const& placement)
        {
            std::string const threads = std::to_string(o.threads);
            std::vector<std::string> args = conduit == "verify" ?
                o.verify_args :
                std::vector<std::string>{"--sizes=" + o.sizes,
                    hpx::util::format("--rounds={}", o.rounds)};
            // a check's child judges by the threshold of the placement's
            // destination class, as the parent does
            if (conduit == "verify")
            {
                args.push_back("--destination-class=" +
                    hpx_tune_detail::class_of(placement));
            }
            for (std::string const& s : child_settings(parcelport, conduit))
                args.push_back("--hpx:ini=" + s);
            if (auto const it = o.placement_args.find(placement);
                it != o.placement_args.end())
            {
                args.insert(args.end(), it->second.begin(), it->second.end());
            }
            std::string const area =
                hpx::util::format("parcel:{}:{}", parcelport, conduit);

            // a launcher template is a command line (run by the shell), the
            // default is hpxrun.py's arguments (no shell)
            std::string command;
            std::vector<std::string> argv;
            if (!o.launcher.empty())
            {
                args.push_back("--hpx:threads=" + threads);
                command = replace_all(o.launcher, "{nodes}",
                    placement == "two-nodes" ? "2" : "1");
                command = replace_all(command, "{threads}", threads);
                command =
                    replace_all(command, "{cpus}", std::to_string(o.cpus));
                command = replace_all(command, "{}", child_command(area, args));
            }
            else
            {
                // inside a Slurm allocation srun, except for TCP on one node:
                // there hpxrun.py starts the processes itself, as HPX gives the
                // localities on one host different ports only then; outside an
                // allocation the processes on this node for TCP, mpiexec for MPI
                std::string wrapper = o.runwrapper;
                if (wrapper.empty())
                {
                    if (parcelport == "tcp" && placement != "two-nodes")
                        wrapper = "none";
                    else if (o.in_slurm)
                        wrapper = "srun";
                    else
                        wrapper = parcelport == "mpi" ? "mpi" : "none";
                }
                std::string wrapper_args = placement == "two-nodes" ?
                    o.wrapper_args_two_nodes :
                    o.wrapper_args_same_node;
                // Open MPI and MPICH under srun need PMIx (added to the
                // default arguments of the placement only)
                bool const given = placement == "two-nodes" ?
                    o.wrapper_args_two_nodes_given :
                    o.wrapper_args_same_node_given;
                if (wrapper == "srun" && parcelport == "mpi" && !given)
                {
                    wrapper_args += " --mpi=pmix";
                }
                // inside a job step: start the child as a step of the job,
                // with the step's variables removed
                if (wrapper == "srun")
                {
                    argv = job_environment();
                    if (!argv.empty())
                    {
                        wrapper_args += std::string(" --jobid=") +
                            std::getenv("SLURM_JOB_ID");
                    }
                }
                // a port of its own for every child: a port just closed may not
                // be free yet
                argv.insert(argv.end(),
                    {o.python, o.hpxrun, o.self, "-l", "2", "-t", threads, "-p",
                        parcelport, "-r", wrapper, "-d",
                        std::to_string(o.port)});
                o.port += 2;
                if (!wrapper_args.empty() && wrapper == "srun")
                {
                    argv.emplace_back("-w");
                    argv.push_back(replace_all(
                        replace_all(wrapper_args, "{threads}", threads),
                        "{cpus}", std::to_string(o.cpus)));
                }
                argv.emplace_back("--");
                argv.push_back("--child=" + area);
                argv.insert(argv.end(), args.begin(), args.end());
                // processes started by hpxrun.py itself must not take their
                // locality numbers from a batch environment (inside a Slurm step
                // both would be locality 0, on the same port)
                if (wrapper == "none")
                    argv.emplace_back("--hpx:ignore-batch-env");
                command = as_text(argv);
            }
            if (o.verbose)
                hpx::util::format_to(std::cout, "parcel: {}\n", command);

            // progress: the sizes as the child measures them
            std::string const what =
                hpx::util::format("parcel: [{}/{}] {}, {}, conduit {}", o.child,
                    o.children, placement, parcelport, conduit);
            auto const on_line = [&](std::string const& line) {
                if (!(o.progress || o.verbose) ||
                    line.rfind(" progress ", 0) != 0)
                    return;
                std::istringstream is(line.substr(10));
                std::size_t size = 0;
                double get_us = 0.0;
                double set_us = 0.0;
                is >> size >> get_us >> set_us;
                hpx::util::format_to(std::cout,
                    "{}: {} bytes, get {} us, set {} us\n", what, size,
                    number(get_us), number(set_us))
                    << std::flush;
            };
            try
            {
                std::chrono::seconds const time_limit(
                    static_cast<std::chrono::seconds::rep>(o.timeout));
                child_output const out = argv.empty() ?
                    run_command(command, "parcel", on_line, time_limit) :
                    run_program(argv, "parcel", on_line, time_limit);
                if (out.timed_out)
                {
                    hpx::util::format_to(std::cerr,
                        "hpx_tune: {}: the child was stopped after {} s\n",
                        what, o.timeout);
                    return child_result{};
                }
                // a launcher that failed fails the child, also after the
                // child's complete output
                if (out.exit_code != 0)
                {
                    hpx::util::format_to(std::cerr,
                        "hpx_tune: {}: the child exited with code {}\n", what,
                        out.exit_code);
                    return child_result{};
                }
                child_result r = parse_child(out.lines);
                // the two-node placement needs the localities on two nodes,
                // told apart by their host names: a locality without one
                // (topology::get_host_name found none) could be on the same
                // node as the other
                if (placement == "two-nodes" && r.complete)
                {
                    std::string const host = entry_of(r.here, "host_name");
                    std::string const peer = entry_of(r.peer, "host_name");
                    if (host.empty() || peer.empty())
                    {
                        hpx::util::format_to(std::cerr,
                            "hpx_tune: {}: a locality reported no host name, "
                            "so it can't be told that they ran on two nodes\n",
                            what);
                        return child_result{};
                    }
                    if (host == peer)
                    {
                        hpx::util::format_to(std::cerr,
                            "hpx_tune: {}: both localities ran on {}, not on "
                            "two nodes\n",
                            what, host);
                        return child_result{};
                    }
                }
                return r;
            }
            catch (std::exception const& e)
            {
                hpx::util::format_to(std::cerr, "hpx_tune: {}\n", e.what());
                return child_result{};
            }
        }

        // hpxrun.py: given, next to this program, in the build tree's bin
        // directory seen from <build>/<config>/bin (where multi-configuration
        // generators put this program), the build tree's, the installation's
        std::string find_hpxrun(po::variables_map const& vm)
        {
            if (vm.count("hpxrun"))
                return vm["hpxrun"].as<std::string>();

            std::string const self = hpx::util::get_executable_filename();
            std::string const self_dir =
                self.substr(0, self.find_last_of("/\\") + 1);
            std::vector<std::string> candidates = {
                self_dir + "hpxrun.py", self_dir + "../../bin/hpxrun.py"};
#if defined(HPX_TUNE_HPXRUN_BUILD)
            candidates.push_back(HPX_TUNE_HPXRUN_BUILD);
#endif
#if defined(HPX_TUNE_HPXRUN_INSTALL)
            candidates.push_back(HPX_TUNE_HPXRUN_INSTALL);
#endif
            for (std::string const& c : candidates)
            {
                if (std::ifstream(c).good())
                    return c;
            }
            return "";
        }

        // the number of nodes in a Slurm hostlist ("medusa[14-15],anvil" is 3)
        std::size_t count_hosts(std::string const& list)
        {
            std::size_t count = 0;
            std::size_t depth = 0;
            std::string range;
            bool in_name = false;
            auto const end_range = [&]() {
                auto const dash = range.find('-');
                count += dash == std::string::npos ?
                    1 :
                    std::stoul(range.substr(dash + 1)) -
                        std::stoul(range.substr(0, dash)) + 1;
                range.clear();
            };
            for (char const c : list)
            {
                if (c == '[')
                {
                    ++depth;
                    in_name = false;
                }
                else if (c == ']')
                {
                    end_range();
                    --depth;
                }
                else if (depth != 0)
                {
                    if (c == ',')
                        end_range();
                    else
                        range += c;
                }
                else if (c == ',')
                {
                    if (in_name)
                        ++count;
                    in_name = false;
                }
                else
                {
                    in_name = true;
                }
            }
            if (in_name)
                ++count;
            return count;
        }

        // the nodes of the Slurm allocation, also inside a job step (where
        // SLURM_NNODES and SLURM_JOB_NODELIST describe the step); 0 outside one
        std::size_t slurm_nodes()
        {
            if (char const* value = std::getenv("SLURM_JOB_NUM_NODES"))
                return std::stoul(value);
            if (char const* list = std::getenv("SLURM_NODELIST"))
                return count_hosts(list);
            return 0;
        }

    }    // namespace

    namespace {

        std::string json_curve(std::vector<tuning::transfer_point> const& c)
        {
            std::vector<std::string> points;
            points.reserve(c.size());
            for (tuning::transfer_point const& p : c)
            {
                points.push_back(tuning::json_object({
                    {"size", std::to_string(p.size)},
                    {"get_us", tuning::to_json(p.get_us)},
                    {"set_us", tuning::to_json(p.set_us)},
                    {"conduit_chunks_per_round",
                        tuning::json_number(p.conduit_chunks_per_round)},
                    {"conduit_chunks_per_get",
                        tuning::json_number(p.conduit_chunks_per_get)},
                    {"conduit_chunks_per_set",
                        tuning::json_number(p.conduit_chunks_per_set)},
                    {"errors", std::to_string(p.errors)},
                }));
            }
            return tuning::json_array(points);
        }

        // the parcel area's object in the report (--report): every pass,
        // the combined curves and the rules' results, by placement
        class report_writer
        {
        public:
            void begin_placement(std::string const& placement)
            {
                placement_ = placement;
                configurations_.clear();
            }

            void configuration(std::string const& parcelport,
                std::string const& conduit,
                std::vector<std::vector<tuning::transfer_point>> const& passes,
                tuning::combined_curve const& combined)
            {
                std::vector<std::string> unstable;
                for (std::size_t const size : combined.unstable)
                    unstable.push_back(std::to_string(size));
                std::vector<std::string> passes_json;
                for (auto const& pass : passes)
                    passes_json.push_back(json_curve(pass));
                configurations_.push_back(tuning::json_object({
                    {"parcelport", tuning::json_string(parcelport)},
                    {"conduit", tuning::json_string(conduit)},
                    {"passes", tuning::json_array(passes_json)},
                    {"combined", json_curve(combined.points)},
                    {"unstable", tuning::json_array(unstable)},
                }));
            }

            void end_placement(tuning::parcel_rules_result const& rules)
            {
                std::vector<std::string> settings;
                for (tuning::tuned_setting const& s : rules.settings)
                    settings.push_back(tuning::to_json(s));
                std::vector<std::string> report;
                for (std::string const& line : rules.report)
                    report.push_back(tuning::json_string(line));
                placements_.push_back(tuning::json_object({
                    {"placement", tuning::json_string(placement_)},
                    {"configurations", tuning::json_array(configurations_)},
                    {"settings", tuning::json_array(settings)},
                    {"report", tuning::json_array(report)},
                }));
            }

            // the rules of a destination class combined over its layouts
            void combined(std::string const& cls,
                std::vector<std::string> const& layouts,
                tuning::parcel_rules_result const& rules)
            {
                std::vector<std::string> names;
                for (std::string const& l : layouts)
                    names.push_back(tuning::json_string(l));
                std::vector<std::string> settings;
                for (tuning::tuned_setting const& s : rules.settings)
                    settings.push_back(tuning::to_json(s));
                std::vector<std::string> report;
                for (std::string const& line : rules.report)
                    report.push_back(tuning::json_string(line));
                combined_.push_back(tuning::json_object({
                    {"class", tuning::json_string(cls)},
                    {"layouts", tuning::json_array(names)},
                    {"settings", tuning::json_array(settings)},
                    {"report", tuning::json_array(report)},
                }));
            }

            std::string text(std::size_t passes, unsigned seed) const
            {
                return tuning::json_object({
                    {"passes", std::to_string(passes)},
                    {"seed", std::to_string(seed)},
                    {"placements", tuning::json_array(placements_)},
                    {"combined", tuning::json_array(combined_)},
                });
            }

        private:
            std::string placement_;
            std::vector<std::string> configurations_;
            std::vector<std::string> placements_;
            std::vector<std::string> combined_;
        };
    }    // namespace

    // The parcel area: phases 3 and 4 of the design, the first version.
    namespace {

        // what tuning and checking share: how the children are started,
        // the placements, the parcelports and the conduits (the options are
        // checked here, before any child starts)
        struct parcel_setup
        {
            parcel_run_options o;
            std::vector<std::string> placements;
            std::vector<std::string> parcelports;
            std::vector<std::string> conduits;
            // for the file's comments: the layouts, and why one was left out
            std::vector<std::string> notes;
        };

        // A layout of the two localities of a child on this node: where each
        // runs, given to HPX as absolute PU numbers (hpx.bind-provided makes
        // --hpx:N:pu-offset absolute; otherwise HPX adds it to the first core
        // it negotiates between the localities of a node), computed from the
        // topology, so that nothing depends on the node.
        struct node_layout
        {
            std::string name;
            std::vector<std::string> args;
            std::string description;
        };

        // the layouts the topology allows for two localities of the given
        // number of threads, each thread on a core of its own: same-domain
        // (both in the first NUMA domain, on different cores), cross-domain
        // (one in each of the first two domains); the notes say why one is
        // left out
        std::vector<node_layout> same_node_layouts(
            std::size_t const threads, std::vector<std::string>& notes)
        {
            hpx::threads::topology const& topo = hpx::threads::get_topology();
            std::size_t const pus = topo.get_number_of_pus();
            std::size_t const cores = topo.get_number_of_cores();
            // the PUs of a core are numbered next to each other: a step of
            // that many puts each thread on a core of its own
            std::size_t const step =
                cores != 0 && pus % cores == 0 ? pus / cores : 1;
            std::size_t const span = threads * step;

            // each domain's first PU and how many PUs follow it in the same
            // domain
            std::size_t const domains =
                (std::max) (topo.get_number_of_numa_nodes(), std::size_t(1));
            std::vector<std::pair<std::size_t, std::size_t>> blocks;
            for (std::size_t d = 0; d != domains && d != 2; ++d)
            {
                std::size_t first = 0;
                while (first != pus && topo.get_numa_node_number(first) != d)
                    ++first;
                std::size_t count = 0;
                while (first + count != pus &&
                    topo.get_numa_node_number(first + count) == d)
                {
                    ++count;
                }
                blocks.emplace_back(first, count);
            }

            auto const place = [&](std::size_t const a, std::size_t const b) {
                return std::vector<std::string>{
                    "--hpx:ini=hpx.bind-provided!=1",
                    hpx::util::format("--hpx:0:pu-offset={}", a),
                    hpx::util::format("--hpx:0:pu-step={}", step),
                    hpx::util::format("--hpx:1:pu-offset={}", b),
                    hpx::util::format("--hpx:1:pu-step={}", step)};
            };
            auto const pu_range = [&](std::size_t const first) {
                if (step == 1)
                {
                    return hpx::util::format(
                        "PUs {} to {}", first, first + span - step);
                }
                return hpx::util::format(
                    "PUs {} to {} step {}", first, first + span - step, step);
            };

            std::vector<node_layout> layouts;
            if (!blocks.empty() && blocks[0].second >= 2 * span)
            {
                std::size_t const a = blocks[0].first;
                layouts.push_back(node_layout{"same-domain", place(a, a + span),
                    hpx::util::format("same-domain: both localities in NUMA "
                                      "domain 0, {} and {}",
                        pu_range(a), pu_range(a + span))});
            }
            else
            {
                notes.push_back(hpx::util::format(
                    "same-domain left out: NUMA domain 0 has {} PUs in one "
                    "block, two localities need {}",
                    blocks.empty() ? 0 : blocks[0].second, 2 * span));
            }
            if (blocks.size() >= 2 && blocks[0].second >= span &&
                blocks[1].second >= span)
            {
                layouts.push_back(node_layout{"cross-domain",
                    place(blocks[0].first, blocks[1].first),
                    hpx::util::format("cross-domain: one locality in each of "
                                      "NUMA domains 0 and 1, {} and {}",
                        pu_range(blocks[0].first), pu_range(blocks[1].first))});
            }
            else
            {
                notes.push_back(blocks.size() < 2 ?
                        std::string("cross-domain left out: one NUMA domain") :
                        hpx::util::format("cross-domain left out: a domain "
                                          "has fewer than {} PUs in one block",
                            span));
            }
            return layouts;
        }

        // the parcel layer's part of the fingerprint that describes the
        // build: its parcelports and its conduits
        void add_build_entries(tuning::host_fingerprint& fingerprint,
            std::vector<std::string> const& conduits)
        {
            // and this node's network (the parcel layer's settings depend
            // on it more than on anything else)
            fingerprint.add("parcel_network", tuning::describe_network());

            std::string compiled;
            for (char const* pp : {
#if defined(HPX_HAVE_PARCELPORT_TCP)
                     "tcp",
#endif
#if defined(HPX_HAVE_PARCELPORT_MPI)
                     "mpi",
#endif
#if defined(HPX_HAVE_PARCELPORT_LCI)
                     "lci",
#endif
#if defined(HPX_HAVE_PARCELPORT_LCW)
                     "lcw",
#endif
#if defined(HPX_HAVE_PARCELPORT_GASNET)
                     "gasnet",
#endif
                     ""})
            {
                if (*pp != '\0')
                    compiled += (compiled.empty() ? "" : ",") + std::string(pp);
            }
            fingerprint.add("parcel_parcelports", compiled);
            std::string compiled_conduits;
            for (std::string const& c : conduits)
            {
                if (c != "none")
                {
                    compiled_conduits +=
                        (compiled_conduits.empty() ? "" : ",") + c;
                }
            }
            fingerprint.add("parcel_conduits",
                compiled_conduits.empty() ? "none" : compiled_conduits);
        }

        parcel_setup make_setup(area_context const& context)
        {
            po::variables_map const& vm = context.vm;
            char const* const argv0 = context.executable;
            bool const verbose = context.verbose;

            parcel_setup setup;
            parcel_run_options& o = setup.o;
            std::vector<std::string>& placements = setup.placements;
            std::vector<std::string>& parcelports = setup.parcelports;
            std::vector<std::string>& conduits = setup.conduits;
            o.self = hpx::util::get_executable_filename(argv0);
            // the options are checked here: a child that can't read them fails
            // without saying why (the driver reports what an area throws)
            o.sizes = vm["sizes"].as<std::string>();
            (void) parse_sizes(o.sizes);
            o.rounds = vm["rounds"].as<std::size_t>();
            o.threads = vm["child-threads"].as<std::size_t>();
            o.timeout = vm["child-timeout"].as<std::size_t>();
            auto const longest = static_cast<std::size_t>(
                (std::numeric_limits<std::chrono::seconds::rep>::max)());
            if (o.timeout > longest)
            {
                // (-1 reads as the largest size_t)
                throw std::runtime_error(hpx::util::format(
                    "--child-timeout is out of range: {}", o.timeout));
            }
            o.verbose = verbose;
            o.progress = vm.count("progress") != 0;

            bool const in_slurm = std::getenv("SLURM_JOB_ID") != nullptr;
            if (vm.count("launcher"))
            {
                o.launcher = vm["launcher"].as<std::string>();
            }
            else
            {
                o.python = HPX_TUNE_PYTHON;
                o.hpxrun = find_hpxrun(vm);
                if (o.hpxrun.empty())
                {
                    throw std::runtime_error(
                        "can't find hpxrun.py (see --hpxrun)");
                }
                o.in_slurm = in_slurm;
                if (vm.count("runwrapper"))
                    o.runwrapper = vm["runwrapper"].as<std::string>();
                o.wrapper_args_same_node_given =
                    vm.count("wrapper-args-same-node") != 0;
                o.wrapper_args_two_nodes_given =
                    vm.count("wrapper-args-two-nodes") != 0;
                o.wrapper_args_same_node = vm.count("wrapper-args-same-node") ?
                    vm["wrapper-args-same-node"].as<std::string>() :
                    "-N 1 -c {cpus} --overlap --cpu-bind=none";
                o.wrapper_args_two_nodes = vm.count("wrapper-args-two-nodes") ?
                    vm["wrapper-args-two-nodes"].as<std::string>() :
                    "-N 2 -c {threads} --overlap --cpu-bind=none";
            }

            o.cpus = (std::max) (o.threads,
                hpx::threads::get_topology().get_number_of_pus() / 2);

            std::vector<std::string> asked;
            if (vm.count("placement"))
            {
                asked = vm["placement"].as<std::vector<std::string>>();
                for (std::string const& p : asked)
                {
                    if (p != "same-node" && p != "same-domain" &&
                        p != "cross-domain" && p != "two-nodes")
                    {
                        throw std::invalid_argument(hpx::util::format(
                            "--placement {}: same-node, same-domain, "
                            "cross-domain or two-nodes expected",
                            p));
                    }
                    // without a launcher, a run wrapper or a Slurm
                    // allocation the localities would both run on this node
                    // (the children are checked too: see run_child)
                    if (p == "two-nodes" && o.launcher.empty() &&
                        (o.runwrapper.empty() ? !in_slurm :
                                                o.runwrapper == "none"))
                    {
                        throw std::invalid_argument(
                            "--placement two-nodes needs a Slurm allocation "
                            "of two nodes, a run wrapper that places the "
                            "localities on two nodes (--runwrapper) or "
                            "--launcher");
                    }
                }
            }
            else
            {
                asked.push_back("same-node");
                if (in_slurm && slurm_nodes() >= 2)
                    asked.push_back("two-nodes");
            }

            // same-node becomes the layouts the topology allows; where none
            // fits, the localities where HPX puts them (as before the
            // layouts)
            std::vector<node_layout> const layouts =
                same_node_layouts(o.threads, setup.notes);
            auto const add = [&](std::string const& p) {
                if (std::find(placements.begin(), placements.end(), p) ==
                    placements.end())
                {
                    placements.push_back(p);
                }
            };
            for (std::string const& p : asked)
            {
                if (p == "two-nodes")
                {
                    add(p);
                    continue;
                }
                bool found = false;
                for (node_layout const& l : layouts)
                {
                    if (p == "same-node" || p == l.name)
                    {
                        found = true;
                        add(l.name);
                        o.placement_args[l.name] = l.args;
                    }
                }
                if (!found)
                {
                    setup.notes.push_back(hpx::util::format(
                        "--placement {}: no layout fits this node, the "
                        "localities measured where HPX puts them (same-node)",
                        p));
                    add("same-node");
                }
            }
            for (std::string const& p : placements)
            {
                for (node_layout const& l : layouts)
                {
                    if (l.name == p)
                        setup.notes.push_back(l.description);
                }
            }

            if (vm.count("parcel-configurations"))
            {
                parcelports =
                    vm["parcel-configurations"].as<std::vector<std::string>>();
                for (std::string const& pp : parcelports)
                {
                    bool known = false;
#if defined(HPX_HAVE_PARCELPORT_TCP)
                    known = known || pp == "tcp";
#endif
#if defined(HPX_HAVE_PARCELPORT_MPI)
                    known = known || pp == "mpi";
#endif
                    if (!known)
                    {
                        throw std::invalid_argument(hpx::util::format(
                            "--parcel-configurations {}: not a parcelport this "
                            "HPX measures (tcp or mpi, where compiled in)",
                            pp));
                    }
                }
            }
            else
            {
#if defined(HPX_HAVE_PARCELPORT_TCP)
                parcelports.push_back("tcp");
#endif
#if defined(HPX_HAVE_PARCELPORT_MPI)
                parcelports.push_back("mpi");
#endif
            }

            conduits = {"none"};
#if defined(HPX_HAVE_DEVICE_CONDUIT_UCX)
            // with the conduit only where it can move host chunks: otherwise
            // the same measurement as without it
            if (hpx_tune_detail::host_chunks_supported())
                conduits.push_back("ucx");
#endif
            return setup;
        }
    }    // namespace

    area_result tune_parcel(area_context const& context)
    {
        po::variables_map const& vm = context.vm;
        bool const verbose = context.verbose;
        tuning::host_fingerprint& fingerprint = context.fingerprint;

        parcel_setup setup = make_setup(context);
        parcel_run_options& o = setup.o;
        // this node's network before the children, so that the other node's
        // is recorded only where it differs (add_peer_nodes)
        fingerprint.add("parcel_network", tuning::describe_network());
        std::vector<std::string> const& placements = setup.placements;
        std::vector<std::string> const& parcelports = setup.parcelports;
        std::vector<std::string> const& conduits = setup.conduits;

        std::size_t const passes =
            (std::max) (vm["passes"].as<std::size_t>(), std::size_t(1));
        unsigned const seed = vm.count("seed") ? vm["seed"].as<unsigned>() :
                                                 std::random_device{}();

        // every configuration once per pass, each pass in a new random order
        // (changes of the machine during the run then spread over all
        // configurations rather than biasing one)
        struct job
        {
            std::string placement;
            std::string parcelport;
            std::string conduit;
        };
        std::vector<job> configurations;
        for (std::string const& placement : placements)
            for (std::string const& pp : parcelports)
                for (std::string const& conduit : conduits)
                    configurations.push_back(job{placement, pp, conduit});

        std::vector<job> order;
        std::mt19937 random(seed);
        for (std::size_t pass = 0; pass != passes; ++pass)
        {
            std::vector<job> this_pass = configurations;
            std::shuffle(this_pass.begin(), this_pass.end(), random);
            order.insert(order.end(), this_pass.begin(), this_pass.end());
        }
        o.children = order.size();

        area_result result;
        result.comments.push_back(hpx::util::format(
            "parcel: {} passes, the children in random order (--seed {})",
            passes, seed));
        for (std::string const& note : setup.notes)
        {
            result.comments.push_back("parcel: " + note);
            hpx::util::format_to(std::cout, "parcel: {}\n", note);
        }
        bool host_chunk_support = false;
        bool peer_recorded = false;
        std::vector<std::string> measured_names;

        // the passes of each configuration, by placement, parcelport, conduit
        std::map<std::string, std::vector<std::vector<tuning::transfer_point>>>
            measured_passes;
        auto const key = [](job const& j) {
            return hpx::util::format(
                "{}:{}:{}", j.placement, j.parcelport, j.conduit);
        };

        for (job const& j : order)
        {
            ++o.child;
            hpx::util::format_to(std::cout,
                "parcel: [{}/{}] measuring {}, {}, conduit {}\n", o.child,
                o.children, j.placement, j.parcelport, j.conduit)
                << std::flush;
            child_result const r =
                run_child(o, j.parcelport, j.conduit, j.placement);
            std::string const what =
                hpx::util::format("parcel: {}, {}, conduit {}", j.placement,
                    j.parcelport, j.conduit);
            if (!r.complete || r.points.empty())
            {
                result.comments.push_back(
                    what + ": the child failed or gave no measurements");
                hpx::util::format_to(std::cout, "{}: failed\n", what);
                continue;
            }
            host_chunk_support = host_chunk_support || r.host_chunk_support;
            if (std::find(measured_names.begin(), measured_names.end(),
                    key(j)) == measured_names.end())
            {
                measured_names.push_back(key(j));
            }

            // the nodes of the two-node placement that aren't the tool's
            // own (the fingerprint's plain entries), where they differ from
            // it; the tool need not run on the node of locality 0
            if (j.placement == "two-nodes" && !peer_recorded)
            {
                peer_recorded = true;
                tuning::add_peer_nodes(fingerprint, {r.here, r.peer});
            }
            if (verbose)
            {
                for (tuning::transfer_point const& p : r.points)
                {
                    hpx::util::format_to(std::cout,
                        "{}, {} bytes: get {}, set {}, {} conduit chunks per "
                        "round\n",
                        what, p.size, describe(p.get_us, "us"),
                        describe(p.set_us, "us"),
                        number(p.conduit_chunks_per_round));
                }
            }
            measured_passes[key(j)].push_back(r.points);
        }

        // nothing measured: no file (the driver reports what an area throws)
        if (measured_passes.empty())
        {
            throw std::runtime_error(
                "parcel: no child gave measurements (see the messages above)");
        }

        // per placement: the passes combined, then the rules; the layouts of
        // the same node also combined, as the rules for the same node have
        // to hold in every layout
        std::vector<tuning::tuned_setting> written;
        report_writer report;
        std::vector<tuning::layout_measurements> same_node;
        tuning::parcel_rules_result two_nodes;
        bool have_two_nodes = false;
        for (std::string const& placement : placements)
        {
            std::vector<tuning::parcelport_measurements> measured;
            report.begin_placement(placement);
            for (std::string const& pp : parcelports)
            {
                tuning::parcelport_measurements m;
                m.parcelport = pp;
                for (std::string const& conduit : conduits)
                {
                    auto const it =
                        measured_passes.find(key(job{placement, pp, conduit}));
                    if (it == measured_passes.end())
                        continue;
                    // a majority of the passes asked for: a pass whose
                    // child failed counts against it
                    tuning::combined_curve const combined =
                        tuning::combine_passes(it->second, 0.10, passes);
                    if (!combined.unstable.empty())
                    {
                        std::string const line = hpx::util::format(
                            "parcel: {}, {}, conduit {}: no majority of the "
                            "passes agrees within 10% at {} bytes, left out",
                            placement, pp, conduit,
                            hpx::util::format_join(combined.unstable, ", "));
                        result.comments.push_back(line);
                        hpx::util::format_to(std::cout, "{}\n", line);
                    }
                    report.configuration(pp, conduit, it->second, combined);
                    (conduit == "none" ? m.plain : m.conduit) = combined.points;
                    (conduit == "none" ? m.plain_errors : m.conduit_errors) =
                        combined.errors;
                    m.unstable.insert(m.unstable.end(),
                        combined.unstable.begin(), combined.unstable.end());
                }
                measured.push_back(HPX_MOVE(m));
            }

            tuning::parcel_rules_result const rules =
                tuning::derive_parcel_settings(measured);
            if (placement == "two-nodes")
            {
                two_nodes = rules;
                have_two_nodes = true;
            }
            else
            {
                same_node.push_back(
                    tuning::layout_measurements{placement, measured});
            }
            for (std::string const& line : rules.report)
            {
                result.comments.push_back(
                    hpx::util::format("parcel: {}: {}", placement, line));
                hpx::util::format_to(
                    std::cout, "parcel: {}: {}\n", placement, line);
            }
            for (tuning::tuned_setting const& s : rules.settings)
            {
                hpx::util::format_to(std::cout, "parcel: {}: {} = {} ({}{})\n",
                    placement, s.key, s.value, s.reason,
                    s.is_default ? ", HPX's default" : "");
            }
            report.end_placement(rules);
        }

        // the same node's rules over its layouts (with one layout its own)
        tuning::parcel_rules_result same_node_rules;
        if (!same_node.empty())
        {
            same_node_rules = tuning::derive_parcel_settings(same_node);
            std::vector<std::string> names;
            for (tuning::layout_measurements const& l : same_node)
                names.push_back(l.layout);
            report.combined("same_node", names, same_node_rules);
            if (same_node.size() > 1)
            {
                std::string const what = "parcel: same node, every layout: ";
                for (std::string const& line : same_node_rules.report)
                {
                    result.comments.push_back(what + line);
                    hpx::util::format_to(std::cout, "{}{}\n", what, line);
                }
                for (tuning::tuned_setting const& s : same_node_rules.settings)
                {
                    hpx::util::format_to(std::cout, "{}{} = {} ({}{})\n", what,
                        s.key, s.value, s.reason,
                        s.is_default ? ", HPX's default" : "");
                }
            }
        }

        // with settings per destination class a class's section holds only
        // what differs from the plain setting (see settings_per_class);
        // without them one value per setting for all destinations: the
        // two-node placement's where it was measured
        if constexpr (hpx_tune_detail::destination_classes_supported())
        {
            written = tuning::settings_per_class(
                same_node_rules.settings, two_nodes.settings);
        }
        else
        {
            written =
                have_two_nodes ? two_nodes.settings : same_node_rules.settings;
        }

        result.report = report.text(passes, seed);

        // the parcel layer's part of the fingerprint
        add_build_entries(fingerprint, conduits);
        // the measured configurations by placement and parcelport, the
        // conduits joined in their own order ("same-node:tcp:none+ucx"):
        // short enough for one line of the file
        std::vector<std::pair<std::string, std::string>> measured_groups;
        for (std::string const& placement : placements)
        {
            for (std::string const& pp : parcelports)
            {
                std::vector<std::string> joined;
                for (std::string const& c : conduits)
                {
                    if (std::find(measured_names.begin(), measured_names.end(),
                            hpx::util::format("{}:{}:{}", placement, pp, c)) !=
                        measured_names.end())
                    {
                        joined.push_back(c);
                    }
                }
                if (!joined.empty())
                {
                    measured_groups.emplace_back(
                        hpx::util::format("{}:{}", placement, pp),
                        hpx::util::format(
                            "{}", hpx::util::format_join(joined, "+")));
                }
            }
        }
        std::string measured_list;
        for (auto const& [group, conduits_measured] : measured_groups)
        {
            measured_list += hpx::util::format("{}{}:{}",
                measured_list.empty() ? "" : ",", group, conduits_measured);
        }
        fingerprint.add("parcel_measured", measured_list, false);

        if (!host_chunk_support)
        {
            result.comments.push_back(
                "parcel: this HPX doesn't move host chunks through a device "
                "conduit (hpx.parcel.conduit_host_chunks is unknown)");
        }
        result.sections = tuning::to_sections(written);
        return result;
    }

    namespace {

        std::size_t entry_as_size(
            std::vector<std::pair<std::string, std::string>> const& entries,
            std::string const& key, std::size_t const dflt)
        {
            for (auto const& [k, v] : entries)
            {
                if (k == key && !v.empty())
                {
                    try
                    {
                        return std::stoull(v);
                    }
                    catch (std::exception const&)
                    {
                        return dflt;
                    }
                }
            }
            return dflt;
        }

        // the threshold a check's transfers are judged by, for the
        // destination class of the placement where this HPX has settings
        // per class: the conduit's host threshold, at least the zero-copy
        // threshold (smaller chunks are copied into the message); the
        // parent and the child of a check both use it
        std::size_t checked_threshold(
            std::vector<std::pair<std::string, std::string>> const& entries,
            std::string const& cls)
        {
            std::size_t const mib = std::size_t(1) << 20;
            std::string const name =
                hpx_tune_detail::destination_classes_supported() ?
                cls + "_conduit_host_threshold" :
                std::string("conduit_host_threshold");
            return (std::max) (entry_as_size(entries, name, mib),
                entry_as_size(
                    entries, "zero_copy_serialization_threshold", 8192));
        }

        bool is_on(std::string const& value)
        {
            return !value.empty() && value != "0";
        }

        // the same setting: as numbers where both are numbers
        bool same_value(std::string const& a, std::string const& b)
        {
            auto const as_number = [](std::string const& text,
                                       unsigned long long& value) {
                char const* const end = text.data() + text.size();
                auto const [ptr, ec] = std::from_chars(text.data(), end, value);
                return ec == std::errc() && ptr == end && !text.empty();
            };
            unsigned long long va = 0;
            unsigned long long vb = 0;
            if (as_number(a, va) && as_number(b, vb))
                return va == vb;
            return a == b;
        }
    }    // namespace

    verify_result verify_parcel(verify_context const& vc)
    {
        area_context const& context = vc.context;
        parcel_setup setup = make_setup(context);
        parcel_run_options& o = setup.o;
        o.verify_args = {"--hpx:config=" +
            hpx::filesystem::absolute(hpx::filesystem::path(vc.file)).string()};
        o.children = setup.placements.size() * setup.parcelports.size();

        hpx::util::section file;
        file.read(vc.file);

        add_build_entries(context.fingerprint, setup.conduits);

        verify_result result;
        std::vector<std::string> items;
        bool peer_recorded = false;

        for (std::string const& placement : setup.placements)
        {
            for (std::string const& pp : setup.parcelports)
            {
                ++o.child;
                std::string const what =
                    hpx::util::format("{}, {}", placement, pp);
                child_result const r = run_child(o, pp, "verify", placement);
                if (!r.complete || r.local.empty())
                {
                    result.failures.push_back(what + ": the child failed");
                    result.lines.push_back(what + ": the child failed");
                    continue;
                }
                // the other node, as tuning records it, for the driver to
                // compare with the file's
                if (placement == "two-nodes" && !peer_recorded)
                {
                    peer_recorded = true;
                    tuning::add_peer_nodes(
                        context.fingerprint, {r.here, r.peer});
                }
                std::size_t const failures_before = result.failures.size();
                auto const fail = [&](std::string const& text) {
                    result.failures.push_back(what + ": " + text);
                };

                // the entries of this placement's destination class, where
                // this HPX has settings per class
                bool const classes =
                    hpx_tune_detail::destination_classes_supported();
                std::string const cls = hpx_tune_detail::class_of(placement);
                std::string const chunks_name = classes ?
                    cls + "_parcelport_conduit_host_chunks" :
                    std::string("parcelport_conduit_host_chunks");
                std::string const threshold_name = classes ?
                    cls + "_conduit_host_threshold" :
                    std::string("conduit_host_threshold");

                // both localities took the same
                for (std::string const& key : {std::string("conduit"),
                         std::string("conduit_moves_host_memory"), chunks_name,
                         std::string("zero_copy_optimization"), threshold_name,
                         std::string("zero_copy_serialization_threshold")})
                {
                    std::string const a = entry_of(r.local, key);
                    std::string const b = entry_of(r.remote, key);
                    if (!same_value(a, b))
                    {
                        fail(hpx::util::format(
                            "the localities differ in {} ({}, {})", key, a, b));
                    }
                }

                // the runtime took what the file says
                std::vector<std::pair<std::string, std::string>> keys = {
                    {"hpx.parcel.device_conduit", "device_conduit"},
                    {"hpx.parcel.conduit_host_chunks", "conduit_host_chunks"},
                    {hpx::util::format("hpx.parcel.{}.conduit_host_chunks", pp),
                        "parcelport_conduit_host_chunks"},
                    {"hpx.parcel.conduit_host_threshold",
                        "conduit_host_threshold"}};
                if (classes)
                {
                    keys.emplace_back(
                        hpx_tune_detail::key_for_class(
                            hpx::util::format(
                                "hpx.parcel.{}.conduit_host_chunks", pp),
                            cls),
                        chunks_name);
                    keys.emplace_back(
                        hpx_tune_detail::key_for_class(
                            "hpx.parcel.conduit_host_threshold", cls),
                        threshold_name);
                }
                for (auto const& [key, name] : keys)
                {
                    if (!file.has_entry(key))
                        continue;
                    std::string const in_file = file.get_entry(key);
                    std::string const taken = entry_of(r.local, name);
                    if (!same_value(in_file, taken))
                    {
                        fail(hpx::util::format(
                            "{}: the file says {}, the runtime has {}", key,
                            in_file, taken));
                    }
                }

                bool const support =
                    entry_of(r.local, "host_chunk_support") == "1";
                bool const moves =
                    entry_of(r.local, "conduit_moves_host_memory") == "1" &&
                    entry_of(r.remote, "conduit_moves_host_memory") == "1";
                bool const on = is_on(entry_of(r.local, chunks_name)) &&
                    is_on(entry_of(r.remote, chunks_name)) &&
                    entry_of(r.local, "zero_copy_optimization") != "0";
                std::string const conduit = entry_of(r.local, "conduit");
                std::size_t const threshold = checked_threshold(r.local, cls);

                // what the file asks for this parcelport
                std::string const pp_key =
                    hpx::util::format("hpx.parcel.{}.conduit_host_chunks", pp);
                std::string const class_key =
                    hpx_tune_detail::key_for_class(pp_key, cls);
                bool const file_on = classes && file.has_entry(class_key) ?
                    is_on(file.get_entry(class_key)) :
                    file.has_entry(pp_key) ?
                    is_on(file.get_entry(pp_key)) :
                    (file.has_entry("hpx.parcel.conduit_host_chunks") &&
                        is_on(
                            file.get_entry("hpx.parcel.conduit_host_chunks")));
                // settings per destination class that this HPX doesn't read
                if (!classes)
                {
                    for (std::string const& key : {class_key,
                             hpx_tune_detail::key_for_class(
                                 "hpx.parcel.conduit_host_threshold", cls)})
                    {
                        if (file.has_entry(key))
                        {
                            fail(hpx::util::format(
                                "{} = {}: this HPX has no settings per "
                                "destination class and doesn't read it",
                                key, file.get_entry(key)));
                        }
                    }
                }
                if (!support && file_on)
                {
                    fail("the file turns host chunks through the device "
                         "conduit on, which this HPX can't do");
                }
                // (by HPX's defaults host chunks are on, with or without a
                // conduit: a failure only where the file asks for them)
                else if (support && on && !moves && file_on)
                {
                    fail(hpx::util::format(
                        "the file turns host chunks through the device conduit "
                        "on, but no device conduit moves host memory (conduit: "
                        "{})",
                        conduit));
                }

                bool const expected_on = support && moves && on;
                std::string sizes_text;
                std::vector<std::string> sizes_json;
                bool below = false;    // a size below the threshold checked
                bool above = false;    // one at or above it
                for (auto const& c : r.checked)
                {
                    bool const expect = expected_on && c.size >= threshold;
                    (c.size >= threshold ? above : below) = true;
                    sizes_text += hpx::util::format("{}{}: {}/{}",
                        sizes_text.empty() ? "" : ", ", c.size,
                        number(c.chunks_per_get), number(c.chunks_per_set));
                    sizes_json.push_back(
                        tuning::json_object({{"size", std::to_string(c.size)},
                            {"through_conduit", expect ? "true" : "false"},
                            {"chunks_per_get",
                                tuning::json_number(c.chunks_per_get)},
                            {"chunks_per_set",
                                tuning::json_number(c.chunks_per_set)},
                            {"errors", std::to_string(c.errors)}}));
                    if (c.errors != 0)
                    {
                        fail(hpx::util::format(
                            "{} bytes: {} wrong transfers", c.size, c.errors));
                    }
                    // each direction on its own: get (the remote locality
                    // sends) and set (this one sends)
                    for (auto const& [direction, chunks] :
                        {std::pair<char const*, double>{
                             "get", c.chunks_per_get},
                            {"set", c.chunks_per_set}})
                    {
                        if (expect && chunks < 0.5)
                        {
                            fail(hpx::util::format(
                                "{} bytes, {}: through the conduit expected, "
                                "{} chunks per round",
                                c.size, direction, number(chunks)));
                        }
                        else if (!expect && chunks != 0.0)
                        {
                            fail(hpx::util::format(
                                "{} bytes, {}: through the parcelport "
                                "expected, {} chunks per round",
                                c.size, direction, number(chunks)));
                        }
                    }
                }
                // where the conduit is expected from the threshold on, the
                // routing is only known with sizes on both sides of it (the
                // check moves at most 64 MiB)
                if (expected_on && !r.checked.empty() && !(below && above))
                {
                    fail(hpx::util::format(
                        "no size {} the threshold ({} bytes) checked: the "
                        "check moves at most 64 MiB",
                        below ? "at or above" : "below", threshold));
                }
                if (r.checked.empty())
                    fail("no transfers");

                bool const holds = result.failures.size() == failures_before;
                std::string const how = !support ?
                    std::string("this HPX doesn't move host chunks through a "
                                "device conduit") :
                    expected_on ?
                    hpx::util::format("host chunks through {} from {} bytes",
                        conduit, threshold) :
                    std::string("host chunks through the parcelport");
                result.lines.push_back(
                    hpx::util::format("{}: {}: {} ({})", what, how,
                        holds ? "as the file says" : "not as the file says",
                        sizes_text));
                items.push_back(tuning::json_object(
                    {{"placement", tuning::json_string(placement)},
                        {"parcelport", tuning::json_string(pp)},
                        {"conduit", tuning::json_string(conduit)},
                        {"host_chunk_support", support ? "true" : "false"},
                        {"through_conduit_from",
                            expected_on ? std::to_string(threshold) : "null"},
                        {"holds", holds ? "true" : "false"},
                        {"sizes", tuning::json_array(sizes_json)}}));
            }
        }
        result.report =
            tuning::json_object({{"checks", tuning::json_array(items)}});
        return result;
    }

    namespace {

        // the child: measures one configuration from locality 0 to locality 1
        // and writes the measurements to its standard output
        int child_main(po::variables_map& vm)
        {
            std::string const child_prefix = child_line_prefix("parcel");
            std::vector<hpx::id_type> const remotes =
                hpx::find_remote_localities();
            if (remotes.empty())
            {
                hpx::util::format_to(
                    std::cout, "{} error no remote locality\n", child_prefix);
                return hpx::finalize();
            }

            tuning::transfer_options options;
            options.sizes = parse_sizes(vm["sizes"].as<std::string>());
            options.rounds = vm["rounds"].as<std::size_t>();

            hpx::util::format_to(std::cout, "{} host_chunk_support {}\n",
                child_prefix,
                hpx::get_config_entry("hpx.parcel.conduit_host_chunks", "") !=
                        "" ?
                    1 :
                    0);

            // a line per size as soon as it is measured, for the tool's progress
            options.progress = [&child_prefix](
                                   tuning::transfer_point const& p) {
                hpx::util::format_to(std::cout, "{} progress {} {:g} {:g}\n",
                    child_prefix, p.size, p.get_us.median, p.set_us.median)
                    << std::flush;
            };
            std::vector<tuning::transfer_point> const points =
                tuning::measure_transfers(remotes.front(), options);

            // the times with nine significant digits
            auto const summary = [](tuning::summary const& s) {
                return hpx::util::format(
                    "{} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g} {:.9g}", s.count,
                    s.min, s.q1, s.median, s.q3, s.p90, s.max);
            };
            for (tuning::transfer_point const& p : points)
            {
                hpx::util::format_to(std::cout,
                    "{} point {} {} {} {:.9g} {} {:.9g} {:.9g}\n", child_prefix,
                    p.size, summary(p.get_us), summary(p.set_us),
                    p.conduit_chunks_per_round, p.errors,
                    p.conduit_chunks_per_get, p.conduit_chunks_per_set);
            }
            for (auto const& [key, value] : hpx_tune_detail::host_entries())
            {
                hpx::util::format_to(
                    std::cout, "{} here {} {}\n", child_prefix, key, value);
            }
            for (auto const& [key, value] :
                hpx_tune_host_entries_action()(remotes.front()))
            {
                hpx::util::format_to(
                    std::cout, "{} peer {} {}\n", child_prefix, key, value);
            }
            hpx::util::format_to(std::cout, "{} end\n", child_prefix)
                << std::flush;
            return hpx::finalize();
        }

        // a check's child: what both localities took from the file, and
        // the transfers around the threshold (the conduit's chunks per
        // round at each size; 1 through the conduit, 0 through the
        // parcelport)
        int verify_child_main(po::variables_map& vm)
        {
            std::string const child_prefix = child_line_prefix("parcel");
            std::vector<hpx::id_type> const remotes =
                hpx::find_remote_localities();
            if (remotes.empty())
            {
                hpx::util::format_to(
                    std::cout, "{} error no remote locality\n", child_prefix);
                return hpx::finalize();
            }

            auto const local = hpx_tune_detail::verify_entries();
            auto const remote =
                hpx_tune_verify_entries_action()(remotes.front());
            for (auto const& [key, value] : local)
            {
                hpx::util::format_to(
                    std::cout, "{} local {} {}\n", child_prefix, key, value);
            }
            for (auto const& [key, value] : remote)
            {
                hpx::util::format_to(
                    std::cout, "{} remote {} {}\n", child_prefix, key, value);
            }

            // sizes around the threshold the parent judges by (that of the
            // placement's destination class), at most the largest the tool
            // measures
            std::size_t const mib = std::size_t(1) << 20;
            std::size_t const threshold = checked_threshold(local,
                vm.count("destination-class") ?
                    vm["destination-class"].as<std::string>() :
                    std::string("other_nodes"));
            std::vector<std::size_t> sizes = {threshold / 2, threshold - 4096,
                threshold, 2 * threshold, 64 * mib};
            std::sort(sizes.begin(), sizes.end());
            sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
            sizes.erase(std::remove_if(sizes.begin(), sizes.end(),
                            [&](std::size_t const n) { return n > 64 * mib; }),
                sizes.end());

            tuning::transfer_options options;
            options.sizes = sizes;
            options.rounds = 3;
            for (tuning::transfer_point const& p :
                tuning::measure_transfers(remotes.front(), options))
            {
                hpx::util::format_to(std::cout, "{} checked {} {:g} {:g} {}\n",
                    child_prefix, p.size, p.conduit_chunks_per_get,
                    p.conduit_chunks_per_set, p.errors);
            }
            for (auto const& [key, value] : hpx_tune_detail::host_entries())
            {
                hpx::util::format_to(
                    std::cout, "{} here {} {}\n", child_prefix, key, value);
            }
            for (auto const& [key, value] :
                hpx_tune_host_entries_action()(remotes.front()))
            {
                hpx::util::format_to(
                    std::cout, "{} peer {} {}\n", child_prefix, key, value);
            }
            hpx::util::format_to(std::cout, "{} end\n", child_prefix)
                << std::flush;
            return hpx::finalize();
        }
    }    // namespace

    int run_as_child(int argc, char* argv[])
    {
        po::options_description desc("hpx_tune child");
        desc.add(parcel_options());
        hpx::init_params params;
        params.desc_cmdline = desc;

        // --child=parcel:<parcelport>:verify is a check's child
        bool verify = false;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg(argv[i]);
            if (arg.rfind("--child=parcel:", 0) == 0 && arg.size() >= 7 &&
                arg.substr(arg.size() - 7) == ":verify")
            {
                verify = true;
            }
        }
        return hpx::init(
            verify ? verify_child_main : child_main, argc, argv, params);
    }
}    // namespace hpx_tune

// after the idle area (whose measurements the children would disturb) and
// the chunk area (the shorter one)
HPX_TUNE_REGISTER_AREA(parcel,
    hpx_tune::area{"parcel", "tune the parcel layer's settings", 20,
        &hpx_tune::parcel_options, &hpx_tune::tune_parcel,
        &hpx_tune::run_as_child, &hpx_tune::verify_parcel})

#endif
