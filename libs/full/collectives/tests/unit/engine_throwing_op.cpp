//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Distributed error propagation on the direct collectives engine: a throwing
// reducer on one site must fail every site, malformed payload sizes must fail
// every site, and the communicator must remain usable for the next generation.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace hpx::collectives;

constexpr char const* error_marker = "engine_throwing_op_marker";

template <typename T>
void expect_marker_failure(hpx::future<T>&& failure)
{
    try
    {
        failure.get();
        HPX_TEST(false);
    }
    catch (std::exception const& e)
    {
        HPX_TEST_NEQ(
            std::string(e.what()).find(error_marker), std::string::npos);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

template <typename T>
void expect_bad_parameter(hpx::future<T>&& failure)
{
    try
    {
        failure.get();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
    }
    catch (std::exception const& e)
    {
        // Peer sites observe the failure as a transported error message.
        HPX_TEST_NEQ(
            std::string(e.what()).find("bad_parameter"), std::string::npos);
    }
    catch (...)
    {
        HPX_TEST(false);
    }
}

template <typename T>
T site_value(std::uint32_t const site);

template <>
int site_value<int>(std::uint32_t const site)
{
    return static_cast<int>(site) + 1;
}

template <>
std::string site_value<std::string>(std::uint32_t const site)
{
    return std::to_string(site + 1);
}

// Commutative, associative string merge so every all_reduce site agrees on
// the result regardless of the reduction order.
struct sorted_concat
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        std::string result = lhs + rhs;
        std::sort(result.begin(), result.end());
        return result;
    }
};

template <typename T, typename Op>
struct throwing_op
{
    std::shared_ptr<bool> called = std::make_shared<bool>(false);

