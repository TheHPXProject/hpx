//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verifies that every hierarchical collective is truly asynchronous:
// 1. Single-threaded local test with 5 sites and arity 2 (3 tree levels):
//    all sites are launched sequentially on the same thread before any
//    future is waited on. Any internal .get() between levels would deadlock.
// 2. Distributed test across multiple localities with multiple generations
//    in flight simultaneously from a single thread per locality, plus
//    temporary stateful functors/init values to verify continuation lifetimes.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace hpx::collectives;

namespace {

    struct stateful_adder
    {
        std::uint32_t bias = 0;

        std::uint32_t operator()(
            std::uint32_t a, std::uint32_t b) const noexcept
        {
            return a + b + bias;
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & bias;
        }
    };

    struct stateful_joiner
    {
        std::string sep;

        std::string operator()(std::string const& a, std::string const& b) const
        {
            return a + sep + b;
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & sep;
        }
    };

    void test_single_thread_nonblocking(std::uint32_t root)
    {
        constexpr std::uint32_t num_sites = 5;
        constexpr int arity = 2;

        std::string const base =
            "/test/hierarchical_async_nonblocking/local/r" +
            std::to_string(root) + "/";

        std::vector<hierarchical_communicator> comms;
        comms.reserve(num_sites);
        for (std::uint32_t s = 0; s != num_sites; ++s)
        {
            comms.push_back(create_hierarchical_communicator(base.c_str(),
                num_sites_arg(num_sites), this_site_arg(s), arity_arg(arity),
                generation_arg(), root_site_arg(root),
                flat_fallback_threshold_arg(0)));
        }

        std::size_t gen = 1;

        // 1. broadcast (two generations in flight sequentially on one thread)
        {
            std::vector<hpx::future<std::uint32_t>> f1, f2;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                if (s == root)
                {
                    f1.push_back(broadcast_to(comms[s], std::uint32_t(101),
                        this_site_arg(s), generation_arg(gen)));
                    f2.push_back(broadcast_to(comms[s], std::uint32_t(202),
                        this_site_arg(s), generation_arg(gen + 1)));
                }
                else
                {
                    f1.push_back(broadcast_from<std::uint32_t>(
                        comms[s], this_site_arg(s), generation_arg(gen)));
                    f2.push_back(broadcast_from<std::uint32_t>(
                        comms[s], this_site_arg(s), generation_arg(gen + 1)));
                }
            }
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(f1[s].get(), 101u);
                HPX_TEST_EQ(f2[s].get(), 202u);
            }
            gen += 2;
        }

        // 2. reduce
        {
            hpx::future<std::uint32_t> root_f;
            std::vector<hpx::future<void>> other_f;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                if (s == root)
                {
                    root_f = reduce_here(comms[s], s + 1, stateful_adder{0},
                        this_site_arg(s), generation_arg(gen));
                }
                else
                {
                    other_f.push_back(
                        reduce_there(comms[s], s + 1, stateful_adder{0},
                            this_site_arg(s), generation_arg(gen)));
                }
            }
            HPX_TEST_EQ(root_f.get(), num_sites * (num_sites + 1) / 2);
            for (auto& f : other_f)
            {
                f.get();
            }
            ++gen;
        }

        // 3. gather
        {
            hpx::future<std::vector<std::uint32_t>> root_f;
            std::vector<hpx::future<void>> other_f;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                if (s == root)
                {
                    root_f = gather_here(comms[s], s + 10, this_site_arg(s),
                        generation_arg(gen));
                }
                else
                {
                    other_f.push_back(gather_there(comms[s], s + 10,
                        this_site_arg(s), generation_arg(gen)));
                }
            }
            auto const res = root_f.get();
            HPX_TEST_EQ(res.size(), std::size_t(num_sites));
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(res[s], s + 10);
            }
            for (auto& f : other_f)
            {
                f.get();
            }
            ++gen;
        }

        // 4. scatter
        {
            std::vector<hpx::future<std::uint32_t>> futs;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                if (s == root)
                {
                    std::vector<std::uint32_t> vals(num_sites);
                    for (std::uint32_t j = 0; j != num_sites; ++j)
                    {
                        vals[j] = j * 3 + 7;
                    }
                    futs.push_back(scatter_to(comms[s], std::move(vals),
                        this_site_arg(s), generation_arg(gen)));
                }
                else
                {
                    futs.push_back(scatter_from<std::uint32_t>(
                        comms[s], this_site_arg(s), generation_arg(gen)));
                }
            }
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(futs[s].get(), s * 3 + 7);
            }
            ++gen;
        }

        // 5. barrier
        {
            std::vector<hpx::future<void>> futs;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                futs.push_back(
                    barrier(comms[s], this_site_arg(s), generation_arg(gen)));
            }
            for (auto& f : futs)
            {
                f.get();
            }
            ++gen;
        }

        // 6. all_reduce
        {
            std::vector<hpx::future<std::uint32_t>> futs;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                futs.push_back(all_reduce(comms[s], s + 1, stateful_adder{0},
                    this_site_arg(s), generation_arg(gen)));
            }
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(futs[s].get(), num_sites * (num_sites + 1) / 2);
            }
            ++gen;
        }

        // 7. all_gather
        {
            std::vector<hpx::future<std::vector<std::uint32_t>>> futs;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                futs.push_back(all_gather(
                    comms[s], s + 20, this_site_arg(s), generation_arg(gen)));
            }
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                auto const res = futs[s].get();
                HPX_TEST_EQ(res.size(), std::size_t(num_sites));
                for (std::uint32_t j = 0; j != num_sites; ++j)
                {
                    HPX_TEST_EQ(res[j], j + 20);
                }
            }
            ++gen;
        }

        // 8. inclusive_scan (two in-flight generations with distinct non-zero
        // functor state, mutated/destroyed immediately after launch)
        {
            std::uint32_t const bias1 = 3 + root;
            std::uint32_t const bias2 = 11 + root;
            std::vector<hpx::future<std::uint32_t>> f1, f2;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                {
                    stateful_adder tmp_op{bias1};
                    f1.push_back(inclusive_scan(comms[s], s + 1, tmp_op,
                        this_site_arg(s), generation_arg(gen),
                        root_site_arg(root)));
                    tmp_op.bias = 999;
                }
                {
                    stateful_adder tmp_op{bias2};
                    f2.push_back(inclusive_scan(comms[s], s + 1,
                        std::move(tmp_op), this_site_arg(s),
                        generation_arg(gen + 1), root_site_arg(root)));
                    tmp_op = stateful_adder{888};
                }
            }
            std::uint32_t expected1 = 0;
            std::uint32_t expected2 = 0;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                expected1 = s == 0 ? (s + 1) : (expected1 + (s + 1) + bias1);
                expected2 = s == 0 ? (s + 1) : (expected2 + (s + 1) + bias2);
                HPX_TEST_EQ(f1[s].get(), expected1);
                HPX_TEST_EQ(f2[s].get(), expected2);
            }
            gen += 2;
        }

        // 9. exclusive_scan without init, with distinct non-zero functor and
        // non-constant init, and with non-trivial heap-allocated std::string
        // init + functor
        {
            std::uint32_t const bias_no_init = 5 + root;
            std::uint32_t const bias_init1 = 7 + root;
            std::uint32_t const bias_init2 = 13 + root;
            std::uint32_t const init1 = 41 + root * 17;
            std::uint32_t const init2 = 109 + root * 23;
            std::string const str_init =
                "exclusive-scan-initial-seed-" + std::to_string(root) + "-tag";
            std::string const str_sep =
                "--join-separator-root-" + std::to_string(root) + "--";

            std::vector<hpx::future<std::uint32_t>> f1, f2, f3;
            std::vector<hpx::future<std::string>> f_str;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                {
                    stateful_adder tmp_op{bias_no_init};
                    f1.push_back(exclusive_scan(comms[s], s + 1, tmp_op,
                        this_site_arg(s), generation_arg(gen),
                        root_site_arg(root)));
                    tmp_op.bias = 999;
                }
                {
                    std::uint32_t init_val = init1;
                    stateful_adder tmp_op{bias_init1};
                    f2.push_back(exclusive_scan(comms[s], s + 1, init_val,
                        tmp_op, this_site_arg(s), generation_arg(gen + 1),
                        root_site_arg(root)));
                    init_val = 9999;
                    tmp_op.bias = 888;
                }
                {
                    std::uint32_t init_val = init2;
                    stateful_adder tmp_op{bias_init2};
                    f3.push_back(
                        exclusive_scan(comms[s], s + 1, std::move(init_val),
                            std::move(tmp_op), this_site_arg(s),
                            generation_arg(gen + 2), root_site_arg(root)));
                    init_val = 7777;
                    tmp_op = stateful_adder{666};
                }
                {
                    std::string init_val = str_init;
                    stateful_joiner tmp_op{str_sep};
                    f_str.push_back(exclusive_scan(comms[s],
                        "s" + std::to_string(s), std::move(init_val),
                        std::move(tmp_op), this_site_arg(s),
                        generation_arg(gen + 3), root_site_arg(root)));
                    init_val.assign("corrupted-exclusive-scan-init-payload");
                    tmp_op = stateful_joiner{"--CORRUPTED-SEPARATOR-VALUE--"};
                }
            }
            std::uint32_t expected1 = 0;
            std::uint32_t expected2 = init1;
            std::uint32_t expected3 = init2;
            std::string expected_str = str_init;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(f1[s].get(), expected1);
                HPX_TEST_EQ(f2[s].get(), expected2);
                HPX_TEST_EQ(f3[s].get(), expected3);
                HPX_TEST_EQ(f_str[s].get(), expected_str);

                expected1 =
                    s == 0 ? (s + 1) : (expected1 + (s + 1) + bias_no_init);
                expected2 += (s + 1) + bias_init1;
                expected3 += (s + 1) + bias_init2;
                expected_str += str_sep + "s" + std::to_string(s);
            }
            gen += 4;
        }

        // 10. all_to_all (also with non-zero root)
        {
            std::vector<hpx::future<std::vector<std::uint32_t>>> futs;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                std::vector<std::uint32_t> row(num_sites);
                for (std::uint32_t j = 0; j != num_sites; ++j)
                {
                    row[j] = s * 100 + j;
                }
                futs.push_back(all_to_all(comms[s], std::move(row),
                    this_site_arg(s), generation_arg(gen)));
            }
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                auto const res = futs[s].get();
                HPX_TEST_EQ(res.size(), std::size_t(num_sites));
                for (std::uint32_t j = 0; j != num_sites; ++j)
                {
                    HPX_TEST_EQ(res[j], j * 100 + s);
                }
            }
            ++gen;
        }
    }

    void test_distributed_inflight()
    {
        std::uint32_t const site = hpx::get_locality_id();
        std::uint32_t const n = hpx::get_num_localities(hpx::launch::sync);
        if (n < 2)
        {
            return;
        }

        auto const comm = create_hierarchical_communicator(
            "/test/hierarchical_async_nonblocking/dist/", num_sites_arg(n),
            this_site_arg(site), arity_arg(2), generation_arg(),
            root_site_arg(0), flat_fallback_threshold_arg(0));

        // Launch 4 generations of all_reduce + inclusive_scan + all_to_all
        // concurrently from the same thread before waiting on any future.
        constexpr std::size_t k = 4;
        std::vector<hpx::future<std::uint32_t>> ar_futs;
        std::vector<hpx::future<std::uint32_t>> scan_futs;
        std::vector<hpx::future<std::vector<std::uint32_t>>> a2a_futs;
        std::size_t gen = 1;

        for (std::size_t g = 0; g != k; ++g)
        {
            std::uint32_t const scan_bias =
                static_cast<std::uint32_t>(g + 1) * 5;
            ar_futs.push_back(all_reduce(comm,
                site + static_cast<std::uint32_t>(g), stateful_adder{0},
                this_site_arg(site), generation_arg(gen++)));
            stateful_adder tmp_scan_op{scan_bias};
            scan_futs.push_back(
                inclusive_scan(comm, site + static_cast<std::uint32_t>(g) + 1,
                    std::move(tmp_scan_op), this_site_arg(site),
                    generation_arg(gen++)));
            tmp_scan_op = stateful_adder{999};
            std::vector<std::uint32_t> row(n);
            for (std::uint32_t j = 0; j != n; ++j)
            {
                row[j] = site * 1000 + j * 10 + static_cast<std::uint32_t>(g);
            }
            a2a_futs.push_back(all_to_all(comm, std::move(row),
                this_site_arg(site), generation_arg(gen++)));
        }

        for (std::size_t g = 0; g != k; ++g)
        {
            std::uint32_t const scan_bias =
                static_cast<std::uint32_t>(g + 1) * 5;
            std::uint32_t const expected_ar =
                n * (n - 1) / 2 + n * static_cast<std::uint32_t>(g);
            HPX_TEST_EQ(ar_futs[g].get(), expected_ar);

            std::uint32_t const expected_scan = (site + 1) * site / 2 +
                (site + 1) * (static_cast<std::uint32_t>(g) + 1) +
                site * scan_bias;
            HPX_TEST_EQ(scan_futs[g].get(), expected_scan);

            auto const a2a = a2a_futs[g].get();
            HPX_TEST_EQ(a2a.size(), std::size_t(n));
            for (std::uint32_t j = 0; j != n; ++j)
            {
                HPX_TEST_EQ(a2a[j],
                    j * 1000 + site * 10 + static_cast<std::uint32_t>(g));
            }
        }
    }
}    // namespace

int hpx_main()
{
    if (hpx::get_locality_id() == 0)
    {
        test_single_thread_nonblocking(0);
        test_single_thread_nonblocking(2);
    }
    test_distributed_inflight();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
