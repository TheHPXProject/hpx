//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/naming.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

std::atomic<int> instances{0};
hpx::promise<void> constructor_release;

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    explicit test_server(
        hpx::id_type const& started, bool suspend = true, bool fail = false)
    {
        if (fail)
            throw std::runtime_error("constructor failure");
        ++instances;
        if (suspend)
        {
            hpx::set_lco_value(started, true);
            constructor_release.get_future().get();
        }
    }

    test_server(test_server const& other)
      : base_type(other)
    {
        ++instances;
    }

    test_server(test_server&&) noexcept
    {
        ++instances;
    }

    ~test_server()
    {
        --instances;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

void lose_locality(std::uint32_t locality)
{
    hpx::parcelset::detail::locality_lost(locality);
}
HPX_PLAIN_ACTION(lose_locality, lose_locality_action)

void rejoin_locality(std::uint32_t locality)
{
    hpx::parcelset::detail::locality_rejoined(locality, 2);
}
HPX_PLAIN_ACTION(rejoin_locality, rejoin_locality_action)

void prepare_constructor()
{
    constructor_release = hpx::promise<void>{};
}
HPX_PLAIN_ACTION(prepare_constructor, prepare_constructor_action)

void release_constructor()
{
    constructor_release.set_value();
}
HPX_PLAIN_ACTION(release_constructor, release_constructor_action)

int get_instances()
{
    return instances.load();
}
HPX_PLAIN_ACTION(get_instances, get_instances_action)

hpx::future<hpx::id_type> create_on_caller(hpx::id_type const& home,
    hpx::id_type const& target, hpx::id_type const& started, bool suspend)
{
    return hpx::new_<test_server>(
        hpx::named_target(target, home), started, suspend);
}
HPX_PLAIN_ACTION(create_on_caller, create_on_caller_action)

int wait_for_instances(hpx::id_type const& target, int expected)
{
    int live = get_instances_action()(target);
    for (int round = 0; live != expected && round != 500; ++round)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        live = get_instances_action()(target);
    }
    HPX_TEST_EQ(live, expected);
    return live;
}

void test_constructor_failure(
    hpx::id_type const& home, hpx::id_type const& target)
{
    for (int round = 0; round != 8; ++round)
    {
        bool failed = false;
        try
        {
            hpx::new_<test_server>(
                hpx::named_target(target, home), hpx::id_type{}, false, true)
                .get();
        }
        catch (std::exception const& e)
        {
            failed = true;
            HPX_TEST(std::string(e.what()).find("constructor failure") !=
                std::string::npos);
        }
        HPX_TEST(failed);
        wait_for_instances(target, 0);
    }
    std::cout << "Repeated constructor failures left no target instances.\n";
}

void test_committed_component(
    hpx::id_type const& home, hpx::id_type const& target)
{
    auto id = hpx::new_<test_server>(
        hpx::named_target(target, home), hpx::id_type{}, false)
                  .get();
    wait_for_instances(target, 1);

    bool failed = false;
    try
    {
        hpx::new_<test_server>(
            hpx::named_target(id, home), hpx::id_type{}, false)
            .get();
    }
    catch (hpx::exception const& e)
    {
        failed = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
    }
    HPX_TEST(failed);

    failed = false;
    try
    {
        hpx::new_<test_server>(
            hpx::named_target(target, id), hpx::id_type{}, false)
            .get();
    }
    catch (hpx::exception const& e)
    {
        failed = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
    }
    HPX_TEST(failed);
    wait_for_instances(target, 1);

    auto const home_id = hpx::naming::get_locality_id_from_id(home);
    lose_locality_action()(target, home_id);
    wait_for_instances(target, 1);
    rejoin_locality_action()(target, home_id);
    id = hpx::invalid_id;
    wait_for_instances(target, 0);
    std::cout << "Committed component survived loss notification and was "
                 "released normally.\n";
}

