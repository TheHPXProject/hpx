//  Copyright (c) 2026 Anurag Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>
#include <string>

namespace {

    using milliseconds = std::chrono::milliseconds;

    void subscribe(std::string const& name, hpx::id_type const& lco,
        bool call_for_past_events = false)
    {
        hpx::id_type const target =
            hpx::agas::symbol_namespace::symbol_namespace_locality(name);
        hpx::agas::server::symbol_namespace::on_event_action const action;
        HPX_TEST(
            hpx::async(action, target, name, call_for_past_events, lco).get());
    }

    void test_cancel_without_subscription(std::string const& name)
    {
        hpx::distributed::promise<hpx::id_type, hpx::naming::gid_type> p;
        hpx::future<hpx::id_type> f = p.get_future();
        HPX_TEST(
            !hpx::agas::cancel_symbol_namespace_event(name, p.get_id()).get());
        HPX_TEST(f.wait_for(milliseconds(0)) == hpx::future_status::timeout);
    }

    void test_cancel_pending(std::string const& name)
    {
        hpx::distributed::promise<hpx::id_type, hpx::naming::gid_type> p;
        hpx::future<hpx::id_type> f = p.get_future();
        hpx::id_type const lco = p.get_id();

        subscribe(name, lco);

        HPX_TEST(hpx::agas::cancel_symbol_namespace_event(name, lco).get());
        HPX_TEST(!hpx::agas::cancel_symbol_namespace_event(name, lco).get());

        hpx::id_type const here = hpx::find_here();
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, here));
        HPX_TEST(f.wait_for(milliseconds(100)) == hpx::future_status::timeout);

        hpx::id_type const unregistered =
            hpx::agas::unregister_name(hpx::launch::sync, name);
        HPX_TEST_EQ(unregistered.get_gid(), here.get_gid());
    }

    void test_cancel_one_of_two(std::string const& name)
    {
        hpx::distributed::promise<hpx::id_type, hpx::naming::gid_type> p1;
        hpx::distributed::promise<hpx::id_type, hpx::naming::gid_type> p2;
        hpx::future<hpx::id_type> f1 = p1.get_future();
        hpx::future<hpx::id_type> f2 = p2.get_future();

        subscribe(name, p1.get_id());
        subscribe(name, p2.get_id());

        HPX_TEST(
            hpx::agas::cancel_symbol_namespace_event(name, p1.get_id()).get());

        hpx::id_type const here = hpx::find_here();
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, here));

        HPX_TEST_EQ(f2.get().get_gid(), here.get_gid());
        HPX_TEST(f1.wait_for(milliseconds(100)) == hpx::future_status::timeout);
        HPX_TEST(
            !hpx::agas::cancel_symbol_namespace_event(name, p2.get_id()).get());

        hpx::id_type const unregistered =
            hpx::agas::unregister_name(hpx::launch::sync, name);
        HPX_TEST_EQ(unregistered.get_gid(), here.get_gid());
    }

    void test_cancel_after_trigger(std::string const& name)
    {
        hpx::id_type const here = hpx::find_here();
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, here));

        hpx::distributed::promise<hpx::id_type, hpx::naming::gid_type> p;
        hpx::future<hpx::id_type> f = p.get_future();
        hpx::id_type const lco = p.get_id();

        subscribe(name, lco, true);

        HPX_TEST_EQ(f.get().get_gid(), here.get_gid());
        HPX_TEST(!hpx::agas::cancel_symbol_namespace_event(name, lco).get());

        hpx::id_type const unregistered =
            hpx::agas::unregister_name(hpx::launch::sync, name);
        HPX_TEST_EQ(unregistered.get_gid(), here.get_gid());
    }
}    // namespace

int hpx_main()
{
    std::uint32_t const self = hpx::get_locality_id();
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);
    std::uint32_t const remote = (self + 1) % num_localities;

    auto const run_tests = [self](std::uint32_t const target) {
        std::string const base = "/" + std::to_string(target) +
            "/cancel_symbol_namespace_event/" + std::to_string(self) + "/" +
            std::to_string(target);

        test_cancel_without_subscription(base + "/none");
        test_cancel_pending(base + "/pending");
        test_cancel_one_of_two(base + "/two");
        test_cancel_after_trigger(base + "/triggered");
    };

    run_tests(self);
    if (remote != self)
        run_tests(remote);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
