//  Copyright (c) 2026 Anshuman Agrawal
//  Copyright (c) 2026 Alexander Strack
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/testing.hpp>

#include "hierarchical_roots.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace hpx::collectives;

constexpr char const* all_to_all_hierarchical_basename =
    "/test/all_to_all_hierarchical/";

#if defined(HPX_DEBUG)
constexpr int ITERATIONS = 10;
#else
constexpr int ITERATIONS = 50;
#endif

///////////////////////////////////////////////////////////////////////////
// Uniform payload: each site fills all slots with the same value.
// values[j] = site + iteration for all j. After exchange:
// result[s] = s + iteration.
void test_uniform_payload(
    std::uint32_t num_sites, int arity, std::uint32_t root = 0)
{
    std::vector<hpx::future<void>> sites;
    sites.reserve(num_sites);

    for (std::uint32_t site = 0; site != num_sites; ++site)
    {
        sites.push_back(hpx::async([=]() {
            std::string basename(all_to_all_hierarchical_basename);
            basename += "uniform_" + std::to_string(num_sites) + "_" +
                std::to_string(arity) + "/";

            auto const comms = create_hierarchical_communicator(
                basename.c_str(), num_sites_arg(num_sites), this_site_arg(site),
                arity_arg(arity), generation_arg(), root_site_arg(root),
                flat_fallback_threshold_arg(0));

            for (int i = 0; i != ITERATIONS; ++i)
            {
                std::vector<std::uint32_t> values(num_sites);
                std::fill(values.begin(), values.end(), site + i);

                auto result =
                    all_to_all(hpx::launch::sync, comms, std::move(values),
                        this_site_arg(site), generation_arg(i + 1));

                HPX_TEST_EQ(result.size(), static_cast<std::size_t>(num_sites));
                for (std::size_t j = 0; j != result.size(); ++j)
                {
                    HPX_TEST_EQ(result[j], static_cast<std::uint32_t>(j + i));
                }
            }
        }));
    }

    hpx::wait_all(std::move(sites));
}

///////////////////////////////////////////////////////////////////////////
// Distinct payload: values[j] = site * num_sites + j + i.
// After exchange: result[s] = s * num_sites + this_site + i.
// This tests that each (source, destination) pair carries a unique value
// through the hierarchical tree.
void test_distinct_payload(
    std::uint32_t num_sites, int arity, std::uint32_t root = 0)
{
    std::vector<hpx::future<void>> sites;
    sites.reserve(num_sites);

    for (std::uint32_t site = 0; site != num_sites; ++site)
    {
        sites.push_back(hpx::async([=]() {
            std::string basename(all_to_all_hierarchical_basename);
            basename += "distinct_" + std::to_string(num_sites) + "_" +
                std::to_string(arity) + "/";

            auto const comms = create_hierarchical_communicator(
                basename.c_str(), num_sites_arg(num_sites), this_site_arg(site),
                arity_arg(arity), generation_arg(), root_site_arg(root),
                flat_fallback_threshold_arg(0));

            for (int i = 0; i != ITERATIONS; ++i)
            {
                std::vector<std::uint32_t> values(num_sites);
                for (std::uint32_t j = 0; j != num_sites; ++j)
                {
                    values[j] = site * num_sites + j + i;
                }

                auto result =
                    all_to_all(hpx::launch::sync, comms, std::move(values),
                        this_site_arg(site), generation_arg(i + 1));

                HPX_TEST_EQ(result.size(), static_cast<std::size_t>(num_sites));
                for (std::size_t s = 0; s != result.size(); ++s)
                {
                    HPX_TEST_EQ(result[s],
                        static_cast<std::uint32_t>(s * num_sites + site + i));
                }
            }
        }));
    }

    hpx::wait_all(std::move(sites));
}

