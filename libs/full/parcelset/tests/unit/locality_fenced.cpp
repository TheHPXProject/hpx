//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcelports are told when failure detection has fenced a locality (see
// parcelport::locality_fenced), so that one that finds out by itself whether
// its peers live needn't wait for its own timeout.
//
// The test registers a parcelport that can't send anything, it only records
// what it is told; all parcels take another one. The test runs on two
// localities, both alive. The console stands in for failure detection: it
// records the other locality as lost, as a fence does (see
// hpx::parcelset::detail::locality_lost). It checks that:
//
//  - the parcelport is told once, with the endpoint of the fenced locality,
//    and not that the locality was disconnected (a fence isn't final);
//  - the calls waiting for the fenced locality are abandoned even while the
//    parcelport is still busy dropping it;
//  - an error of the parcelport has no consequences;
//  - the fenced locality is reached again once it has joined again;
//  - the late fence of an earlier epoch isn't passed on.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace fence_test {

    // names a locality by the port it listens on, which differs between the
    // localities of a test
    class locality
    {
    public:
        locality() = default;
        explicit locality(std::string port)
          : port_(HPX_MOVE(port))
        {
        }

        static constexpr char const* type() noexcept
        {
            return "fence_test";
        }

        explicit operator bool() const noexcept
        {
            return !port_.empty();
        }

        void save(hpx::serialization::output_archive& ar) const
        {
            ar << port_;
        }
        void load(hpx::serialization::input_archive& ar)
        {
            ar >> port_;
        }

    private:
        friend bool operator==(
            locality const& lhs, locality const& rhs) noexcept
        {
            return lhs.port_ == rhs.port_;
        }
        friend bool operator<(locality const& lhs, locality const& rhs) noexcept
        {
            return lhs.port_ < rhs.port_;
        }
        friend std::ostream& operator<<(std::ostream& os, locality const& l)
        {
            return os << l.port_;
        }

        std::string port_;
    };

    // what the parcelport of this locality was told
    hpx::spinlock mtx;
    std::vector<hpx::parcelset::locality> fenced;
    std::atomic<int> disconnected(0);

    // While this is reset, the parcelport is busy dropping a locality.
    hpx::shared_future<void> may_return = hpx::make_ready_future();

    std::vector<hpx::parcelset::locality> told()
    {
        std::lock_guard<hpx::spinlock> l(mtx);
        return fenced;
    }

    class parcelport final : public hpx::parcelset::parcelport
    {
    public:
        parcelport(hpx::util::runtime_configuration const& ini,
            hpx::threads::policies::callback_notifier const&)
          : hpx::parcelset::parcelport(ini,
                hpx::parcelset::locality(
                    locality(ini.get_entry("hpx.parcel.port", "0"))),
                "fence_test", 0)
        {
        }

        void locality_fenced(hpx::parcelset::locality const& loc) override
        {
            {
                std::lock_guard<hpx::spinlock> l(mtx);
                fenced.push_back(loc);
            }
            may_return.wait();

            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "fence_test::parcelport::locality_fenced",
                "the parcel handler has to cope with this");
        }

        void remove_from_connection_cache(
            hpx::parcelset::locality const&, bool) override
        {
            disconnected.fetch_add(1, std::memory_order_relaxed);
        }

        // it can't send anything
        bool can_bootstrap() const override
        {
            return false;
        }
        bool can_connect(hpx::parcelset::locality const&, bool) override
        {
            return false;
        }
        void put_parcel(hpx::parcelset::locality const&, hpx::parcelset::parcel,
            write_handler_type) override
        {
            HPX_TEST(false);
        }
        void put_parcels(hpx::parcelset::locality const&,
            std::vector<hpx::parcelset::parcel>,
            std::vector<write_handler_type>) override
        {
            HPX_TEST(false);
        }
        void send_early_parcel(
            hpx::parcelset::locality const&, hpx::parcelset::parcel) override
        {
            HPX_TEST(false);
        }

        bool run(bool) override
        {
            return true;
        }
        void flush_parcels() override {}
        void stop(bool) override {}
        bool do_background_work(
            std::size_t, hpx::parcelset::parcelport_background_mode) override
        {
            return false;
        }
        hpx::util::io_service_pool* get_thread_pool(char const*) override
        {
            return nullptr;
        }
        std::int64_t get_connection_cache_statistics(
            connection_cache_statistics_type, bool) override
        {
            return 0;
        }

        std::string get_locality_name() const override
        {
            return "fence_test";
        }
        hpx::parcelset::locality create_locality() const override
        {
            return hpx::parcelset::locality(locality());
        }
        hpx::parcelset::locality agas_locality(
            hpx::util::runtime_configuration const&) const override
        {
            return hpx::parcelset::locality(locality());
        }
    };
}    // namespace fence_test

