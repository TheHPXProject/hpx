//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Calls that are completed because their locality is removed before their
// results arrive. The other locality stays alive here, only the bookkeeping of
// this locality is told that it is gone.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

// generous, for Debug builds on loaded CI machines
constexpr std::chrono::seconds test_deadline{30};

std::atomic<bool> released(false);

// does not return before release was called
int wait_for_release()
{
    while (!released)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return 42;
}
HPX_PLAIN_ACTION(wait_for_release, wait_for_release_action)

void release()
{
    released = true;
}
HPX_PLAIN_ACTION(release, release_action)

void abandon_calls(hpx::id_type const& locality)
{
    hpx::parcelset::detail::abandon_outstanding_calls(
        hpx::naming::get_locality_id_from_id(locality));
}

template <typename Future>
hpx::error get_error_of(Future&& f)
{
    try
    {
        f.get();
    }
    catch (hpx::exception const& e)
    {
        return e.get_error();
    }
    return hpx::error::success;
}

///////////////////////////////////////////////////////////////////////////////
// Continuations that run inline and wait for another call to the same locality
// must not keep that call from being completed. Every call is waited for here,
// so the order the calls are completed in doesn't matter.
void test_waiting_continuations(hpx::id_type const& target)
{
    constexpr std::size_t num_calls = 4;

    std::vector<hpx::shared_future<int>> calls;
    for (std::size_t i = 0; i != num_calls; ++i)
    {
        calls.push_back(hpx::async<wait_for_release_action>(target).share());
    }

    std::vector<hpx::future<bool>> continuations;
    for (std::size_t i = 0; i != num_calls; ++i)
    {
        continuations.push_back(calls[i].then(hpx::launch::sync,
            [next = calls[(i + 1) % num_calls]](auto const&) {
                return next.wait_for(test_deadline) ==
                    hpx::future_status::ready;
            }));
    }

    abandon_calls(target);

    for (auto& f : continuations)
    {
        HPX_TEST(f.get());
    }
    for (auto const& f : calls)
    {
        HPX_TEST_EQ(get_error_of(f), hpx::error::locality_was_disconnected);
    }
}

// A call tracked after the abandon scan must still be completed when it
// belongs to the failed peer incarnation.
constexpr std::uint64_t test_epoch = std::uint64_t{1} << 32;

void test_late_tracked_old_call(hpx::id_type const& target)
{
    std::uint32_t const locality_id =
        hpx::naming::get_locality_id_from_id(target);
    hpx::parcelset::detail::locality_rejoined(locality_id, test_epoch);
    HPX_TEST(hpx::parcelset::detail::locality_lost(locality_id, test_epoch));

    hpx::future<int> late_call = hpx::async<wait_for_release_action>(target);
    HPX_TEST_EQ(get_error_of(late_call), hpx::error::locality_was_disconnected);
    hpx::parcelset::detail::locality_rejoined(locality_id, test_epoch + 1);
}

// Calls admitted after the fence begins but before failure publication still
// belong to the old peer. A call registered after its new join keeps its reply.
void test_rejoined_peer_call(hpx::id_type const& target)
{
    hpx::future<int> old_call = hpx::async<wait_for_release_action>(target);
    std::uint32_t const locality_id =
        hpx::naming::get_locality_id_from_id(target);
    constexpr std::uint64_t fence_epoch = test_epoch + 1;
    hpx::future<int> still_old_call =
        hpx::async<wait_for_release_action>(target);
    hpx::parcelset::detail::locality_rejoined(locality_id, fence_epoch + 1);
    hpx::future<int> new_call = hpx::async<wait_for_release_action>(target);

    HPX_TEST(!hpx::parcelset::detail::locality_lost(locality_id, fence_epoch));

    HPX_TEST_EQ(get_error_of(old_call), hpx::error::locality_was_disconnected);
    HPX_TEST_EQ(
        get_error_of(still_old_call), hpx::error::locality_was_disconnected);
    hpx::async<release_action>(target).get();
    HPX_TEST_EQ(new_call.get(), 42);
}

