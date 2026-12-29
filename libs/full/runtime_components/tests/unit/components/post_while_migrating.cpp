//  Copyright (c) 2026 TheHPXProject
//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that hpx::post and hpx::async return without waiting if their target
// is being migrated, also on the locality that manages the id of the target.
// Otherwise two objects whose actions post to each other while both are being
// migrated wait for each other forever: an object is migrated only once its
// actions have finished (#9099).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <utility>
#include <vector>

namespace {

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{30};

    // Of the locality the actions below run on: the number of actions that
    // currently hold their object, and whether they may go on.
    std::atomic<std::size_t> holding{0};
    std::atomic<bool> released{false};

    template <typename Pred>
    bool wait_until(Pred&& pred)
    {
        auto const deadline = std::chrono::steady_clock::now() + test_timeout;
        while (!pred())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    void hold_object()
    {
        ++holding;
        HPX_TEST(wait_until([] { return released.load(); }));
        --holding;
    }
}    // namespace

std::size_t num_holding()
{
    return holding.load();
}
HPX_PLAIN_ACTION(num_holding, num_holding_action)

void set_released(bool const value)
{
    released = value;
}
HPX_PLAIN_ACTION(set_released, set_released_action)

// Whether the given object, which lives on the locality this runs on, is being
// migrated. An object is marked as such after AGAS has begun its migration.
bool is_migrating(hpx::id_type const& id)
{
    return hpx::agas::was_object_migrated(id.get_gid(), [] {
        return hpx::components::pinned_ptr();
    }).first;
}
HPX_PLAIN_ACTION(is_migrating, is_migrating_action)

///////////////////////////////////////////////////////////////////////////////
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
      , calls_(rhs.calls_.load())
    {
    }
    test_server(test_server&& rhs) noexcept
      : calls_(rhs.calls_.load())
    {
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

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

    // keeps the object from being migrated until it is released
    void hold() const
    {
        hold_object();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, hold, hold_action)

    // the same, and posts to the given objects before it returns
    void hold_and_post(std::vector<hpx::id_type> const& targets) const;
    HPX_DEFINE_COMPONENT_ACTION(
        test_server, hold_and_post, hold_and_post_action)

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

using hold_action = test_server::hold_action;
HPX_REGISTER_ACTION_DECLARATION(hold_action)
HPX_REGISTER_ACTION(hold_action)

using hold_and_post_action = test_server::hold_and_post_action;
HPX_REGISTER_ACTION_DECLARATION(hold_and_post_action)
HPX_REGISTER_ACTION(hold_and_post_action)

void test_server::hold_and_post(std::vector<hpx::id_type> const& targets) const
{
    hold_object();
    for (hpx::id_type const& target : targets)
    {
        hpx::post<call_action>(target);
    }
}

///////////////////////////////////////////////////////////////////////////////
// This locality manages the id of the object, which is migrated from source to
// target. Nothing called here waits for that.
void test_calls_return(hpx::id_type const& source, hpx::id_type const& target)
{
    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here()).get();
    if (source != hpx::find_here())
    {
        hpx::components::migrate<test_server>(id, source).get();
    }

    set_released_action()(source, false);
    hpx::future<void> held = hpx::async(hold_action(), id);
    HPX_TEST(wait_until([&] { return num_holding_action()(source) == 1; }));

    hpx::future<hpx::id_type> migrated =
        hpx::components::migrate<test_server>(id, target);
    HPX_TEST(wait_until([&] { return is_migrating_action()(source, id); }));

    // on another thread, for this one to be able to release the object if the
    // calls do wait
    hpx::future<hpx::future<hpx::id_type>> calls = hpx::async([id] {
        hpx::post<call_action>(id);
        return hpx::async(call_action(), id);
    });
    HPX_TEST(calls.wait_for(test_timeout / 3) == hpx::future_status::ready);
    HPX_TEST(!migrated.is_ready());

    set_released_action()(source, true);
    held.get();
    migrated.get();

    // the calls were held back until the object has arrived
    HPX_TEST_EQ(calls.get().get(), target);
    HPX_TEST(wait_until([&] { return num_calls_action()(id) == 2; }));
}

///////////////////////////////////////////////////////////////////////////////
// Two objects are being migrated while an action of each one posts to the
// other one, and to its own object.
void test_objects_post_to_each_other(hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::vector<hpx::id_type> const ids = {
        hpx::new_<test_server>(here).get(), hpx::new_<test_server>(here).get()};

    released = false;
    std::vector<hpx::future<void>> held;
    for (hpx::id_type const& id : ids)
    {
        held.push_back(hpx::async(hold_and_post_action(), id, ids));
    }
    HPX_TEST(wait_until([] { return holding == 2; }));

    std::vector<hpx::future<hpx::id_type>> migrated;
    for (hpx::id_type const& id : ids)
    {
        migrated.push_back(hpx::components::migrate<test_server>(id, target));
    }
    for (hpx::id_type const& id : ids)
    {
        HPX_TEST(wait_until([&] { return is_migrating(id); }));
    }
    released = true;

    for (auto const& f : migrated)
    {
        bool const finished =
            f.wait_for(test_timeout) == hpx::future_status::ready;
        HPX_TEST(finished);
        if (!finished)
        {
            // the runtime can't be shut down anymore
            std::_Exit(hpx::util::report_errors());
        }
    }
    hpx::wait_all(held);

    for (hpx::id_type const& id : ids)
    {
        HPX_TEST(wait_until([&] { return num_calls_action()(id) == 2; }));
        HPX_TEST_EQ(call_action()(id), target);
    }
}

int main()
{
    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
    if (!remote.empty())
    {
        test_calls_return(hpx::find_here(), remote[0]);
        test_calls_return(remote[0], hpx::find_here());
        test_objects_post_to_each_other(remote[0]);
    }
    return hpx::util::report_errors();
}
#endif