// Runs across all localities (real network), one site per locality.
void test_distributed(int arity, std::uint32_t root)
{
    std::uint32_t const this_locality = hpx::get_locality_id();
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);

    std::string basename(all_to_all_hierarchical_basename);
    basename += "distributed_" + std::to_string(arity) + "/";

    auto const comms = create_hierarchical_communicator(basename.c_str(),
        num_sites_arg(num_localities), this_site_arg(this_locality),
        arity_arg(arity), generation_arg(), root_site_arg(root),
        flat_fallback_threshold_arg(0));

    for (int i = 0; i != ITERATIONS; ++i)
    {
        std::vector<std::uint32_t> values(num_localities);
        std::fill(values.begin(), values.end(), this_locality + i);

        auto result = all_to_all(hpx::launch::sync, comms, std::move(values),
            this_site_arg(this_locality), generation_arg(i + 1));

        HPX_TEST_EQ(result.size(), static_cast<std::size_t>(num_localities));
        for (std::size_t j = 0; j != result.size(); ++j)
        {
            HPX_TEST_EQ(result[j], static_cast<std::uint32_t>(j + i));
        }
    }
}

std::string get_all_to_all_error_function(
    hpx::future<std::vector<std::uint32_t>> result)
{
    try
    {
        result.get();
    }
    catch (hpx::exception const& e)
    {
        return hpx::get_error_function_name(e);
    }
    return {};
}

void test_arrival_error_and_recovery(std::uint32_t first_site)
{
    std::string const basename =
        std::string("/test/all_to_all_hierarchical/arrival/") +
        std::to_string(first_site) + "/";
    std::uint32_t const second_site = 1 - first_site;
    auto first_comm = create_communicator(
        basename.c_str(), num_sites_arg(2), this_site_arg(first_site));
    auto second_comm = create_communicator(
        basename.c_str(), num_sites_arg(2), this_site_arg(second_site));

    auto submit = [](communicator const& comm, std::uint32_t site,
                      std::size_t generation, bool malformed) {
        std::vector<std::uint32_t> values{site * 100, site * 100 + 1};
        if (malformed)
            values.pop_back();
        return hpx::collectives::all_to_all(comm, std::move(values),
            this_site_arg(site), generation_arg(generation));
    };

    // Submit the malformed contribution first in one case and second in the
    // other. Both participants must receive the validation error.
    auto first = submit(first_comm, first_site, 1, first_site == 0);
    auto second = submit(second_comm, second_site, 1, second_site == 0);
    std::string const expected_function = "hpx::collectives::all_to_all";
    HPX_TEST_EQ(
        get_all_to_all_error_function(std::move(first)), expected_function);
    HPX_TEST_EQ(
        get_all_to_all_error_function(std::move(second)), expected_function);

    auto valid_first = submit(first_comm, first_site, 2, false);
    auto valid_second = submit(second_comm, second_site, 2, false);
    auto const first_status = valid_first.wait_for(std::chrono::seconds(30));
    auto const second_status = valid_second.wait_for(std::chrono::seconds(30));
    HPX_TEST(first_status == hpx::future_status::ready);
    HPX_TEST(second_status == hpx::future_status::ready);

    if (first_status == hpx::future_status::ready &&
        second_status == hpx::future_status::ready)
    {
        HPX_TEST(valid_first.get() ==
            (std::vector<std::uint32_t>{first_site, 100 + first_site}));
        HPX_TEST(valid_second.get() ==
            (std::vector<std::uint32_t>{second_site, 100 + second_site}));
    }
}

int hpx_main()
{
#if defined(HPX_HAVE_NETWORKING)
    if (hpx::get_num_localities(hpx::launch::sync) > 1)
    {
        for_each_distributed_root(
            [](std::uint32_t root) { test_distributed(2, root); });
    }
#endif

    if (hpx::get_locality_id() == 0)
    {
        test_arrival_error_and_recovery(0);
        test_arrival_error_and_recovery(1);

        // Balanced cases
        for (int arity : {2, 4})
        {
            for (std::uint32_t n : {2, 4, 8, 16})
            {
                test_uniform_payload(n, arity);
                test_distinct_payload(n, arity);
            }
        }

        // Unbalanced cases (num_sites not a power of arity)
        // The unbalanced cases below exercise uneven and empty inter-group
        // segments, including the empty diagonal of each exchange.
        for (int arity : {2, 3, 4})
        {
            for (std::uint32_t n : {3, 5, 7, 11})
            {
                test_uniform_payload(n, arity);
                test_distinct_payload(n, arity);
            }
        }

        // non-zero root sites
        for_each_local_root([](std::uint32_t n, int arity, std::uint32_t root) {
            test_uniform_payload(n, arity, root);
            test_distinct_payload(n, arity, root);
        });
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
