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
    int compute(double x, double y)
    {
        return (int) (x + y);
    }
    void broadcast(int n) noexcept
    {
        (void) n;
    }
    double transform(float x, int n)
    {
        return x * n;
    }
}    // namespace app

namespace app::nested {
    int deep_func(int x)
    {
        return x * 2;
    }
}    // namespace app::nested

namespace outer::inner {
    void my_func(int x) noexcept
    {
        (void) x;
    }
}    // namespace outer::inner

int main()
{
    using hpx::util::qualified_name_of_entity;

    // Simple namespace function
    {
        char const* name = qualified_name_of_entity<^^app::compute>::get();
        HPX_TEST_EQ(
            std::string(name), std::string("app::compute(double,double)"));
    }

    // Void return noexcept function
    {
        char const* name = qualified_name_of_entity<^^app::broadcast>::get();
        HPX_TEST_EQ(
            std::string(name), std::string("app::broadcast(std::int32_t)"));
    }

    // Multiple parameters
    {
        char const* name = qualified_name_of_entity<^^app::transform>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("app::transform(float,std::int32_t)"));
    }

    // Nested namespace inline
    {
        char const* name =
            qualified_name_of_entity<^^app::nested::deep_func>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("app::nested::deep_func(std::int32_t)"));
    }

    // Nested namespace traditional
    {
        char const* name =
            qualified_name_of_entity<^^outer::inner::my_func>::get();
        HPX_TEST_EQ(std::string(name),
            std::string("outer::inner::my_func(std::int32_t)"));
    }

    return hpx::util::report_errors();
}
