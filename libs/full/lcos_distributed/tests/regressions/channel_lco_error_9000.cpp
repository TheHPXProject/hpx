//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A channel is an LCO that is not a managed component. The actions of base_lco
// took it for one and crashed the locality of the channel (#9000).

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/modules/testing.hpp>

#include <exception>
#include <stdexcept>

HPX_REGISTER_CHANNEL(int)

int throw_error()
{
    throw std::runtime_error("error for the channel");
}
HPX_PLAIN_ACTION(throw_error)

// Completing an LCO hands over the credits of its id. The tests keep using the
// channel, so it has to keep them.
hpx::id_type get_lco(hpx::distributed::channel<int> const& c)
{
    hpx::id_type const& id = c.get_id();
    return id.make_unmanaged();
}

// An error closes the channel, whoever waits for a value gets an exception.
void test_set_error(hpx::id_type const& where)
{
    hpx::distributed::channel<int> c(where);
    hpx::future<int> f = c.get(hpx::launch::async);

    hpx::set_lco_error(get_lco(c),
        std::make_exception_ptr(std::runtime_error("error for the channel")));

    f.wait();
    HPX_TEST(f.has_exception());
}

// The same with the channel as the continuation of an action that throws.
void test_continuation_error(
    hpx::id_type const& where, hpx::id_type const& target)
{
    hpx::distributed::channel<int> c(where);
    hpx::future<int> f = c.get(hpx::launch::async);

    hpx::post_c(throw_error_action(), get_lco(c), target);

    f.wait();
    HPX_TEST(f.has_exception());
}

// An event is a default constructed value.
void test_trigger_event(hpx::id_type const& where)
{
    hpx::distributed::channel<int> c(where);
    hpx::future<int> f = c.get(hpx::launch::async);

    hpx::trigger_lco_event(get_lco(c));

    HPX_TEST_EQ(f.get(), 0);
}

// Managed LCOs still get their errors.
void test_managed_lco(hpx::id_type const& target)
{
    hpx::distributed::promise<int> p;
    hpx::future<int> f = p.get_future();

    hpx::post_c(throw_error_action(), p.get_id(), target);

    f.wait();
    HPX_TEST(f.has_exception());
}

int main()
{
    hpx::id_type const here = hpx::find_here();
    for (hpx::id_type const& where : hpx::find_all_localities())
    {
        test_managed_lco(where);
        test_trigger_event(where);
        test_set_error(where);
        test_continuation_error(where, here);
        test_continuation_error(here, where);
        test_continuation_error(where, where);
    }

    return hpx::util::report_errors();
}
#endif
