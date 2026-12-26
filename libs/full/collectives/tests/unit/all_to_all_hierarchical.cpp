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
#include <string_view>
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

using ragged_rows_type = hpx::collectives::detail::ragged_rows<std::uint32_t>;

void check_ragged_arrival_error(hpx::future<ragged_rows_type> result)
{
    try
    {
        (void) result.get();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST(e.get_error() == hpx::error::bad_parameter);
        HPX_TEST_EQ(
            hpx::get_error_function_name(e), "hpx::collectives::all_to_all");
        HPX_TEST(std::string_view(e.what()).find(
                     "complete set of destination-group segments") !=
            std::string_view::npos);
    }
}

void test_ragged_arrival_error_and_recovery(std::uint32_t first_site)
{
    std::string const basename =
        std::string("/test/all_to_all_hierarchical/ragged_arrival/") +
        std::to_string(first_site) + "/";
    std::uint32_t const second_site = 1 - first_site;
    auto first_comm = create_communicator(
        basename.c_str(), num_sites_arg(2), this_site_arg(first_site));
    auto second_comm = create_communicator(
        basename.c_str(), num_sites_arg(2), this_site_arg(second_site));
    first_comm.wait();
    second_comm.wait();

    auto submit = [](communicator const& comm, std::uint32_t site,
                      std::size_t generation, bool malformed) {
        std::vector<std::uint32_t> values{
            site * 100, site * 100 + 1, site * 100 + 10, site * 100 + 11};
        std::vector<std::size_t> offsets{0, 1, 2, 3, 4};
        if (malformed)
        {
            // Structurally valid, but three segments cannot form complete
            // rows of two destination columns. No out-of-bounds access if the
            // arrival check is missing: the finalizer drops the extra segment.
            values.pop_back();
            offsets.pop_back();
        }
        return hpx::collectives::detail::all_to_all(comm,
            ragged_rows_type(std::move(values), std::move(offsets)),
            this_site_arg(site), generation_arg(generation),
            hpx::collectives::detail::generation_mode::double_step);
    };

    auto first = submit(first_comm, first_site, 1, first_site == 0);
    auto second = submit(second_comm, second_site, 1, second_site == 0);
    check_ragged_arrival_error(std::move(first));
    check_ragged_arrival_error(std::move(second));

    // Double-step exchanges consume generations 1 and 2.
    auto valid_first = submit(first_comm, first_site, 3, false);
    auto valid_second = submit(second_comm, second_site, 3, false);
    auto const first_status = valid_first.wait_for(std::chrono::seconds(30));
    auto const second_status = valid_second.wait_for(std::chrono::seconds(30));
    HPX_TEST(first_status == hpx::future_status::ready);
    HPX_TEST(second_status == hpx::future_status::ready);

    if (first_status == hpx::future_status::ready &&
        second_status == hpx::future_status::ready)
    {
        auto check_recovered_result = [](ragged_rows_type const& result,
                                          std::uint32_t site) {
            HPX_TEST(result.offsets() == (std::vector<std::size_t>{0, 2, 4}));
            HPX_TEST(result.data() ==
                (std::vector<std::uint32_t>{
                    site, 10 + site, 100 + site, 110 + site}));
        };
        check_recovered_result(valid_first.get(), first_site);
        check_recovered_result(valid_second.get(), second_site);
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
        test_ragged_arrival_error_and_recovery(0);
        test_ragged_arrival_error_and_recovery(1);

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
