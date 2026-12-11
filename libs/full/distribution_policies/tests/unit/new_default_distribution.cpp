//  Copyright (c) 2026 Pray Dharmesh Karia
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <vector>

struct test_server : hpx::components::component_base<test_server>
{
    explicit test_server(std::size_t index = 0)
      : index_(index)
    {
    }

    std::size_t get_index() const
    {
        return index_;
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, get_index)

private:
    std::size_t index_;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using get_index_action = test_server::get_index_action;
HPX_REGISTER_ACTION(get_index_action)

using locality_counts = std::array<std::size_t, 5>;

template <bool WithCount>
void test_bulk_create(std::vector<hpx::id_type> const& localities,
    locality_counts const& expected_counts)
{
    std::size_t const count = std::accumulate(
        expected_counts.begin(), expected_counts.end(), std::size_t{0});
    auto const results = hpx::default_layout(localities)
                             .bulk_create<WithCount, test_server>(count)
                             .get();

    HPX_TEST_EQ(results.size(), localities.size());
    if (results.size() != localities.size())
        return;

    [[maybe_unused]] std::size_t first = 0;
    for (std::size_t i = 0; i != results.size(); ++i)
    {
        auto const& [locality, components] = results[i];
        HPX_TEST_EQ(locality, localities[i]);
        HPX_TEST_EQ(components.size(), expected_counts[i]);

        if constexpr (WithCount)
        {
            std::size_t index = first;
            for (hpx::id_type const& id : components)
            {
                HPX_TEST_EQ(hpx::async<get_index_action>(id).get(), index);
                ++index;
            }
        }
        first += expected_counts[i];
    }
}

int main()
{
    auto localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), locality_counts{}.size());
    if (localities.size() != locality_counts{}.size())
        return hpx::util::report_errors();

    std::reverse(localities.begin(), localities.end());
    test_bulk_create<true>(localities, {{1, 1, 0, 0, 0}});
    test_bulk_create<true>(localities, {{2, 2, 2, 2, 2}});
    test_bulk_create<true>(localities, {{2, 1, 1, 1, 1}});
    test_bulk_create<false>(localities, {{2, 1, 1, 1, 1}});

    localities[1] = localities[0];
    test_bulk_create<true>(localities, {{2, 1, 1, 1, 1}});

    return hpx::util::report_errors();
}
#endif
