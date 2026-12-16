//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace hpx::collectives;

struct vector_u64_sum
{
    std::vector<std::uint64_t> operator()(std::vector<std::uint64_t> const& lhs,
        std::vector<std::uint64_t> const& rhs) const
    {
        std::size_t const n = (std::max) (lhs.size(), rhs.size());
        std::vector<std::uint64_t> out(n, 0);
        for (std::size_t i = 0; i != lhs.size(); ++i)
        {
            out[i] += lhs[i];
        }
        for (std::size_t i = 0; i != rhs.size(); ++i)
        {
            out[i] += rhs[i];
        }
        return out;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

namespace {

    constexpr std::size_t oversized_u64_count = 40;    // 320 B > 256 B slot

    struct u64_expectation
    {
        hpx::future<std::uint64_t> fut;
        std::uint64_t expected;
    };

    struct vec_u64_expectation
    {
        hpx::future<std::vector<std::uint64_t>> fut;
        std::vector<std::uint64_t> expected;
    };

    void check_vec_eq(std::vector<std::uint64_t> const& actual,
        std::vector<std::uint64_t> const& expected)
    {
        HPX_TEST_EQ(actual.size(), expected.size());
        std::size_t const n = (std::min) (actual.size(), expected.size());
        for (std::size_t i = 0; i != n; ++i)
        {
            HPX_TEST_EQ(actual[i], expected[i]);
        }
    }

    void run_concurrent_mixed_80(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root)
    {
        auto const eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);

        constexpr std::uint64_t total_generations = 80;

        std::vector<u64_expectation> u64_checks;
        std::vector<vec_u64_expectation> vec_checks;
        std::vector<hpx::future<void>> void_checks;

        u64_checks.reserve(total_generations);
        vec_checks.reserve(total_generations);
        void_checks.reserve(total_generations);

        // Even sites launch g = 1..80 ascending; odd sites launch g = 80..1
        // descending so generations arrive out of order across the ring.
        auto launch_generation = [&](std::uint64_t const g) {
            switch (g % 10)
            {
            case 0:
            {
                if ((g / 10) % 2 == 0)
                {
                    std::uint64_t const local = g * 100 + site + 1;
                    std::uint64_t expected = 0;
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected += g * 100 + s + 1;
                    }
                    u64_checks.push_back(
                        {all_reduce(comm, local, std::plus<std::uint64_t>{},
                             this_site_arg(site), generation_arg(g)),
                            expected});
                }
                else
                {
                    std::vector<std::uint64_t> local(oversized_u64_count);
                    std::vector<std::uint64_t> expected(oversized_u64_count, 0);
                    for (std::size_t k = 0; k != oversized_u64_count; ++k)
                    {
                        local[k] = g * 10 + site + k + 1;
                        for (std::uint32_t s = 0; s != num_sites; ++s)
                        {
                            expected[k] += g * 10 + s + k + 1;
                        }
                    }
                    vec_checks.push_back(
                        {all_reduce(comm, std::move(local), vector_u64_sum{},
                             this_site_arg(site), generation_arg(g)),
                            std::move(expected)});
                }
                break;
            }
            case 1:
            {
                if ((g / 10) % 2 == 0)
                {
                    std::uint64_t const expected = g * 1000 + 7;
                    if (site == root)
                    {
                        u64_checks.push_back(
                            {broadcast_to(comm, expected, this_site_arg(site),
                                 generation_arg(g)),
                                expected});
                    }
                    else
                    {
                        u64_checks.push_back(
                            {broadcast_from<std::uint64_t>(
                                 comm, this_site_arg(site), generation_arg(g)),
                                expected});
                    }
                }
                else
                {
                    std::vector<std::uint64_t> expected(oversized_u64_count);
                    for (std::size_t k = 0; k != oversized_u64_count; ++k)
                    {
                        expected[k] = g * 100 + k + 3;
                    }
                    if (site == root)
                    {
                        auto send_val = expected;
                        vec_checks.push_back(
                            {broadcast_to(comm, std::move(send_val),
                                 this_site_arg(site), generation_arg(g)),
                                std::move(expected)});
                    }
                    else
                    {
                        vec_checks.push_back(
                            {broadcast_from<std::vector<std::uint64_t>>(
                                 comm, this_site_arg(site), generation_arg(g)),
                                std::move(expected)});
                    }
                }
                break;
            }
            case 2:
            {
                std::uint64_t const local =
                    g * 50 + static_cast<std::uint64_t>(site) * 3 + 1;
                std::vector<std::uint64_t> expected(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected[s] =
                        g * 50 + static_cast<std::uint64_t>(s) * 3 + 1;
                }
                vec_checks.push_back(
                    {all_gather(
                         comm, local, this_site_arg(site), generation_arg(g)),
                        std::move(expected)});
                break;
            }
            case 3:
            {
                std::uint64_t const local =
                    g * 70 + static_cast<std::uint64_t>(site) * 5 + 2;
                if (site == root)
                {
                    std::vector<std::uint64_t> expected(num_sites);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected[s] =
                            g * 70 + static_cast<std::uint64_t>(s) * 5 + 2;
                    }
                    vec_checks.push_back(
                        {gather_here(comm, local, this_site_arg(site),
                             generation_arg(g)),
                            std::move(expected)});
                }
                else
                {
                    void_checks.push_back(gather_there(
                        comm, local, this_site_arg(site), generation_arg(g)));
                }
                break;
            }
            case 4:
            {
                std::uint64_t const expected =
                    g * 90 + static_cast<std::uint64_t>(site) * 7 + 3;
                if (site == root)
                {
                    std::vector<std::uint64_t> vals(num_sites);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        vals[s] =
                            g * 90 + static_cast<std::uint64_t>(s) * 7 + 3;
                    }
                    u64_checks.push_back(
                        {scatter_to(comm, std::move(vals), this_site_arg(site),
                             generation_arg(g)),
                            expected});
                }
                else
                {
                    u64_checks.push_back(
                        {scatter_from<std::uint64_t>(
                             comm, this_site_arg(site), generation_arg(g)),
                            expected});
                }
                break;
            }
            case 5:
            {
                std::vector<std::uint64_t> vals(num_sites);
                std::vector<std::uint64_t> expected(num_sites);
                for (std::uint32_t peer = 0; peer != num_sites; ++peer)
                {
                    vals[peer] = g * 1000 +
                        static_cast<std::uint64_t>(site) * 100 + peer;
                    expected[peer] = g * 1000 +
                        static_cast<std::uint64_t>(peer) * 100 + site;
                }
                vec_checks.push_back(
                    {all_to_all(comm, std::move(vals), this_site_arg(site),
                         generation_arg(g)),
                        std::move(expected)});
                break;
            }
            case 6:
            {
                std::uint64_t const local = g * 10 + site + 1;
                std::uint64_t expected = 0;
                for (std::uint32_t s = 0; s <= site; ++s)
                {
                    expected += g * 10 + s + 1;
                }
                u64_checks.push_back(
                    {inclusive_scan(comm, local, std::plus<std::uint64_t>{},
                         this_site_arg(site), generation_arg(g)),
                        expected});
                break;
            }
            case 7:
            {
                std::uint64_t const local = g * 10 + site + 1;
                std::uint64_t prefix = 0;
                for (std::uint32_t s = 0; s != site; ++s)
                {
                    prefix += g * 10 + s + 1;
                }
                if ((g / 10) % 2 == 0)
                {
                    u64_checks.push_back(
                        {exclusive_scan(comm, local, std::plus<std::uint64_t>{},
                             this_site_arg(site), generation_arg(g)),
                            prefix});
                }
                else
                {
                    std::uint64_t const init = g * 3 + 5;
                    u64_checks.push_back(
                        {exclusive_scan(comm, local, init,
                             std::plus<std::uint64_t>{}, this_site_arg(site),
                             generation_arg(g)),
                            init + prefix});
                }
                break;
            }
            case 8:
            {
                void_checks.push_back(
                    barrier(comm, this_site_arg(site), generation_arg(g)));
                break;
            }
            case 9:
            {
                std::uint64_t const local =
                    g * 30 + static_cast<std::uint64_t>(site) * 2 + 1;
                if (site == root)
                {
                    std::uint64_t expected = 0;
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected +=
                            g * 30 + static_cast<std::uint64_t>(s) * 2 + 1;
                    }
                    u64_checks.push_back(
                        {reduce_here(comm, local, std::plus<std::uint64_t>{},
                             this_site_arg(site), generation_arg(g)),
                            expected});
                }
                else
                {
                    void_checks.push_back(reduce_there(
                        comm, local, this_site_arg(site), generation_arg(g)));
                }
                break;
            }
            default:
                HPX_TEST(false);
                break;
            }
        };

        if (site % 2 == 0)
        {
            for (std::uint64_t g = 1; g <= total_generations; ++g)
            {
                launch_generation(g);
            }
        }
        else
        {
            for (std::uint64_t g = total_generations; g >= 1; --g)
            {
                launch_generation(g);
            }
        }

        HPX_TEST_EQ(u64_checks.size() + vec_checks.size() + void_checks.size(),
            static_cast<std::size_t>(total_generations));

        for (auto& check : u64_checks)
        {
            HPX_TEST_EQ(check.fut.get(), check.expected);
        }
        for (auto& check : vec_checks)
        {
            check_vec_eq(check.fut.get(), check.expected);
        }
        for (auto& fut : void_checks)
        {
            fut.get();
        }
    }

    // Explicit ring-slot aliasing deadlock test with slot_depth = 8:
    // generations g, g+8, g+16, g+24 all alias onto the exact same SHM slot.
    void run_slot_aliasing_deadlock_test(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root)
    {
        auto const eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);

        auto expected_sum = [num_sites](std::uint64_t const g) {
            std::uint64_t sum = 0;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                sum += g * 100 + s + 1;
            }
            return sum;
        };

        // Case A (slot 0, gens {1, 9, 17, 25}, all_reduce):
        // Even sites (including site 0) launch 1 -> 9 -> 17 -> 25 without
        // waiting; odd sites (including site 1) launch 25 and await it before
        // even launching 17, then 9, then 1.
        {
            constexpr std::uint64_t forward_gens[4] = {1, 9, 17, 25};
            constexpr std::uint64_t reverse_gens[4] = {25, 17, 9, 1};

            if (site % 2 == 0)
            {
                std::vector<u64_expectation> pending;
                pending.reserve(4);
                for (std::uint64_t const g : forward_gens)
                {
                    pending.push_back(
                        {all_reduce(comm, g * 100 + site + 1,
                             std::plus<std::uint64_t>{}, this_site_arg(site),
                             generation_arg(g)),
                            expected_sum(g)});
                }
                for (auto& p : pending)
                {
                    HPX_TEST_EQ(p.fut.get(), p.expected);
                }
            }
            else
            {
                for (std::uint64_t const g : reverse_gens)
                {
                    std::uint64_t const res = all_reduce(comm,
                        g * 100 + site + 1, std::plus<std::uint64_t>{},
                        this_site_arg(site), generation_arg(g))
                                                  .get();
                    HPX_TEST_EQ(res, expected_sum(g));
                }
            }
        }

        // Case B (slot 1, gens {2, 10, 18, 26}, all_reduce, reversed leader
        // role): followers fill up_slot(r, slot 1) with gen 2 and immediately
        // issue 10, 18, 26, while leader (site 0) awaits gen 26 before ever
        // entering gen 18, 10, or 2.
        {
            constexpr std::uint64_t forward_gens[4] = {2, 10, 18, 26};
            constexpr std::uint64_t reverse_gens[4] = {26, 18, 10, 2};

            if (site == root)
            {
                for (std::uint64_t const g : reverse_gens)
                {
                    std::uint64_t const res = all_reduce(comm,
                        g * 100 + site + 1, std::plus<std::uint64_t>{},
                        this_site_arg(site), generation_arg(g))
                                                  .get();
                    HPX_TEST_EQ(res, expected_sum(g));
                }
            }
            else
            {
                std::vector<u64_expectation> pending;
                pending.reserve(4);
                for (std::uint64_t const g : forward_gens)
                {
                    pending.push_back(
                        {all_reduce(comm, g * 100 + site + 1,
                             std::plus<std::uint64_t>{}, this_site_arg(site),
                             generation_arg(g)),
                            expected_sum(g)});
                }
                for (auto& p : pending)
                {
                    HPX_TEST_EQ(p.fut.get(), p.expected);
                }
            }
        }

        // Case C (slot 2, gens {3, 11, 19, 27}, broadcast):
        // Root publishes gen 3 into bcast_slot(slot 2) and immediately launches
        // 11, 19, 27; followers block on gen 27 before entering 19, 11, or 3.
        {
            constexpr std::uint64_t forward_gens[4] = {3, 11, 19, 27};
            constexpr std::uint64_t reverse_gens[4] = {27, 19, 11, 3};

            if (site == root)
            {
                std::vector<u64_expectation> pending;
                pending.reserve(4);
                for (std::uint64_t const g : forward_gens)
                {
                    std::uint64_t const val = g * 555 + 11;
                    pending.push_back(
                        {broadcast_to(
                             comm, val, this_site_arg(site), generation_arg(g)),
                            val});
                }
                for (auto& p : pending)
                {
                    HPX_TEST_EQ(p.fut.get(), p.expected);
                }
            }
            else
            {
                for (std::uint64_t const g : reverse_gens)
                {
                    std::uint64_t const res = broadcast_from<std::uint64_t>(
                        comm, this_site_arg(site), generation_arg(g))
                                                  .get();
                    HPX_TEST_EQ(res, g * 555 + 11);
                }
            }
        }

        // Case D (slot 3, gens {4, 12, 20, 28}, inclusive_scan):
        // Exercises down_slot aliasing across even/odd sites.
        {
            constexpr std::uint64_t forward_gens[4] = {4, 12, 20, 28};
            constexpr std::uint64_t reverse_gens[4] = {28, 20, 12, 4};

            auto expected_prefix = [site](std::uint64_t const g) {
                std::uint64_t acc = 0;
                for (std::uint32_t s = 0; s <= site; ++s)
                {
                    acc += g * 20 + s + 1;
                }
                return acc;
            };

            if (site % 2 == 0)
            {
                std::vector<u64_expectation> pending;
                pending.reserve(4);
                for (std::uint64_t const g : forward_gens)
                {
                    pending.push_back(
                        {inclusive_scan(comm, g * 20 + site + 1,
                             std::plus<std::uint64_t>{}, this_site_arg(site),
                             generation_arg(g)),
                            expected_prefix(g)});
                }
                for (auto& p : pending)
                {
                    HPX_TEST_EQ(p.fut.get(), p.expected);
                }
            }
            else
            {
                for (std::uint64_t const g : reverse_gens)
                {
                    std::uint64_t const res = inclusive_scan(comm,
                        g * 20 + site + 1, std::plus<std::uint64_t>{},
                        this_site_arg(site), generation_arg(g))
                                                  .get();
                    HPX_TEST_EQ(res, expected_prefix(g));
                }
            }
        }

        barrier(comm, this_site_arg(site), generation_arg(100)).get();
    }

    // m8: Copy a freshly created communicator (whose lazy setup has not yet
    // executed) across concurrent tasks that simultaneously launch distinct
    // explicit generations.
    void run_concurrent_first_calls_on_copies(communicator comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        bool const verify_not_ready_before_start)
    {
        if (verify_not_ready_before_start)
        {
            auto const eng = hpx::collectives::detail::engine_of(comm);
            HPX_TEST(eng != nullptr);
            HPX_TEST(!eng->is_setup_ready());
        }

        constexpr std::uint64_t num_tasks = 8;
        std::vector<hpx::future<void>> tasks;
        tasks.reserve(num_tasks);

        for (std::uint64_t t = 0; t != num_tasks; ++t)
        {
            std::uint64_t const g = t + 1;
            communicator copy = comm;
            tasks.push_back(hpx::async(
                [copy = HPX_MOVE(copy), num_sites, site, g]() mutable {
                    switch (g % 4)
                    {
                    case 0:
                    {
                        std::uint64_t const val = g * 100 + site + 1;
                        std::uint64_t expected = 0;
                        for (std::uint32_t s = 0; s != num_sites; ++s)
                        {
                            expected += g * 100 + s + 1;
                        }
                        std::uint64_t const res =
                            all_reduce(copy, val, std::plus<std::uint64_t>{},
                                this_site_arg(site), generation_arg(g))
                                .get();
                        HPX_TEST_EQ(res, expected);
                        break;
                    }
                    case 1:
                    {
                        std::uint64_t const expected = g * 777 + 5;
                        std::uint64_t const res = (site == 0) ?
                            broadcast_to(copy, expected, this_site_arg(site),
                                generation_arg(g))
                                .get() :
                            broadcast_from<std::uint64_t>(
                                copy, this_site_arg(site), generation_arg(g))
                                .get();
                        HPX_TEST_EQ(res, expected);
                        break;
                    }
                    case 2:
                    {
                        std::uint64_t const val = g * 30 + site;
                        std::vector<std::uint64_t> expected(num_sites);
                        for (std::uint32_t s = 0; s != num_sites; ++s)
                        {
                            expected[s] = g * 30 + s;
                        }
                        auto const res = all_gather(
                            copy, val, this_site_arg(site), generation_arg(g))
                                             .get();
                        check_vec_eq(res, expected);
                        break;
                    }
                    case 3:
                    {
                        std::uint64_t const val = g * 10 + site + 1;
                        std::uint64_t expected = 0;
                        for (std::uint32_t s = 0; s <= site; ++s)
                        {
                            expected += g * 10 + s + 1;
                        }
                        std::uint64_t const res = inclusive_scan(copy, val,
                            std::plus<std::uint64_t>{}, this_site_arg(site),
                            generation_arg(g))
                                                      .get();
                        HPX_TEST_EQ(res, expected);
                        break;
                    }
                    default:
                        HPX_TEST(false);
                        break;
                    }
                }));
        }

        for (auto& f : tasks)
        {
            f.get();
        }

        auto const eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);
        HPX_TEST(eng->is_setup_ready());
    }

    void test_local_4_sites()
    {
        constexpr std::uint32_t local_sites = 4;

        std::vector<hpx::future<void>> tasks;
        tasks.reserve(local_sites);

        for (std::uint32_t site = 0; site != local_sites; ++site)
        {
            tasks.push_back(hpx::async([site]() {
                auto comm_mixed = create_communicator(hpx::launch::sync,
                    "/test/engine_concurrent/local_mixed/",
                    num_sites_arg(local_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                run_concurrent_mixed_80(comm_mixed, local_sites, site, 0);

                auto comm_alias = create_communicator(hpx::launch::sync,
                    "/test/engine_concurrent/local_alias/",
                    num_sites_arg(local_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                run_slot_aliasing_deadlock_test(
                    comm_alias, local_sites, site, 0);

                auto comm_first_sync = create_communicator(hpx::launch::sync,
                    "/test/engine_concurrent/local_first_sync/",
                    num_sites_arg(local_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                run_concurrent_first_calls_on_copies(
                    comm_first_sync, local_sites, site, true);

                auto comm_first_async = create_communicator(
                    "/test/engine_concurrent/local_first_async/",
                    num_sites_arg(local_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                run_concurrent_first_calls_on_copies(
                    comm_first_async, local_sites, site, false);
            }));
        }

        for (auto& f : tasks)
        {
            f.get();
        }
    }
}    // namespace

int hpx_main()
{
    std::uint32_t const here = hpx::get_locality_id();
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);

    if (num_localities >= 2)
    {
        auto comm_mixed = create_communicator(hpx::launch::sync,
            "/test/engine_concurrent/dist_mixed/",
            num_sites_arg(num_localities), this_site_arg(here),
            generation_arg(), root_site_arg(0));
        run_concurrent_mixed_80(comm_mixed, num_localities, here, 0);

        auto comm_alias = create_communicator(hpx::launch::sync,
            "/test/engine_concurrent/dist_alias/",
            num_sites_arg(num_localities), this_site_arg(here),
            generation_arg(), root_site_arg(0));
        run_slot_aliasing_deadlock_test(comm_alias, num_localities, here, 0);

        auto comm_first_sync = create_communicator(hpx::launch::sync,
            "/test/engine_concurrent/dist_first_sync/",
            num_sites_arg(num_localities), this_site_arg(here),
            generation_arg(), root_site_arg(0));
        run_concurrent_first_calls_on_copies(
            comm_first_sync, num_localities, here, true);

        auto comm_first_async =
            create_communicator("/test/engine_concurrent/dist_first_async/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(0));
        run_concurrent_first_calls_on_copies(
            comm_first_async, num_localities, here, false);
    }

    if (here == 0)
    {
        test_local_4_sites();
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.lcos.collectives.engine!=direct",
        "hpx.lcos.collectives.shared_memory_slot_depth!=8",
        "hpx.lcos.collectives.shared_memory_slot_size!=256",
        "hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
