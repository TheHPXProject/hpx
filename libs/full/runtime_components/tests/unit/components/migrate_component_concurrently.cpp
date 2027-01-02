//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that several migrations of the same component that are started at the
// same time don't wait for each other forever. A migration must not pin the
// component while it waits for its turn: the migration before it waits for the
// component to be unpinned.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <utility>
#include <vector>

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs)
      : base_type(rhs)
      , calls_(rhs.calls_)
    {
    }
    test_server(test_server&& rhs) noexcept
      : calls_(rhs.calls_)
    {
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    std::size_t call()
    {
        return ++calls_;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & calls_;
        // clang-format on
    }

    std::size_t calls_ = 0;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

int main()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();

    constexpr std::size_t num_rounds = 100;
    constexpr std::size_t num_migrations = 4;
    for (std::size_t round = 0; round != num_rounds; ++round)
    {
        std::vector<hpx::future<hpx::id_type>> migrations;
        for (std::size_t i = 0; i != num_migrations; ++i)
        {
            migrations.push_back(hpx::components::migrate<test_server>(
                id, localities[(round + i) % localities.size()]));
        }

        // A migration fails if another one has moved the component away
        // before it got its turn. That is reported, it is not an error here.
        for (auto& f : migrations)
        {
            f.wait();
            if (f.has_exception())
            {
                bool expected = false;
                try
                {
                    f.get();
                }
                catch (hpx::exception const& e)
                {
                    expected = e.get_error() == hpx::error::bad_parameter;
                }
                HPX_TEST(expected);
            }
        }

        // The component is intact, wherever it is
        HPX_TEST_EQ(call_action()(id), round + 1);
    }
    return hpx::util::report_errors();
}
#endif