template <>
struct hpx::traits::plugin_config_data<fence_test::parcelport>
{
    // each parcelport needs a priority of its own
    static constexpr char const* priority() noexcept
    {
        return "2";
    }

    static constexpr void init(
        int*, char***, hpx::util::command_line_handling&) noexcept
    {
    }
    static constexpr void init(hpx::resource::partitioner&) noexcept {}
    static constexpr void destroy() noexcept {}

    static constexpr char const* call() noexcept
    {
        return "";
    }
};

HPX_REGISTER_PARCELPORT(fence_test::parcelport, fence_test)

///////////////////////////////////////////////////////////////////////////////
std::uint32_t where()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(where, where_action)

// returns only once the console releases it
hpx::promise<void> release_promise;
hpx::shared_future<void> released = release_promise.get_future();

void wait_for_release()
{
    released.get();
}
HPX_PLAIN_ACTION(wait_for_release, wait_for_release_action)

void release()
{
    release_promise.set_value();
}
HPX_PLAIN_ACTION(release, release_action)

///////////////////////////////////////////////////////////////////////////////
void test_fence(hpx::id_type const& peer)
{
    namespace detail = hpx::parcelset::detail;

    std::uint32_t const peer_id = hpx::naming::get_locality_id_from_id(peer);
    HPX_TEST_EQ(where_action()(peer), peer_id);

    // Fence the peer while a call waits for it. The parcelport doesn't return
    // before the call was abandoned: that mustn't depend on it.
    hpx::promise<void> done;
    fence_test::may_return = done.get_future();

    hpx::future<void> waiting = hpx::async(wait_for_release_action(), peer);
    HPX_TEST(detail::locality_lost(peer_id, 1));

    HPX_TEST(waiting.wait_for(std::chrono::seconds(30)) ==
        hpx::future_status::ready);
    HPX_TEST(waiting.has_exception());

    // the parcelport is told
    HPX_TEST(hpx::util::detail::yield_while_count_timeout(
        []() { return fence_test::told().empty(); }, 32,
        std::chrono::seconds(30), "test_fence"));
    done.set_value();

    // The peer still runs. It joins again, and is reached.
    detail::locality_rejoined(peer_id, 2);
    HPX_TEST_EQ(where_action()(peer), peer_id);

    // a late fence of the earlier epoch isn't passed on
    HPX_TEST(!detail::locality_lost(peer_id, 1));
    release_action()(peer);

    // told once, with the endpoint of the peer
    auto const endpoints = hpx::agas::resolve_locality(peer.get_gid());
    std::vector<hpx::parcelset::locality> const told = fence_test::told();
    HPX_TEST_EQ(told.size(), static_cast<std::size_t>(1));
    HPX_TEST(told.front() == endpoints->at("fence_test"));
    HPX_TEST_EQ(fence_test::disconnected.load(std::memory_order_relaxed), 0);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_fence(peers.front());
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // add the test's parcelport to those of HPX
    parcelport_fence_test_factory_init(
        hpx::parcelset::parcelhandler::get_parcelport_factories());

    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return hpx::util::report_errors();
}
#endif
#else
int main()
{
    return 0;
}
#endif