int test_already_lost(hpx::id_type const& caller, hpx::id_type const& home,
    hpx::id_type const& target)
{
    // the home watches the caller
    auto const caller_id = hpx::naming::get_locality_id_from_id(caller);
    lose_locality_action()(home, caller_id);
    hpx::future<hpx::id_type> creation = hpx::async<create_on_caller_action>(
        caller, home, target, hpx::id_type{}, false);
    bool const ready = creation.wait_for(std::chrono::seconds(10)) ==
        hpx::future_status::ready;
    HPX_TEST(ready);
    if (ready)
    {
        bool failed = false;
        try
        {
            creation.get();
        }
        catch (hpx::exception const& e)
        {
            failed = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::locality_was_disconnected);
        }
        HPX_TEST(failed);
    }
    wait_for_instances(target, 0);
    rejoin_locality_action()(home, caller_id);
    std::cout << "Already-lost caller was rejected before creation.\n";
    return hpx::util::report_errors();
}
HPX_PLAIN_ACTION(test_already_lost, test_already_lost_action)

int test_loss(hpx::id_type const& caller, hpx::id_type const& home,
    hpx::id_type const& target, bool lose_caller, bool rejoin_before_release)
{
    // The home watches the caller, the target watches the home. A lost home
    // is also lost the other way round: the home takes the target for lost.
    auto const lost =
        hpx::naming::get_locality_id_from_id(lose_caller ? caller : home);
    auto const watcher = lose_caller ? home : target;
    auto const target_id = hpx::naming::get_locality_id_from_id(target);
    prepare_constructor_action()(target);
    hpx::distributed::promise<bool> started;
    auto started_future = started.get_future();
    hpx::future<hpx::id_type> creation = hpx::async<create_on_caller_action>(
        caller, home, target, started.get_id(), true);

    bool const entered = started_future.wait_for(std::chrono::seconds(10)) ==
        hpx::future_status::ready;
    HPX_TEST(entered);
    if (entered)
    {
        started_future.get();
        HPX_TEST_EQ(get_instances_action()(target), 1);
        std::cout << "Constructor suspended; losing "
                  << (lose_caller ? "caller" : "home") << " " << lost << ".\n";
        lose_locality_action()(watcher, lost);
        if (!lose_caller)
            lose_locality_action()(home, target_id);
        if (rejoin_before_release)
        {
            rejoin_locality_action()(watcher, lost);
            if (!lose_caller)
                rejoin_locality_action()(home, target_id);
            std::cout << "Locality rejoined before the constructor resumed.\n";
        }
    }
    release_constructor_action()(target);

    bool const ready = creation.wait_for(std::chrono::seconds(10)) ==
        hpx::future_status::ready;
    HPX_TEST(ready);
    if (ready)
    {
        bool failed = false;
        try
        {
            creation.get();
        }
        catch (hpx::exception const& e)
        {
            failed = true;
            HPX_TEST_EQ(e.get_error(), hpx::error::locality_was_disconnected);
        }
        HPX_TEST(failed);
    }

    int const live = wait_for_instances(target, 0);
    std::cout << "Live target instances after failed creation: " << live
              << " (expected 0).\n";
    if (!rejoin_before_release || !entered)
    {
        rejoin_locality_action()(watcher, lost);
        if (!lose_caller)
            rejoin_locality_action()(home, target_id);
    }
    return hpx::util::report_errors();
}
HPX_PLAIN_ACTION(test_loss, test_loss_action)

int main()
{
    auto const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), std::size_t(3));
    if (localities.size() == 3)
    {
        test_constructor_failure(localities[1], localities[2]);
        test_committed_component(localities[1], localities[2]);
        HPX_TEST_EQ(test_already_lost_action()(localities[1], localities[0],
                        localities[1], localities[2]),
            0);
        HPX_TEST_EQ(test_loss_action()(localities[0], localities[0],
                        localities[1], localities[2], false, false),
            0);
        HPX_TEST_EQ(test_loss_action()(localities[1], localities[0],
                        localities[1], localities[2], true, false),
            0);
        HPX_TEST_EQ(test_loss_action()(localities[0], localities[0],
                        localities[1], localities[2], false, true),
            0);
        HPX_TEST_EQ(test_loss_action()(localities[1], localities[0],
                        localities[1], localities[2], true, true),
            0);
    }
    return hpx::util::report_errors();
}
#endif
