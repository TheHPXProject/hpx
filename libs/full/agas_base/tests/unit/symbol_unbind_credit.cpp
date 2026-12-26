//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/init_runtime_local.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <utility>

namespace {
    using hpx::naming::gid_type;

    gid_type const object(0x1234, 0x5678);
    decltype(hpx::agas::detail::incref_async) original_incref;
    gid_type const earlier(0x3456, 0x9876);
    std::int64_t returned_credits = 0;
    std::atomic<std::int64_t> abandoned_credits{0};
    decltype(hpx::agas::detail::decref) original_decref;

    void count_decref(
        gid_type const& gid, std::int64_t credits, hpx::error_code& ec)
    {
        if (gid == earlier)
            returned_credits += credits;
        else if (gid == object)
            abandoned_credits += credits;
        else
            original_decref(gid, credits, ec);
    }

    hpx::promise<void>* started;
    hpx::promise<std::int64_t>* reply;

    hpx::future_or_value<std::int64_t> delay_incref(gid_type const& gid,
        std::int64_t credits, hpx::id_type const& keep_alive)
    {
        if (gid != object)
            return original_incref(gid, credits, keep_alive);

        auto result = reply->get_future();
        started->set_value();
        return result;
    }

    void test_unbind(bool conditional, bool interrupt = false)
    {
        hpx::agas::server::symbol_namespace names;
        auto bound = object;
        hpx::naming::detail::set_credit_for_gid(bound, 2);
        HPX_TEST(names.bind("test", bound));
        hpx::promise<void> entered;
        hpx::promise<std::int64_t> replenished;
        started = &entered;
        reply = &replenished;

        auto resolved = hpx::async([&] { return names.resolve("test"); });
        entered.get_future().get();

        hpx::promise<hpx::thread::id> waiter;
        auto removed = hpx::async([&] {
            waiter.set_value(hpx::this_thread::get_id());
            if (!conditional)
                return names.unbind("test");

            auto [matched, id] = names.unbind_if_equals("test", object);
            HPX_TEST(matched);
            if (!matched)
                return gid_type{};
            // The test supplies synthetic credits without an AGAS object.
            id.make_unmanaged();
            return id.get_gid();
        });

        // Rebinding proves that the old entry has been detached, even when
        // its unbind is still waiting for the incref result.
        gid_type const replacement(0x2345, 0x6789);
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        bool rebound = names.bind("test", replacement);
        while (!rebound && std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::yield();
            rebound = names.bind("test", replacement);
        }
        HPX_TEST(rebound);
        if (rebound && interrupt)
        {
            hpx::thread::interrupt(waiter.get_future().get());
            HPX_TEST(removed.wait_for(std::chrono::seconds(5)) ==
                hpx::future_status::ready);
        }
        replenished.set_value(0);

        auto const split = resolved.get();

        HPX_TEST_EQ(hpx::naming::detail::get_credit_from_gid(split),
            std::int64_t(HPX_GLOBALCREDIT_INITIAL));
        if (rebound && interrupt)
        {
            bool interrupted = false;
            try
            {
                removed.get();
            }
            catch (hpx::thread_interrupted const&)
            {
                interrupted = true;
            }
            HPX_TEST(interrupted);
            HPX_TEST_EQ(abandoned_credits.load(),
                std::int64_t(HPX_GLOBALCREDIT_INITIAL));
        }
        else
        {
            HPX_TEST_EQ(hpx::naming::detail::get_credit_from_gid(removed.get()),
                std::int64_t(HPX_GLOBALCREDIT_INITIAL));
        }
        if (rebound)
            HPX_TEST_EQ(names.unbind("test"), replacement);
    }
    void test_async_unbind()
    {
        hpx::agas::server::symbol_namespace names;
        auto bound = object;
        hpx::naming::detail::set_credit_for_gid(bound, 2);
        HPX_TEST(names.bind("test", bound));

        hpx::promise<void> entered;
        hpx::promise<std::int64_t> replenished;
        started = &entered;
        reply = &replenished;
        auto resolved = hpx::async([&] { return names.resolve("test"); });
        entered.get_future().get();

        // Only this thread can release the incref reply. Unbinding must
        // return its future before the last reader can deliver the credits.
        auto removed = names.try_unbind_async("test");
        HPX_TEST(removed.valid());
        HPX_TEST(!removed.is_ready());
        replenished.set_value(0);
        resolved.get();
        auto id = removed.get();
        HPX_TEST_EQ(hpx::naming::detail::get_credit_from_gid(id.get_gid()),
            std::int64_t(HPX_GLOBALCREDIT_INITIAL));
        id.make_unmanaged();
    }

    void test_failed_iteration()
    {
        hpx::agas::server::symbol_namespace names;
        auto first = earlier;
        hpx::naming::detail::set_credit_for_gid(first, 8);
        HPX_TEST(names.bind("a", first));
        auto second = object;
        hpx::naming::detail::set_credit_for_gid(second, 2);
        HPX_TEST(names.bind("b", second));

        hpx::promise<void> entered;
        hpx::promise<std::int64_t> failed;
        started = &entered;
        reply = &failed;
        failed.set_exception(
            std::make_exception_ptr(std::runtime_error("split failed")));

        bool failed_split = false;
        try
        {
            names.iterate("");
        }
        catch (std::runtime_error const&)
        {
            failed_split = true;
        }
        HPX_TEST(failed_split);
        HPX_TEST_EQ(returned_credits, std::int64_t(4));
    }
}    // namespace

int hpx_main()
{
    test_unbind(false);
    test_unbind(true);
    test_unbind(false, true);
    test_async_unbind();
    test_failed_iteration();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    original_incref =
        std::exchange(hpx::agas::detail::incref_async, delay_incref);
    original_decref = std::exchange(hpx::agas::detail::decref, count_decref);
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    hpx::agas::detail::decref = original_decref;
    hpx::agas::detail::incref_async = original_incref;
    return hpx::util::report_errors();
}