///////////////////////////////////////////////////////////////////////////////
// A locality that left all others (hpx::disconnect) gets no reply anymore: all
// calls still waiting for one are completed, and so is every call made
// afterwards, until resume_outstanding_calls() is called.
void test_abandon_all(hpx::id_type const& target)
{
    hpx::future<int> waiting = hpx::async<wait_for_release_action>(target);

    hpx::parcelset::detail::abandon_all_outstanding_calls();

    HPX_TEST(waiting.wait_for(test_deadline) == hpx::future_status::ready);
    if (waiting.is_ready())
    {
        HPX_TEST_EQ(
            get_error_of(waiting), hpx::error::locality_was_disconnected);
    }

    // a call made afterwards is completed right away as well
    hpx::future<int> later = hpx::async<wait_for_release_action>(target);
    HPX_TEST(later.wait_for(test_deadline) == hpx::future_status::ready);
    if (later.is_ready())
    {
        HPX_TEST_EQ(get_error_of(later), hpx::error::locality_was_disconnected);
    }

    // calls wait for their replies again
    hpx::parcelset::detail::resume_outstanding_calls();
}

///////////////////////////////////////////////////////////////////////////////
// Sending a call fails, possibly after the call was completed.
struct throws_on_copy
{
    throws_on_copy() = default;
    explicit throws_on_copy(hpx::id_type const& abandon)
      : abandon_(abandon)
    {
    }

    throws_on_copy(throws_on_copy const& rhs)
    {
        if (rhs.abandon_)
        {
            abandon_calls(rhs.abandon_);
        }
        throw std::runtime_error("throws_on_copy");
    }
    throws_on_copy& operator=(throws_on_copy const&) = delete;

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }

    hpx::id_type abandon_;
};

int take_argument(throws_on_copy const&)
{
    return 42;
}
HPX_PLAIN_ACTION(take_argument, take_argument_action)

void test_failing_post(hpx::id_type const& target)
{
    // the exception is stored in the future
    {
        throws_on_copy const arg;
        hpx::future<int> f = hpx::async<take_argument_action>(target, arg);
        HPX_TEST_THROW(f.get(), std::runtime_error);
    }

    // the call is completed first
    {
        throws_on_copy const arg(target);
        hpx::future<int> f;
        try
        {
            f = hpx::async<take_argument_action>(target, arg);
        }
        catch (...)
        {
            HPX_TEST_MSG(false, "unexpected exception");
            return;
        }
        HPX_TEST_EQ(get_error_of(f), hpx::error::locality_was_disconnected);
    }
}

///////////////////////////////////////////////////////////////////////////////
// The locality whose removal completes a call.
struct destination_of
  : hpx::lcos::packaged_action<wait_for_release_action, int, false>
{
    using base_type =
        hpx::lcos::packaged_action<wait_for_release_action, int, false>;
    using base_type::get_destination;
};

void test_destination(hpx::id_type const& target)
{
    using hpx::naming::address;

    std::uint32_t const there = hpx::naming::get_locality_id_from_id(target);

    hpx::naming::gid_type gid = target.get_gid();
    hpx::id_type const object(gid, hpx::id_type::management_type::unmanaged);
    auto destination = destination_of::get_destination(object);
    HPX_TEST_EQ(destination.locality, there);
    HPX_TEST(!destination.object);

    // The object may have been migrated away from the locality its id names,
    // and it may be migrated while the call is on its way: such a call
    // follows the object, it is affected by the loss of the locality the
    // object lives on once that happens.
    hpx::naming::detail::set_is_migratable(gid);
    hpx::id_type const migratable(
        gid, hpx::id_type::management_type::unmanaged);
    destination = destination_of::get_destination(migratable);
    HPX_TEST(destination.object == migratable.get_gid());

    // also if its current locality is known
    address const addr(
        hpx::naming::get_gid_from_locality_id(there), 0, nullptr);
    destination = destination_of::get_destination(migratable, addr);
    HPX_TEST(destination.object == migratable.get_gid());
}

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    HPX_TEST_EQ(localities.size(), static_cast<std::size_t>(1));
    if (localities.size() == 1)
    {
        hpx::id_type const& target = localities.front();
        test_destination(target);
        test_failing_post(target);
        test_waiting_continuations(target);
        test_abandon_all(target);
        test_late_tracked_old_call(target);
        test_rejoined_peer_call(target);

        // the late results are dropped
        HPX_TEST_EQ(hpx::async<wait_for_release_action>(target).get(), 42);
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
