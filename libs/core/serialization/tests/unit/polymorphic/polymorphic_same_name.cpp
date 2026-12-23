//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two types may not register the same serialization name: objects of the
// second would be loaded as the first. The same type may register again, as
// it does from several translation units or libraries.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <typeinfo>

struct first
{
};

struct second
{
};

int main()
{
    using hpx::serialization::detail::function_bunch_type;
    using hpx::serialization::detail::polymorphic_nonintrusive_factory;

    auto& factory = polymorphic_nonintrusive_factory::instance();
    function_bunch_type const bunch{nullptr, nullptr, nullptr};

    // the same type twice
    factory.register_class(typeid(first), "test::same_name", bunch);
    factory.register_class(typeid(first), "test::same_name", bunch);

    // another type with this name
    bool thrown = false;
    try
    {
        factory.register_class(typeid(second), "test::same_name", bunch);
    }
    catch (hpx::exception const& e)
    {
        thrown = e.get_error() == hpx::error::serialization_error;
    }
    HPX_TEST(thrown);

    // another name for it is fine
    factory.register_class(typeid(second), "test::another_name", bunch);

    return hpx::util::report_errors();
}
