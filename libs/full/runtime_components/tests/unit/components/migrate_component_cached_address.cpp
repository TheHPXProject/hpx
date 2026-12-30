//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a locality may hold an outdated address of a migratable object in
// its AGAS cache. The object migrates to the very locality that has cached the
// address it had before:
//
// - The new instance must not be discarded. After each migration, the target
//   locality checks whether it was committed, it must not take the outdated
//   address for the current one.
// - hpx::get_ptr has to find the new instance.
// - All calls have to reach the object, each of them once.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The number of instances of the object alive on this locality
std::atomic<int> alive(0);

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server()
    {
        ++alive;
    }

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs)
      : base_type(rhs)
      , calls_(rhs.calls_.load())
    {
        ++alive;
    }
    test_server(test_server&& rhs) noexcept
      : calls_(rhs.calls_.load())
    {
        ++alive;
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server()
    {
        --alive;
    }

    // returns the locality it was executed on
    hpx::id_type call()
    {
        ++calls_;
        return hpx::find_here();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    std::size_t num_calls() const
    {
        return calls_;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, num_calls, num_calls_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        std::size_t calls = calls_;
        // clang-format off
        ar & calls;
        // clang-format on
        calls_ = calls;
    }

    std::atomic<std::size_t> calls_ = 0;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

using num_calls_action = test_server::num_calls_action;
HPX_REGISTER_ACTION_DECLARATION(num_calls_action)
HPX_REGISTER_ACTION(num_calls_action)

///////////////////////////////////////////////////////////////////////////////
int num_alive()
{
    return alive;
}
HPX_PLAIN_ACTION(num_alive, num_alive_action)

// Calls the object from the locality this runs on until the address of the
// object is in the cache there. Returns the number of calls, 0 if the address
// wasn't cached.
std::size_t call_until_cached(hpx::id_type const& id)
{
    for (std::size_t calls = 1; calls != 1000; ++calls)
    {
        call_action()(id);

        hpx::naming::address addr;
        if (hpx::agas::resolve_cached(id.get_gid(), addr))
        {
            return calls;
        }

        // the locality that has routed the call updates the cache
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return 0;
}
HPX_PLAIN_ACTION(call_until_cached, call_until_cached_action)

// Calls the object from the locality this runs on
hpx::id_type call_object(hpx::id_type const& id)
{
    return call_action()(id);
}
HPX_PLAIN_ACTION(call_object, call_object_action)

// Runs where the object lives, an update with its old address arrives late
void call_and_get_ptr(
    hpx::id_type const& id, hpx::naming::address const& old_address)
{
    hpx::agas::update_cache_entry(id.get_gid(), old_address);

    hpx::naming::address cached;
    HPX_TEST(!hpx::agas::resolve_cached(id.get_gid(), cached) ||
        cached.locality_ == hpx::find_here().get_gid());
    HPX_TEST_EQ(hpx::agas::resolve(hpx::launch::sync, id).locality_,
        hpx::find_here().get_gid());

    // not before a wrongly discarded instance would be gone
    hpx::this_thread::sleep_for(std::chrono::milliseconds(50));

    HPX_TEST_EQ(num_alive(), 1);
    HPX_TEST_NEQ(
        hpx::get_ptr<test_server>(hpx::launch::sync, id).get(), nullptr);
    HPX_TEST_EQ(call_action()(id), hpx::find_here());
}
HPX_PLAIN_ACTION(call_and_get_ptr, call_and_get_ptr_action)

///////////////////////////////////////////////////////////////////////////////
// This locality manages the id of the object.
void test_cached_address(hpx::id_type const& there)
{
    {
        hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();
        hpx::naming::address const first =
            hpx::agas::resolve(hpx::launch::sync, id);

        std::size_t const calls = call_until_cached_action()(there, id);
        HPX_TEST_NEQ(calls, static_cast<std::size_t>(0));

        // the locality 'there' has an outdated address of the object now
        hpx::components::migrate<test_server>(id, there).get();
        call_and_get_ptr_action()(there, id, first);

        // The same after it was away. A locality the object has left caches
        // the new address, too.
        hpx::components::migrate<test_server>(id, hpx::find_here()).get();
        hpx::naming::address const second =
            hpx::agas::resolve(hpx::launch::sync, id);
        std::size_t const more_calls = call_until_cached_action()(there, id);
        HPX_TEST_NEQ(more_calls, static_cast<std::size_t>(0));
        HPX_TEST_EQ(call_object_action()(there, id), hpx::find_here());
        hpx::components::migrate<test_server>(id, there).get();
        call_and_get_ptr_action()(there, id, second);

        HPX_TEST_EQ(num_calls_action()(id), calls + more_calls + 3);
    }

    // wait for the object to be deleted, the next round counts the instances
    for (int i = 0; i != 3000 && num_alive_action()(there) != 0; ++i)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST_EQ(num_alive_action()(there), 0);
}

int main()
{
    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
    if (!remote.empty())
    {
        for (int i = 0; i != 10; ++i)
        {
            test_cached_address(remote[0]);
        }
    }
    return hpx::util::report_errors();
}
#endif
