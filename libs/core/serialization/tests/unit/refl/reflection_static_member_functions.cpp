//  Copyright (c) 2026 Priyanshi Sharma
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/type_support.hpp>

#include <string>

namespace app {
    struct compute_server
    {
        static int compute(double x, double y)
        {
            return (int) (x + y);
        }
        static void broadcast(int n) noexcept
        {
            (void) n;
        }
    };
}    // namespace app

namespace app::nested {
    struct rpc_server
    {
        static double transform(float x, int n)
        {
            return x * n;
        }
    };
}    // namespace app::nested

namespace outer::inner {
    struct helper_server
    {
        static int process(int x) noexcept
        {
            return x * 2;
        }
    };
}    // namespace outer::inner

int main()
{
    using hpx::util::qualified_name_of_entity;

    // Static member function in simple namespace
    {
        char const* name =
            qualified_name_of_entity<^^app::compute_server::compute>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("app::compute_server::compute(double,double)"));
    }

    // Void return noexcept static member function
    {
        char const* name =
            qualified_name_of_entity<^^app::compute_server::broadcast>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("app::compute_server::broadcast(std::int32_t)"));
    }

    // Static member function in nested inline namespace
    {
        char const* name = qualified_name_of_entity<
            ^^app::nested::rpc_server::transform>::get();
        HPX_TEST_EQ(std::string(name),
            std::string(
                "app::nested::rpc_server::transform(float,std::int32_t)"));
    }

    // Static member function in traditional nested namespace
    {
        char const* name = qualified_name_of_entity<
            ^^outer::inner::helper_server::process>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("outer::inner::helper_server::process(std::int32_t)"));
    }

    return hpx::util::report_errors();
}
