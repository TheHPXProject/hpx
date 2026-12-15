//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/testing.hpp>
#include <hpx/parcelset/connection_cache.hpp>

#include <memory>
#include <stdexcept>

namespace {
    struct throwing_connection
    {
        explicit throwing_connection(bool throws)
          : throws_(throws)
        {
        }

        void shutdown()
        {
            closed_ = true;
            if (throws_)
            {
                throw std::runtime_error("shutdown failed");
            }
        }

        bool closed_ = false;
        bool throws_;
    };

    using cache_type = hpx::util::connection_cache<throwing_connection, int>;

    std::shared_ptr<throwing_connection> add_connections(cache_type& cache,
        cache_type::connection_type& first, cache_type::connection_type& second)
    {
        HPX_TEST(cache.get_or_reserve(1, first));
        HPX_TEST(cache.get_or_reserve(1, second));
        first = std::make_shared<throwing_connection>(true);
        second = std::make_shared<throwing_connection>(false);
        auto second_connection = second;
        cache.reclaim(1, first);
        cache.reclaim(1, second);
        first.reset();
        second.reset();
        return second_connection;
    }

    void test_try_clear_throwing_shutdown()
    {
        cache_type cache(2, 2);
        cache_type::connection_type conn;
        cache_type::connection_type other_conn;
        auto const second_connection = add_connections(cache, conn, other_conn);

        bool caught = false;
        try
        {
            cache.try_clear(1);
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }

        HPX_TEST(caught);
        HPX_TEST(second_connection->closed_);
        HPX_TEST(cache.get_or_reserve(1, conn));
        HPX_TEST(!conn);
        cache.clear(1, conn);
    }

    void test_clear_throwing_shutdown()
    {
        cache_type cache(3, 3);
        cache_type::connection_type conn;
        cache_type::connection_type other_conn;
        cache_type::connection_type third_conn;
        HPX_TEST(cache.get_or_reserve(1, conn));
        HPX_TEST(cache.get_or_reserve(1, other_conn));
        HPX_TEST(cache.get_or_reserve(1, third_conn));

        auto first_connection = std::make_shared<throwing_connection>(true);
        auto second_connection = std::make_shared<throwing_connection>(false);
        auto third_connection = std::make_shared<throwing_connection>(true);
        conn = first_connection;
        other_conn = second_connection;
        third_conn = third_connection;
        cache.reclaim(1, conn);
        cache.reclaim(1, other_conn);
        cache.reclaim(1, third_conn);
        conn.reset();
        other_conn.reset();
        third_conn.reset();

        bool caught = false;
        try
        {
            cache.clear();
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }

        HPX_TEST(caught);
        HPX_TEST(first_connection->closed_);
        HPX_TEST(second_connection->closed_);
        HPX_TEST(third_connection->closed_);
        HPX_TEST(cache.get_or_reserve(1, conn));
        HPX_TEST(!conn);
        cache.clear(1, conn);
    }
}    // namespace

int main()
{
    test_try_clear_throwing_shutdown();
    test_clear_throwing_shutdown();
    return hpx::util::report_errors();
}
