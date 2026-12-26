//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks the ITT parcel markers with the recording collector of the tracing
// tests. Each locality records its own calls, so the parcel ids received on
// one locality are compared with the ids sent from the other.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tracing.hpp>

#include "itt_test_collector.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

    std::string collector_path;

    std::vector<hpx_itt_test::event> events()
    {
        // The deleter keeps a reference on the collector library while the
        // symbol is in use.
        using fn = std::remove_pointer_t<hpx_itt_test::copy_events_fn>;
        using deleter = hpx::function<void(hpx_itt_test::copy_events_fn)>;
        static auto const copy = []() -> std::shared_ptr<fn> {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::util::plugin::dll lib(collector_path);
            auto [f, d] = lib.get<hpx_itt_test::copy_events_fn, deleter>(
                "hpx_itt_test_copy_events", ec);
            if (ec)
                return nullptr;
            return {f, d};
        }();
        if (!copy)
            return {};

        // Other threads may still be recording, so retry if the list grew,
        // a bounded number of times.
        std::vector<hpx_itt_test::event> ev(copy.get()(nullptr, 0));
        for (int attempt = 0; attempt != 100; ++attempt)
        {
            if (copy.get()(ev.data(), ev.size()) <= ev.size())
                return ev;
            ev.resize(copy.get()(nullptr, 0));
        }
        HPX_TEST_MSG(
            false, "the collector's event list kept outgrowing the copy");
        return {};
    }

    struct parcel_marker
    {
        std::string name;
        std::size_t position = 0;    // in the list of events
        std::size_t thread = 0;
        bool destroyed = false;
        std::map<std::string, std::uint64_t> metadata;
    };

    // Groups the recorded calls by marker id: everything between a parcel
    // marker and the destroy of its id belongs to that marker. Also reports
    // whether ITT created the hpx domain through the collector, which shows
    // the collector is actually in use.
    std::vector<parcel_marker> parcel_markers(bool* collector_used = nullptr)
    {
        std::vector<parcel_marker> result;
        std::map<std::pair<std::uint64_t, std::uint64_t>, std::size_t> open;

        std::vector<hpx_itt_test::event> const ev = events();
        for (std::size_t i = 0; i != ev.size(); ++i)
        {
            auto const& e = ev[i];
            auto const id = std::make_pair(e.d1, e.d2);
            auto const it = open.find(id);
            switch (e.kind)
            {
            case hpx_itt_test::event_kind::domain_create:
                if (collector_used && std::strcmp(e.name, "hpx") == 0)
                    *collector_used = true;
                break;
            case hpx_itt_test::event_kind::marker:
                if (std::strncmp(e.name, "parcel_", 7) == 0)
                {
                    open[id] = result.size();
                    auto& m = result.emplace_back();
                    m.name = e.name;
                    m.position = i;
                    m.thread = e.thread;
                }
                break;
            case hpx_itt_test::event_kind::metadata:
                if (it != open.end())
                    result[it->second].metadata[e.name] = e.value;
                break;
            case hpx_itt_test::event_kind::id_destroy:
                if (it != open.end())
                {
                    result[it->second].destroyed = true;
                    open.erase(it);
                }
                break;
            default:
                break;
            }
        }
        return result;
    }

    using id_set = std::set<std::pair<std::uint64_t, std::uint64_t>>;

    id_set to_set(std::vector<std::uint64_t> const& ids)
    {
        id_set result;
        for (std::size_t i = 0; i + 1 < ids.size(); i += 2)
            result.emplace(ids[i], ids[i + 1]);
        return result;
    }

    auto deadline()
    {
        return std::chrono::steady_clock::now() + std::chrono::seconds(10);
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
void ping() {}
HPX_PLAIN_ACTION(ping)

hpx::parcelset::parcel ping_parcel(hpx::id_type const& dest)
{
    hpx::naming::gid_type gid = dest.get_gid();
    hpx::naming::address addr;
    return hpx::parcelset::parcel(hpx::parcelset::detail::create_parcel::call(
        std::move(gid), std::move(addr), ping_action()));
}

std::size_t bulk(std::vector<char> const& data)
{
    return data.size();
}
HPX_PLAIN_ACTION(bulk)

// A direct action that records when it has run.
constexpr char const* direct_action_ran = "direct_action_ran";

void record_run(std::vector<char> const&)
{
    // Leave time for a parcel_action_done that comes too early.
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    hpx::tracing::frame_mark(direct_action_ran);
}
HPX_PLAIN_DIRECT_ACTION(record_run)

// An object that can move to another locality. Calls through its id are routed
// through AGAS until the caller knows the new address.
struct movable
  : hpx::components::migration_support<hpx::components::component_base<movable>>
{
    [[nodiscard]] hpx::id_type where() const
    {
        return hpx::find_here();
    }

    HPX_DEFINE_COMPONENT_ACTION(movable, where, where_action)

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

using movable_type = hpx::components::component<movable>;
HPX_REGISTER_COMPONENT(movable_type, movable)

using where_action = movable::where_action;
HPX_REGISTER_ACTION_DECLARATION(where_action)
HPX_REGISTER_ACTION(where_action)

constexpr std::uint32_t any_peer = static_cast<std::uint32_t>(-1);

// Parcel ids, as msb/lsb pairs, of this locality's markers named 'name' whose
// peer locality (target of a send or creation, source otherwise) is 'peer'.
std::vector<std::uint64_t> parcel_ids(
    std::string const& name, std::uint32_t peer)
{
    char const* key = name == "parcel_send" || name == "parcel_created" ?
        "target_locality" :
        "source_locality";
    std::vector<std::uint64_t> ids;
    for (auto const& m : parcel_markers())
    {
        // check_markers reports a marker without a parcel id, so skip it here
        // instead of throwing inside the action
        auto const it = m.metadata.find(key);
        auto const msb = m.metadata.find("parcel_id_msb");
        auto const lsb = m.metadata.find("parcel_id_lsb");
        bool const matches =
            peer == any_peer || (it != m.metadata.end() && it->second == peer);
        if (m.name == name && matches && msb != m.metadata.end() &&
            lsb != m.metadata.end())
        {
            ids.push_back(msb->second);
            ids.push_back(lsb->second);
        }
    }
    return ids;
}
HPX_PLAIN_ACTION(parcel_ids)

std::int64_t num_routed()
{
    return hpx::get_runtime_distributed()
        .get_parcel_handler()
        .get_parcel_routed_count(false);
}

// Returns whether every parcel was reported only once as created, and with its
// target unless it was routed through AGAS (the locality that creates such a
// parcel doesn't know where it goes).
bool check_created()
{
    // A parcel is counted as routed shortly after its creation was reported,
    // so wait for the stragglers.
    for (auto const end = deadline();;)
    {
        std::int64_t no_target = 0;
        for (auto const& m : parcel_markers())
        {
            if (m.name == "parcel_created" && m.destroyed &&
                m.metadata.count("target_locality") == 0)
                ++no_target;
        }
        if (no_target <= num_routed())
            break;
        if (std::chrono::steady_clock::now() > end)
            return false;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    std::vector<std::uint64_t> const ids =
        parcel_ids("parcel_created", any_peer);
    return to_set(ids).size() * 2 == ids.size();
}
HPX_PLAIN_ACTION(check_created)

// Ids of the parcels that were created here for the action record_run, in the
// order of their creation.
std::vector<std::uint64_t> record_run_ids()
{
    char const* name =
        hpx::actions::detail::get_action_name<record_run_action>();
    std::uint64_t const value =
        hpx_itt_test::string_value(name, std::strlen(name));

    std::vector<std::uint64_t> ids;
    for (auto const& m : parcel_markers())
    {
        auto const it = m.metadata.find("action");
        if (m.name == "parcel_created" && it != m.metadata.end() &&
            it->second == value)
        {
            ids.push_back(m.metadata.at("parcel_id_msb"));
            ids.push_back(m.metadata.at("parcel_id_lsb"));
        }
    }
    return ids;
}

// Returns what is wrong with the parcel_action_done markers of the parcels
// 'ids', or an empty string. The parcels carried the action record_run and were
// sent one after the other, so the n-th run belongs to the n-th parcel. The
// marker has to come after the action has run, and from the same thread. It is
// missing if the action was run by a new HPX thread.
std::string check_action_done(std::vector<std::uint64_t> const& ids)
{
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::vector<hpx_itt_test::event> const ev = events();
    for (std::size_t i = 0; i != ev.size(); ++i)
    {
        if (ev[i].kind == hpx_itt_test::event_kind::marker &&
            std::strcmp(ev[i].name, direct_action_ran) == 0)
            runs.emplace_back(i, ev[i].thread);
    }
    if (runs.size() * 2 != ids.size())
        return "the number of runs and of parcels differ\n";

    std::map<std::pair<std::uint64_t, std::uint64_t>, std::size_t> parcels;
    for (std::size_t i = 0; i != runs.size(); ++i)
        parcels[std::make_pair(ids[2 * i], ids[2 * i + 1])] = i;

    std::string errors;
    std::vector<std::size_t> num_done(runs.size(), 0);
    for (auto const& m : parcel_markers())
    {
        auto const msb = m.metadata.find("parcel_id_msb");
        auto const lsb = m.metadata.find("parcel_id_lsb");
        if (msb == m.metadata.end() || lsb == m.metadata.end())
            continue;
        auto const it = parcels.find(std::make_pair(msb->second, lsb->second));
        if (it == parcels.end())
            continue;

        auto const& run = runs[it->second];
        if (m.name == "parcel_recv" && m.position > run.first)
            errors += "the action ran before its parcel was received\n";
        if (m.name != "parcel_action_done")
            continue;
        if (++num_done[it->second] != 1)
            errors += "parcel_action_done was reported twice\n";
        if (m.position < run.first)
            errors += "parcel_action_done came before the action has run\n";
        else if (m.thread != run.second)
            errors += "parcel_action_done came from another thread\n";
    }

    // The MPI parcelport handles parcels on HPX threads, which run direct
    // actions themselves. The parcels were sent alternately without and with
    // zero-copy data. These two kinds are scheduled on different paths, so
    // each of them has to report the marker at least once.
    if (hpx::get_config_entry("hpx.parcel.bootstrap", "") == "mpi")
    {
        std::size_t num_done_kind[2] = {0, 0};
        for (std::size_t i = 0; i != num_done.size(); ++i)
            num_done_kind[i % 2] += num_done[i];

        if (num_done_kind[0] == 0)
            errors += "parcel_action_done was not reported for small parcels\n";
        if (num_done_kind[1] == 0)
            errors += "parcel_action_done was not reported for parcels with "
                      "zero-copy data\n";
    }
    return errors;
}
HPX_PLAIN_ACTION(check_action_done)

// Returns what is wrong with this locality's markers, or an empty string.
// Markers whose id is not destroyed yet may still be in flight, so wait for
// those first.
std::string check_markers()
{
    bool collector_used = false;
    std::vector<parcel_marker> markers;
    for (auto const end = deadline();;)
    {
        markers = parcel_markers(&collector_used);
        bool done = true;
        for (auto const& m : markers)
            done = done && m.destroyed;
        if (done || std::chrono::steady_clock::now() > end)
            break;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!collector_used)
        return "ITT did not load the test collector\n";

    std::string errors;
    for (auto const& m : markers)
    {
        if (!m.destroyed)
            errors += m.name + ": id not destroyed\n";
        if (m.metadata.count("parcel_id_msb") == 0 ||
            m.metadata.count("parcel_id_lsb") == 0)
            errors += m.name + ": parcel id missing\n";
        if (m.name == "parcel_send" && m.metadata.count("size") == 0)
            errors += m.name + ": size missing\n";
        if (m.name == "parcel_scheduled" &&
            m.metadata.count("source_thread") == 0)
            errors += m.name + ": source thread missing\n";
        if (m.name == "parcel_created" &&
            m.metadata.count("parent_thread") == 0)
            errors += m.name + ": parent thread missing\n";
        if (m.name == "parcel_created")
        {
            auto const it = m.metadata.find("action");
            if (it == m.metadata.end() || it->second == 0)
                errors += m.name + ": action name missing\n";
        }
    }
    return errors;
}
HPX_PLAIN_ACTION(check_markers)

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), std::size_t(2));
    if (remotes.size() != 2)
        return hpx::finalize();

    hpx::id_type const& peer = remotes.front();
    std::uint32_t const here_id = hpx::get_locality_id();
    std::uint32_t const peer_id = hpx::naming::get_locality_id_from_id(peer);

    // Small parcels are scheduled while they are received; parcels well
    // above the zero-copy threshold are scheduled later, after the receive.
    constexpr std::size_t num_pings = 100;
    constexpr std::size_t num_bulk = 4;
    {
        std::vector<hpx::future<void>> pings;
        for (std::size_t i = 0; i != num_pings; ++i)
            pings.push_back(hpx::async<ping_action>(peer));
        hpx::wait_all(pings);

        std::vector<char> const data(std::size_t(1) << 20, 'x');
        for (std::size_t i = 0; i != num_bulk; ++i)
            HPX_TEST_EQ(bulk_action()(peer, data), data.size());

        // Direct actions, received without and with zero-copy, one after the
        // other.
        for (std::size_t i = 0; i != 10; ++i)
        {
            record_run_action()(peer, std::vector<char>());
            record_run_action()(peer, data);
        }
    }

    // The peer records a receive before it schedules the same parcel, so
    // taking the scheduled ids first means all of them have to be among the
    // received ones taken after.
    std::vector<std::uint64_t> const scheduled =
        parcel_ids_action()(peer, "parcel_scheduled", here_id);
    std::vector<std::uint64_t> const received =
        parcel_ids_action()(peer, "parcel_recv", here_id);

    id_set const received_set = to_set(received);
    HPX_TEST_EQ(received_set.size() * 2, received.size());
    HPX_TEST_LTE(num_pings + num_bulk, received_set.size());

    // The test's registration pins zero-copy on, so these large parcels are
    // received with zero-copy, which defers scheduling their actions: each one
    // gets a scheduled marker.
    id_set const scheduled_set = to_set(scheduled);
    HPX_TEST_LTE(num_bulk, scheduled_set.size());
    for (auto const& id : scheduled_set)
        HPX_TEST_EQ(received_set.count(id), std::size_t(1));

    // A send marker is emitted from the write handler, which may run after
    // the peer has already received the parcel, so wait for the stragglers.
    std::size_t missing = 0;
    for (auto const end = deadline();;)
    {
        id_set const sent = to_set(parcel_ids("parcel_send", peer_id));
        missing = 0;
        for (auto const& id : received_set)
            missing += sent.count(id) == 0 ? 1 : 0;
        if (missing == 0 || std::chrono::steady_clock::now() > end)
            break;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(missing, std::size_t(0));

    // A parcel is created before it is sent, so every received one has a
    // creation marker here.
    id_set const created = to_set(parcel_ids("parcel_created", peer_id));
    for (auto const& id : received_set)
        HPX_TEST_EQ(created.count(id), std::size_t(1));

    // Parcels that are sent without the address of their destination: it is
    // resolved before the creation is reported, on both ways to send parcels.
    auto& handler = hpx::get_runtime_distributed().get_parcel_handler();
    std::vector<hpx::parcelset::parcel> parcels;
    for (std::size_t i = 0; i != 20; ++i)
    {
        handler.put_parcel(ping_parcel(peer));
        parcels.push_back(ping_parcel(peer));
    }
    handler.put_parcels(std::move(parcels));

    // The third locality creates objects that move on to the peer. It also
    // resolves their addresses, so it forwards the parcels that this locality
    // creates for them.
    hpx::id_type const& home = remotes.back();
    for (std::size_t i = 0; i != 10; ++i)
    {
        hpx::id_type const id = hpx::new_<movable>(home).get();
        hpx::components::migrate<movable>(id, peer).get();
        HPX_TEST_EQ(where_action()(id), peer);
    }

    id_set const created_here = to_set(parcel_ids("parcel_created", any_peer));
    std::size_t num_forwarded = 0;
    for (auto const& id :
        to_set(parcel_ids_action()(home, "parcel_send", any_peer)))
        num_forwarded += created_here.count(id);
    HPX_TEST_LT(std::size_t(0), num_forwarded);

    // Everything that is sent was created before, by exactly one locality. This
    // includes the parcels of the startup, which do not go through the
    // parcelhandler.
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    id_set sent;
    for (auto const& l : localities)
        sent.merge(to_set(parcel_ids_action()(l, "parcel_send", any_peer)));

    id_set all_created;
    for (auto const& l : localities)
    {
        HPX_TEST(check_created_action()(l));

        id_set ids = to_set(parcel_ids_action()(l, "parcel_created", any_peer));
        all_created.merge(ids);
        HPX_TEST(ids.empty());    // what is left was created twice
    }
    for (auto const& id : sent)
        HPX_TEST_EQ(all_created.count(id), std::size_t(1));

    std::string const done_errors =
        check_action_done_action()(peer, record_run_ids());
    HPX_TEST_MSG(done_errors.empty(), done_errors.c_str());

    for (auto const& l : localities)
    {
        std::string const errors = check_markers_action()(l);
        HPX_TEST_MSG(errors.empty(), errors.c_str());
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    namespace po = hpx::program_options;
    po::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("collector", po::value<std::string>(),
        "path of the recording ITT collector library");

    // ITT reads its environment during runtime start-up, so the collector
    // path is needed before init. Every locality runs main with the same
    // arguments.
    po::variables_map vm;
    po::store(po::command_line_parser(argc, argv)
                  .options(desc_commandline)
                  .allow_unregistered()
                  .run(),
        vm);
    if (vm.count("collector") == 0)
    {
        HPX_TEST_MSG(false, "--collector=<path to collector library> missing");
        return hpx::util::report_errors();
    }
    collector_path = vm["collector"].as<std::string>();

    // The collector keeps only markers, since a slow start-up would otherwise
    // record millions of background-work calls.
#if defined(_WIN32)
    _putenv_s("INTEL_LIBITTNOTIFY64", collector_path.c_str());
    _putenv_s("INTEL_ITTNOTIFY_GROUPS", "structure");
    _putenv_s("HPX_ITT_TEST_RECORD", "markers");
#else
    ::setenv("INTEL_LIBITTNOTIFY64", collector_path.c_str(), 1);
    ::setenv("INTEL_ITTNOTIFY_GROUPS", "structure", 1);
    ::setenv("HPX_ITT_TEST_RECORD", "markers", 1);
#endif

    hpx::init_params params;
    params.desc_cmdline = desc_commandline;
    params.cfg = {"hpx.use_itt_notify=1"};

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, params), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
#endif