    T operator()(T const& lhs, T const& rhs) const
    {
        if (!*called)
        {
            *called = true;
            throw std::runtime_error(error_marker);
        }
        return Op{}(lhs, rhs);
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

enum class failure_expectation
{
    must_fail,
    may_fail_or_succeed
};

template <typename T, typename SuccessOp, typename RunFn, typename ExpectedFn>
void test_throwing_reducer(std::uint32_t const site,
    std::uint32_t const throw_site, failure_expectation const expectation,
    RunFn&& run, ExpectedFn&& expected)
{
    {
        auto fut = [&]() -> hpx::future<T> {
            if (site == throw_site)
            {
                return run(throwing_op<T, SuccessOp>{}, generation_arg(1));
            }
            return run(SuccessOp{}, generation_arg(1));
        }();
        if (expectation == failure_expectation::must_fail)
        {
            expect_marker_failure(HPX_MOVE(fut));
        }
        else
        {
            try
            {
                HPX_TEST_EQ(fut.get(), expected(site));
            }
            catch (std::exception const& e)
            {
                HPX_TEST_NEQ(std::string(e.what()).find(error_marker),
                    std::string::npos);
            }
            catch (...)
            {
                HPX_TEST(false);
            }
        }
    }

    {
        hpx::future<T> result = run(SuccessOp{}, generation_arg(2));
        HPX_TEST_EQ(result.get(), expected(site));
    }
}

int all_reduce_expected_int(std::uint32_t const num_sites)
{
    int expected = 0;
    for (std::uint32_t site = 0; site != num_sites; ++site)
    {
        expected += static_cast<int>(site) + 1;
    }
    return expected;
}

std::string all_reduce_expected_string(std::uint32_t const num_sites)
{
    std::string expected;
    for (std::uint32_t site = 0; site != num_sites; ++site)
    {
        expected += site_value<std::string>(site);
    }
    std::sort(expected.begin(), expected.end());
    return expected;
}

std::string inclusive_scan_expected_string(std::uint32_t const site)
{
    std::string expected;
    for (std::uint32_t s = 0; s <= site; ++s)
    {
        expected += site_value<std::string>(s);
    }
    return expected;
}

std::string exclusive_scan_expected_string(std::uint32_t const site)
{
    std::string expected;
    for (std::uint32_t s = 0; s != site; ++s)
    {
        expected += site_value<std::string>(s);
    }
    return expected;
}

void run_site_suite(
    std::uint32_t const site, std::uint32_t const num_sites, char const* mode)
{
    auto const make_communicator = [=](char const* phase) {
        std::string const basename = std::string("/test/engine_throwing_op/") +
            mode + "/" + std::to_string(num_sites) + "/" + phase + "/";
        return create_communicator(hpx::launch::sync, basename.c_str(),
            num_sites_arg(num_sites), this_site_arg(site), generation_arg(),
            root_site_arg(0));
    };

    auto const comm_uses_shm = [](communicator const& comm) {
        auto eng = detail::engine_of(comm);
        HPX_TEST(eng != nullptr);
        if (eng != nullptr)
        {
            eng->ensure_setup_async().get();
        }
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
        return eng != nullptr && eng->has_shm();
#else
        return false;
#endif
    };

    // all_reduce: on SHM, leader 0 folds for all local sites before sending;
    // on flat contiguous-interval recursive multiplying for n == 3, site 1
    // folds excess site 2 in round 0 before exchanging with site 0, so
    // throwing there fails every site; for flat power-of-two n, peers may
    // complete before late poison arrives.
    {
        auto const comm = make_communicator("all_reduce_int");
        bool const shm = comm_uses_shm(comm);
        std::uint32_t const throw_site = (!shm && num_sites == 3u) ? 1u : 0u;
        auto const exp = (shm || num_sites == 3u || site == throw_site) ?
            failure_expectation::must_fail :
            failure_expectation::may_fail_or_succeed;
        int const expected = all_reduce_expected_int(num_sites);
        test_throwing_reducer<int, std::plus<int>>(
            site, throw_site, exp,
            [&](auto op, generation_arg const gen) {
                return all_reduce(comm, site_value<int>(site), HPX_MOVE(op),
                    this_site_arg(site), gen);
            },
            [expected](std::uint32_t) { return expected; });
    }
    {
        auto const comm = make_communicator("all_reduce_string");
        std::uint32_t const throw_site = (num_sites == 3u) ? 1u : 0u;
        auto const exp = (num_sites == 3u || site == throw_site) ?
            failure_expectation::must_fail :
            failure_expectation::may_fail_or_succeed;
        std::string const expected = all_reduce_expected_string(num_sites);
        test_throwing_reducer<std::string, sorted_concat>(
            site, throw_site, exp,
            [&](auto op, generation_arg const gen) {
                return all_reduce(comm, site_value<std::string>(site),
                    HPX_MOVE(op), this_site_arg(site), gen);
            },
            [expected](std::uint32_t) { return expected; });
    }

    // inclusive_scan: on single-node SHM, leader 0 folds for all sites so all
    // sites fail; on flat Kogge-Stone, throwing at site 1 guarantees failure on
    // site 1 and any site >= 3 (which waits for site 1's round-1 send), while
    // site 2 may either complete before late poison or observe the poison.
    {
        auto const comm = make_communicator("inclusive_scan_int");
        bool const shm = comm_uses_shm(comm);
        std::uint32_t const throw_site = shm ? 0u : 1u;
        auto const exp =
            (shm || site == throw_site || site >= throw_site + 2u) ?
            failure_expectation::must_fail :
            failure_expectation::may_fail_or_succeed;
        test_throwing_reducer<int, std::plus<int>>(
            site, throw_site, exp,
            [&](auto op, generation_arg const gen) {
                return inclusive_scan(comm, site_value<int>(site), HPX_MOVE(op),
                    this_site_arg(site), gen);
            },
            [](std::uint32_t const s) {
                int const rank = static_cast<int>(s);
                return (rank + 1) * (rank + 2) / 2;
            });
    }
    {
        auto const comm = make_communicator("inclusive_scan_string");
        std::uint32_t const throw_site = 1u;
        auto const exp = (site == throw_site || site >= throw_site + 2u) ?
            failure_expectation::must_fail :
            failure_expectation::may_fail_or_succeed;
        test_throwing_reducer<std::string, std::plus<std::string>>(
            site, throw_site, exp,
            [&](auto op, generation_arg const gen) {
                return inclusive_scan(comm, site_value<std::string>(site),
                    HPX_MOVE(op), this_site_arg(site), gen);
            },
            [](std::uint32_t const s) {
                return inclusive_scan_expected_string(s);
            });
    }

    // exclusive_scan (no init): on SHM leader 0 folds for all sites; on flat
    // Kogge-Stone, site 0 shifts and site 1 takes without invoking op, so
    // site 2 is the first site that reduces (num_sites >= 3).
    if (num_sites >= 3)
    {
        {
            auto const comm = make_communicator("exclusive_scan_int");
            bool const shm = comm_uses_shm(comm);
            std::uint32_t const throw_site = shm ? 0u : 2u;
            auto const exp =
                (shm || site == throw_site || site >= throw_site + 2u) ?
                failure_expectation::must_fail :
                failure_expectation::may_fail_or_succeed;
            test_throwing_reducer<int, std::plus<int>>(
                site, throw_site, exp,
                [&](auto op, generation_arg const gen) {
                    return exclusive_scan(comm, site_value<int>(site),
                        HPX_MOVE(op), this_site_arg(site), gen);
                },
                [](std::uint32_t const s) {
                    int const rank = static_cast<int>(s);
                    return rank * (rank + 1) / 2;
                });
        }
        {
            auto const comm = make_communicator("exclusive_scan_string");
            std::uint32_t const throw_site = 2u;
            auto const exp = (site == throw_site || site >= throw_site + 2u) ?
                failure_expectation::must_fail :
                failure_expectation::may_fail_or_succeed;
            test_throwing_reducer<std::string, std::plus<std::string>>(
                site, throw_site, exp,
                [&](auto op, generation_arg const gen) {
                    return exclusive_scan(comm, site_value<std::string>(site),
                        HPX_MOVE(op), this_site_arg(site), gen);
                },
                [](std::uint32_t const s) {
                    return exclusive_scan_expected_string(s);
                });
        }
    }

    // exclusive_scan with initial value: site 0 invokes op(init, v0) before
    // sending, so throwing at site 0 poisons every site on both SHM and flat.
    {
        auto const comm = make_communicator("exclusive_scan_init_int_0");
        test_throwing_reducer<int, std::plus<int>>(
            site, 0u, failure_expectation::must_fail,
            [&](auto op, generation_arg const gen) {
                return exclusive_scan(comm, site_value<int>(site), 10,
                    HPX_MOVE(op), this_site_arg(site), gen);
            },
            [](std::uint32_t const s) {
                int const rank = static_cast<int>(s);
                return 10 + rank * (rank + 1) / 2;
            });
    }
    {
        auto const comm = make_communicator("exclusive_scan_init_string_0");
        test_throwing_reducer<std::string, std::plus<std::string>>(
            site, 0u, failure_expectation::must_fail,
            [&](auto op, generation_arg const gen) {
                return exclusive_scan(comm, site_value<std::string>(site),
                    std::string("seed"), HPX_MOVE(op), this_site_arg(site),
                    gen);
            },
            [](std::uint32_t const s) {
                return std::string("seed") + exclusive_scan_expected_string(s);
            });
    }

    // scatter with an undersized root payload, then a valid generation.
    {
        auto const comm = make_communicator("scatter_int");
        if (site == 0)
        {
            auto failure = scatter_to(comm, std::vector<int>(num_sites - 1),
                this_site_arg(site), generation_arg(1));
            expect_bad_parameter(HPX_MOVE(failure));
        }
        else
        {
            auto failure =
                scatter_from<int>(comm, this_site_arg(site), generation_arg(1));
            expect_bad_parameter(HPX_MOVE(failure));
        }

        if (site == 0)
        {
            std::vector<int> vals(num_sites);
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                vals[s] = 42 + static_cast<int>(s);
            }
            auto result = scatter_to(
                comm, HPX_MOVE(vals), this_site_arg(site), generation_arg(2));
            HPX_TEST_EQ(result.get(), 42 + static_cast<int>(site));
        }
        else
        {
            auto result =
                scatter_from<int>(comm, this_site_arg(site), generation_arg(2));
            HPX_TEST_EQ(result.get(), 42 + static_cast<int>(site));
        }
    }

    // all_to_all with an undersized row on site 0, then a valid generation.
    {
        auto const comm = make_communicator("all_to_all_int");
        {
            std::vector<int> vals;
            if (site == 0)
            {
                vals.assign(num_sites - 1, 0);
            }
            else
            {
                vals.resize(num_sites);
                for (std::uint32_t p = 0; p != num_sites; ++p)
                {
                    vals[p] = static_cast<int>(site * 100 + p + 1);
                }
            }
            auto failure = all_to_all(
                comm, HPX_MOVE(vals), this_site_arg(site), generation_arg(1));
            expect_bad_parameter(HPX_MOVE(failure));
        }
        {
            std::vector<int> vals(num_sites);
            for (std::uint32_t p = 0; p != num_sites; ++p)
            {
                vals[p] = static_cast<int>(site * 100 + p + 1);
            }
            std::vector<int> expected(num_sites);
            for (std::uint32_t from = 0; from != num_sites; ++from)
            {
                expected[from] = static_cast<int>(from * 100 + site + 1);
            }
            auto result = all_to_all(
                comm, HPX_MOVE(vals), this_site_arg(site), generation_arg(2));
            std::vector<int> const actual = result.get();
            HPX_TEST_EQ(actual.size(), expected.size());
            std::size_t const n = (std::min) (actual.size(), expected.size());
            for (std::size_t i = 0; i != n; ++i)
            {
                HPX_TEST_EQ(actual[i], expected[i]);
            }
        }
    }
}

// m7: Focused unit checks for the sharded registry's retirement ring wrap,
// cancellation before/during active entries, and early error upgrade.
void test_registry_lifecycle()
{
    namespace eng = hpx::collectives::detail::engine;

    eng::comm_key const synth_comm{0x5A17C0DEULL, 0x12345678ULL};

    // 1. Retiring >128 entries on a single shard wraps the bounded retirement
    //    ring cleanly, evicting the oldest entries while keeping recent ones
    //    retired.
    {
        constexpr std::size_t ring_test_count = 200;
        eng::registry_key const seed{synth_comm, 0u, 1u,
            eng::op_kind::all_reduce, eng::msg_phase::shm_claim};
        std::size_t const target_shard = eng::registry_key::hash{}(seed) & 63U;

        std::vector<eng::registry_key> same_shard_keys;
        same_shard_keys.reserve(ring_test_count);
        for (std::uint64_t g = 1; same_shard_keys.size() < ring_test_count; ++g)
        {
            eng::registry_key const k{synth_comm, 0u, g,
                eng::op_kind::all_reduce, eng::msg_phase::shm_claim};
            if ((eng::registry_key::hash{}(k) & 63U) == target_shard)
            {
                same_shard_keys.push_back(k);
            }
        }

        for (auto const& k : same_shard_keys)
        {
            HPX_TEST(eng::registry_claim_once(k));
            HPX_TEST(!eng::registry_claim_once(k));
            eng::registry_release_claim(k);
            HPX_TEST(!eng::registry_claim_once(k));
        }

        // Oldest key has been evicted from the 128-slot ring; newest remains
        // retired.
        HPX_TEST(eng::registry_claim_once(same_shard_keys.front()));
        eng::registry_release_claim(same_shard_keys.front());
        HPX_TEST(!eng::registry_claim_once(same_shard_keys.back()));
    }

    // 2. registry_cancel_entry both before an entry exists and while an active
    //    entry (claim or overflow_box) is present.
    {
        auto make_overflow_int = [](eng::registry_key const& k)
            -> std::shared_ptr<eng::registry_entry> {
            return std::make_shared<eng::overflow_box<int>>(k);
        };

        eng::registry_key const k_before{synth_comm, 1u, 100001u,
            eng::op_kind::all_reduce, eng::msg_phase::inter_node};
        eng::registry_cancel_entry(k_before);
        HPX_TEST(!eng::registry_claim_once(k_before));
        auto const res_before = eng::registry_acquire_entry(k_before,
            eng::registry_entry_kind::overflow, &typeid(int),
            make_overflow_int);
        HPX_TEST(res_before.status == eng::acquire_status::retired);
        HPX_TEST(res_before.entry == nullptr);

        eng::registry_key const k_active_claim{synth_comm, 1u, 100002u,
            eng::op_kind::broadcast, eng::msg_phase::shm_claim};
        HPX_TEST(eng::registry_claim_once(k_active_claim));
        eng::registry_cancel_entry(k_active_claim);
        HPX_TEST(!eng::registry_claim_once(k_active_claim));

        eng::registry_key const k_active_box{synth_comm, 1u, 100003u,
            eng::op_kind::broadcast, eng::msg_phase::shm_down_overflow};
        auto box = eng::acquire_overflow_box<int>(synth_comm, 1u, 100003u,
            eng::op_kind::broadcast, eng::msg_phase::shm_down_overflow);
        HPX_TEST(box != nullptr);
        eng::registry_cancel_entry(k_active_box);
        auto const res_after = eng::registry_acquire_entry(k_active_box,
            eng::registry_entry_kind::overflow, &typeid(int),
            make_overflow_int);
        HPX_TEST(res_after.status == eng::acquire_status::retired);
        HPX_TEST(res_after.entry == nullptr);
    }

    // 3. Early error delivery before consumer registration: both overflow_box
    //    and op_state upgrade the pending_error placeholder immediately.
    {
        eng::msg_header hdr{};
        hdr.comm = synth_comm;
        hdr.generation = 200001u;
        hdr.round = 0u;
        hdr.sender = 2u;
        hdr.dest_site = 0u;
        hdr.kind = eng::op_kind::all_reduce;
        hdr.phase = eng::msg_phase::shm_up_overflow;
        hdr.flags = eng::msg_flags::error;

        eng::registry_deliver_error(hdr, "early_overflow_error_marker");

        auto box = eng::acquire_overflow_box<int>(synth_comm, 0u, 200001u,
            eng::op_kind::all_reduce, eng::msg_phase::shm_up_overflow);
        HPX_TEST(box != nullptr);
        HPX_TEST(box->has_any());
        HPX_TEST(box->has_error());

        auto const arrivals = box->take_all();
        HPX_TEST_EQ(arrivals.size(), std::size_t{1});
        if (arrivals.size() == 1)
        {
            HPX_TEST(arrivals[0].is_error);
            HPX_TEST_EQ(arrivals[0].sender, std::uint32_t{2});
            HPX_TEST_EQ(arrivals[0].error_msg,
                std::string("early_overflow_error_marker"));
        }
        box->release();
    }
    {
        eng::msg_header hdr{};
        hdr.comm = synth_comm;
        hdr.generation = 200002u;
        hdr.round = 0u;
        hdr.sender = 1u;
        hdr.dest_site = 0u;
        hdr.kind = eng::op_kind::all_reduce;
        hdr.phase = eng::msg_phase::mailbox;
        hdr.flags = eng::msg_flags::error;

        eng::registry_deliver_error(hdr, "early_op_error_marker");

        auto make_op_int = [](eng::registry_key const& k)
            -> std::shared_ptr<eng::registry_entry> {
            return std::make_shared<eng::op_state<int>>(k);
        };
        auto res = eng::registry_acquire_entry(
            hdr.key(), eng::registry_entry_kind::op, &typeid(int), make_op_int);
        HPX_TEST(res.status == eng::acquire_status::ok);
        HPX_TEST(res.entry != nullptr);

        auto state =
            std::static_pointer_cast<eng::op_state<int>>(HPX_MOVE(res.entry));
        hpx::promise<void> done_promise;
        auto done_future = done_promise.get_future();

        auto prog = std::make_shared<eng::program const>(
            eng::recursive_multiplying(2u, 0u));
        hpx::id_type const here_id =
            hpx::naming::get_id_from_locality_id(hpx::get_locality_id());

        eng::op_state<int>::start_config cfg{};
        cfg.key = hdr.key();
        cfg.prog = HPX_MOVE(prog);
        cfg.route = [here_id](std::uint32_t peer) {
            return eng::peer_route{here_id, peer};
        };
        cfg.send_fn = [](hpx::id_type const&, eng::msg_header const&,
                          eng::message_payload<int>) {};
        cfg.value.emplace(42);
        cfg.reducer = eng::make_reducer<int>(std::plus<int>{});
        cfg.completion = [p = HPX_MOVE(done_promise)](eng::op_state<int>*,
                             std::exception_ptr ep) mutable {
            if (ep)
            {
                p.set_exception(HPX_MOVE(ep));
            }
            else
            {
                p.set_value();
            }
        };

        HPX_TEST(state->start(HPX_MOVE(cfg)));
        try
        {
            done_future.get();
            HPX_TEST(false);
        }
        catch (std::exception const& e)
        {
            HPX_TEST_NEQ(std::string(e.what()).find("early_op_error_marker"),
                std::string::npos);
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }
}

void test_local_sites()
{
    constexpr std::uint32_t num_sites = 3;

    std::vector<hpx::future<void>> tasks;
    tasks.reserve(num_sites);

    for (std::uint32_t site = 0; site != num_sites; ++site)
    {
        tasks.push_back(
            hpx::async([site]() { run_site_suite(site, num_sites, "local"); }));
    }

    for (auto& task : tasks)
    {
        task.get();
    }
}

int hpx_main()
{
    std::uint32_t const here = hpx::get_locality_id();
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);

    if (num_localities >= 2)
    {
        run_site_suite(here, num_localities, "dist");
    }

    if (here == 0)
    {
        test_registry_lifecycle();
        test_local_sites();
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {
        "hpx.lcos.collectives.engine!=direct", "hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
