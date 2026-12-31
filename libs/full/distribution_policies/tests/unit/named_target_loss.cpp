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
#include <utility>

std::atomic<int> instances{0};
hpx::promise<void> constructor_release;

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    // A serializable component must be default constructible: it is
    // re-created from its serialized state (for a migration or when loading
    // a checkpoint), see components::server::load_component.
    test_server()
    {
        ++instances;
    }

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

// The home the target takes for lost as soon as a confirmation arrives
std::atomic<std::uint32_t> lost_on_confirm{hpx::naming::invalid_locality_id};

void lose_home_on_confirm(std::uint32_t locality)
{
    lost_on_confirm = locality;
}
HPX_PLAIN_ACTION(lose_home_on_confirm, lose_home_on_confirm_action)

// Runs on the target right before the confirmation is handled
template <>
struct hpx::traits::action_decorate_function<
    hpx::components::server::confirm_named_component_action<test_server>>
{
    static constexpr bool value = true;

    template <typename F>
    static hpx::threads::thread_function_type call(
        hpx::naming::address_type, F&& f)
    {
        return hpx::util::one_shot(
            hpx::bind_back(&action_decorate_function::run, std::forward<F>(f)));
    }

    static hpx::threads::thread_result_type run(
        hpx::threads::thread_restart_state state,
        hpx::threads::thread_function_type f)
    {
        std::uint32_t const home =
            lost_on_confirm.exchange(hpx::naming::invalid_locality_id);
        if (home != hpx::naming::invalid_locality_id)
        {
            HPX_TEST_EQ(instances.load(), 1);
            lose_locality(home);
            for (int round = 0; instances != 0 && round != 500; ++round)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            HPX_TEST_EQ(instances.load(), 0);
            rejoin_locality(home);
        }
        return f(state);
    }
};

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

// A new id of the locality this runs on, as create_named_async makes it
hpx::id_type make_id()
{
    hpx::naming::gid_type id = hpx::detail::get_next_id();
    hpx::naming::detail::set_dont_store_in_cache(id);
    hpx::naming::detail::set_is_migratable(id);
    hpx::naming::detail::strip_credits_from_gid(id);
    return hpx::id_type(id, hpx::id_type::management_type::unmanaged);
}
HPX_PLAIN_ACTION(make_id, make_id_action)

// The home can't bind the id or gets no answer when confirming that, and gives
// up the object: it is deleted only if it is still pending
void test_give_up(hpx::id_type const& home, hpx::id_type const& target)
{
    namespace server = hpx::components::server;
    using create_action =
        server::create_named_component_action<test_server, hpx::id_type, bool>;
    using confirm_action = server::confirm_named_component_action<test_server>;

    enum class state
    {
        pending,
        confirmed,
        deleted
    };

    // another object, deleting an object twice would change the count
    hpx::id_type other =
        hpx::new_<test_server>(target, hpx::id_type{}, false).get();
    wait_for_instances(target, 1);

    auto const home_id = hpx::naming::get_locality_id_from_id(home);
    for (state const s : {state::pending, state::confirmed, state::deleted})
    {
        hpx::naming::gid_type const id = make_id_action()(home).get_gid();
        hpx::naming::address const addr =
            hpx::async<create_action>(target, id, hpx::id_type{}, false).get();
        wait_for_instances(target, 2);

        if (s == state::confirmed)
        {
            HPX_TEST(hpx::async<confirm_action>(target, id, true).get());
        }
        else if (s == state::deleted)
        {
            lose_locality_action()(target, home_id);
            wait_for_instances(target, 1);
            rejoin_locality_action()(target, home_id);
        }

        HPX_TEST(!hpx::async<confirm_action>(target, id, false).get());
        HPX_TEST_EQ(
            get_instances_action()(target), s == state::confirmed ? 2 : 1);

        if (s == state::confirmed)
        {
            // it isn't pending anymore, delete it like AGAS does
            hpx::agas::destroy_component(
                hpx::naming::detail::get_stripped_gid(id), addr);
            wait_for_instances(target, 1);
        }
    }
    other = hpx::invalid_id;
    wait_for_instances(target, 0);
    std::cout << "Objects given up were deleted only while pending.\n";
}

// The target has returned the address, but takes the home for lost before the
// confirmation arrives
void test_loss_before_confirmation(hpx::id_type const& caller,
    hpx::id_type const& home, hpx::id_type const& target)
{
    lose_home_on_confirm_action()(
        target, hpx::naming::get_locality_id_from_id(home));

    bool failed = false;
    try
    {
        create_on_caller_action()(caller, home, target, hpx::id_type{}, false)
            .get();
    }
    catch (hpx::exception const& e)
    {
        failed = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::locality_was_disconnected);
        HPX_TEST(std::string(e.what()).find("the target deleted the object") !=
            std::string::npos);
    }
    HPX_TEST(failed);
    HPX_TEST_EQ(get_instances_action()(target), 0);

    // this was done only once, creating an object works again
    hpx::id_type id =
        create_on_caller_action()(caller, home, target, hpx::id_type{}, false)
            .get();
    wait_for_instances(target, 1);
    id = hpx::invalid_id;
    wait_for_instances(target, 0);
    std::cout << "Object deleted before its confirmation arrived.\n";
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
        test_give_up(localities[1], localities[2]);
        test_loss_before_confirmation(
            localities[0], localities[1], localities[2]);
        test_loss_before_confirmation(
            localities[1], localities[1], localities[2]);
        HPX_TEST_EQ(test_already_lost_action()(localities[0], localities[0],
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
