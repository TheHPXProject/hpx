//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcelport loses its link to a locality that is alive while parcels are
// queued for it. They must reach the locality through another parcelport (see
// parcelhandler::resend_parcels): one of them may carry the result of a call,
// whose caller would wait forever.
//
// The test registers a parcelport with a link that it can cut. It is preferred
// to all others, has two connections to each locality (the fewest possible),
// and its messages are never written: the first two hold the connections,
// everything after them stays queued. The test runs on two localities, the
// console sends to the other one through this parcelport and cuts the link
// then. It checks that:
//
//  - every queued parcel arrives, once: calls, a value for a promise on the
//    other locality, and an id whose credits were split for the first
//    parcelport already;
//  - no credit of that id is lost: its component is destroyed in the end;
//  - a parcel arrives as well if the parcelport got it before the link was cut,
//    but it had to wait for a future until after that;
//  - the messages that were being written aren't sent again;
//  - what is queued for a locality that failure detection has fenced isn't
//    sent through another parcelport.
//
// The parcelport is built in two ways: with connections, and with
// HPX_RESEND_TEST_IMMEDIATE as one that sends parcels right away, without
// connections, and queues them only while a message is being written (as the
// mailbox parcelports do). There is only one message at a time then.
//
// The parcels leave the queue in two ways: the parcelport gives them up itself
// (fail_pending_parcels), or it is asked to send them and has lost the link
// (is_link_lost). The test provokes both, but the background work may come
// first where the parcelport is to give them up.

// The test's parcelport instantiates parcelport_impl in this executable. By
// default MSVC would look for that in the HPX library. This has to come before
// all HPX headers, the test is compiled without the HPX module and without
// precompiled headers for that reason.
#define HPX_PARCELPORT_IMPL_EXPORT HPX_ALWAYS_EXPORT

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/include/components.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace cut_test {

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
            return "cut_test";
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

    std::error_code lost_link()
    {
        return hpx::make_system_error_code(
            hpx::error::locality_was_disconnected);
    }

#if defined(HPX_RESEND_TEST_IMMEDIATE)
    using immediate = std::true_type;
#else
    using immediate = std::false_type;
#endif

    // A connection whose message is never written: it waits until the test
    // fails it.
    class sender : public hpx::parcelset::parcelport_connection<sender>
    {
    public:
        using callback_fn_type =
            hpx::move_only_function<void(std::error_code const&)>;

        explicit sender(hpx::parcelset::locality const& there)
          : there_(there)
        {
        }

        void verify_(hpx::parcelset::locality const&) const {}

        template <typename Handler, typename Postprocess>
        void async_write(Handler&& handler, Postprocess&& postprocess)
        {
            handler_ = HPX_FORWARD(Handler, handler);
            postprocess_ = HPX_FORWARD(Postprocess, postprocess);

            std::lock_guard<hpx::spinlock> l(mtx);
            writing.push_back(shared_from_this());
        }

        void fail()
        {
            handler_(lost_link());
            if (postprocess_)
            {
                postprocess_(lost_link(), there_, shared_from_this());
            }
        }

        // the connections whose message is being written
        static inline hpx::spinlock mtx;
        static inline std::vector<std::shared_ptr<sender>> writing;

    private:
        hpx::parcelset::locality there_;
        callback_fn_type handler_;
        hpx::move_only_function<void(std::error_code const&,
            hpx::parcelset::locality const&, std::shared_ptr<sender>)>
            postprocess_;
    };

    class parcelport;
}    // namespace cut_test

template <>
struct hpx::parcelset::connection_handler_traits<cut_test::parcelport>
{
    using connection_type = cut_test::sender;
    using send_early_parcel = std::false_type;
    using do_background_work = std::false_type;
    using send_immediate_parcels = cut_test::immediate;
    using is_connectionless = cut_test::immediate;

    static constexpr char const* type() noexcept
    {
        return "cut_test";
    }
    static constexpr char const* pool_name() noexcept
    {
        return "parcel-pool-cut-test";
    }
    static constexpr char const* pool_name_postfix() noexcept
    {
        return "-cut-test";
    }
};

namespace cut_test {

    class parcelport final : public hpx::parcelset::parcelport_impl<parcelport>
    {
        using base_type = hpx::parcelset::parcelport_impl<parcelport>;

    public:
        parcelport(hpx::util::runtime_configuration const& ini,
            hpx::threads::policies::callback_notifier const& notifier)
          : base_type(ini,
                hpx::parcelset::locality(
                    locality(ini.get_entry("hpx.parcel.port", "0"))),
                notifier)
        {
            instance = this;
        }

        // whether there is a link to the other locality
        bool can_connect(hpx::parcelset::locality const&, bool) override
        {
            return linked.load(std::memory_order_acquire);
        }

        std::shared_ptr<sender> create_connection(
            hpx::parcelset::locality const& l, hpx::error_code& ec)
        {
            if (!linked.load(std::memory_order_acquire))
            {
                HPX_THROWS_IF(ec, hpx::error::locality_was_disconnected,
                    "cut_test::parcelport::create_connection",
                    "the link was cut");
                return {};
            }
            return std::make_shared<sender>(l);
        }

        bool is_link_lost(hpx::parcelset::locality const&) const noexcept
        {
            return !linked.load(std::memory_order_acquire);
        }

        // only with HPX_RESEND_TEST_IMMEDIATE
        using sender_type = sender;

        bool can_send_immediate() const noexcept
        {
            return immediate::value;
        }
        bool can_send_immediate(hpx::parcelset::locality const&) const
        {
            // The link may have been cut since the caller checked is_link_lost.
            // Once cut() has emptied writing, nothing would fail a message sent
            // now, and its parcels would be stuck. cut() resets linked before
            // that, so the lock makes it visible here.
            std::lock_guard<hpx::spinlock> l(sender::mtx);
            return immediate::value && linked.load(std::memory_order_relaxed) &&
                sender::writing.empty();
        }
        bool send_immediate(hpx::parcelset::parcelport*,
            hpx::parcelset::locality const& there,
            sender::parcel_buffer_type buffer, sender::callback_fn_type&& f)
        {
            auto const connection = std::make_shared<sender>(there);
            connection->buffer_ = HPX_MOVE(buffer);
            connection->async_write(HPX_MOVE(f), nullptr);
            return true;
        }

        // what the mailbox parcelports do once a peer is gone
        void give_up_queued(hpx::parcelset::locality const& l)
        {
            this->fail_pending_parcels(l);
        }

        // Forget the connections to l: the cache lowers their limit whenever
        // all of them were lost. Returns false if one is still in use.
        bool forget_connections(hpx::parcelset::locality const& l)
        {
            return this->connection_cache_.try_clear(l);
        }

        bool do_run()
        {
            return true;
        }
        void do_stop() {}

        std::string get_locality_name() const override
        {
            return "cut_test";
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

        static inline parcelport* instance = nullptr;
        std::atomic<bool> linked = false;
    };
}    // namespace cut_test

template <>
struct hpx::traits::plugin_config_data<cut_test::parcelport>
{
    // preferred to all others (hpxrun.py sets the priority of the one a test
    // runs with to 1000)
    static constexpr char const* priority() noexcept
    {
        return "10000";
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

HPX_REGISTER_PARCELPORT(cut_test::parcelport, cut_test)

///////////////////////////////////////////////////////////////////////////////
// the calls that ran on this locality
std::atomic<int> num_calls(0);

int call(int const i)
{
    num_calls.fetch_add(1, std::memory_order_relaxed);
    return i;
}
HPX_PLAIN_ACTION(call, call_action)

// its parcel is sent once the future is ready
int call_with_future(hpx::shared_future<int> const& f)
{
    num_calls.fetch_add(1, std::memory_order_relaxed);
    return f.get();
}
HPX_PLAIN_ACTION(call_with_future, call_with_future_action)

int take_num_calls()
{
    return num_calls.exchange(0, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(take_num_calls, take_num_calls_action)

// a component that knows whether it still exists
std::atomic<int> num_objects(0);

struct object : hpx::components::component_base<object>
{
    object()
    {
        num_objects.fetch_add(1, std::memory_order_relaxed);
    }
    ~object()
    {
        num_objects.fetch_sub(1, std::memory_order_relaxed);
    }
};
HPX_REGISTER_COMPONENT(hpx::components::component<object>, cut_test_object)

int use_object(hpx::id_type const& id)
{
    num_calls.fetch_add(1, std::memory_order_relaxed);
    return id ? 1 : 0;
}
HPX_PLAIN_ACTION(use_object, use_object_action)

// the future of a promise on this locality that the other one sets
hpx::future<int> value;

hpx::id_type make_promise()
{
    hpx::distributed::promise<int> p;
    value = p.get_future();
    return p.get_id();
}
HPX_PLAIN_ACTION(make_promise, make_promise_action)

int wait_for_value()
{
    return value.get();
}
HPX_PLAIN_ACTION(wait_for_value, wait_for_value_action)

///////////////////////////////////////////////////////////////////////////////
constexpr auto time_limit = std::chrono::seconds(10);

template <typename Pred>
bool wait_until(Pred&& pred)
{
    return hpx::util::detail::yield_while_count_timeout(
        [&] { return !pred(); }, 32, time_limit, "wait_until");
}

// From now on the parcels to the peer go through the test's parcelport.
void link(hpx::parcelset::locality const& there)
{
    cut_test::parcelport& pp = *cut_test::parcelport::instance;
    HPX_TEST(wait_until([&] { return pp.forget_connections(there); }));
    pp.linked.store(true, std::memory_order_release);
    hpx::parcelset::get_parcel_handler().reachability_changed(pp);
}

constexpr std::size_t num_connections = cut_test::immediate::value ? 1 : 2;

// Counts how often the write handler of a parcel was called, and with which
// error.
struct write_handler_calls
{
    std::atomic<int> succeeded = 0;
    std::atomic<int> disconnected = 0;
    std::atomic<int> other = 0;

    void add(std::error_code const& ec)
    {
        std::atomic<int>& counter = !ec                ? succeeded :
            hpx::parcelset::is_locality_lost_error(ec) ? disconnected :
                                                         other;
        counter.fetch_add(1, std::memory_order_release);
    }
    int total() const
    {
        return succeeded.load(std::memory_order_acquire) +
            disconnected.load(std::memory_order_acquire) +
            other.load(std::memory_order_acquire);
    }
};

// Send a call without a result, its write handler reports to the counters.
std::shared_ptr<write_handler_calls> post_call(hpx::id_type const& peer)
{
    auto calls = std::make_shared<write_handler_calls>();
    hpx::post_cb<call_action>(
        peer,
        [calls](std::error_code const& ec, hpx::parcelset::parcel const&) {
            calls->add(ec);
        },
        0);
    return calls;
}

// Send calls whose messages take all connections.
std::vector<hpx::future<int>> occupy_connections(hpx::id_type const& peer)
{
    std::vector<hpx::future<int>> calls;
    for (std::size_t i = 0; i != num_connections; ++i)
    {
        calls.push_back(hpx::async(call_action(), peer, 0));
        HPX_TEST(wait_until([i] {
            std::lock_guard<hpx::spinlock> l(cut_test::sender::mtx);
            return cut_test::sender::writing.size() > i;
        }));
    }

    // otherwise something else has taken a connection
    HPX_TEST_EQ(
        cut_test::parcelport::instance->get_pending_parcels_count(false),
        static_cast<std::int64_t>(0));
    return calls;
}

// They have failed once the link is cut.
void test_failed(std::vector<hpx::future<int>> const& calls)
{
    for (hpx::future<int> const& f : calls)
    {
        HPX_TEST(f.wait_for(time_limit) == hpx::future_status::ready);
        HPX_TEST(f.has_exception());
    }
}

void wait_for_queued(std::int64_t const count)
{
    HPX_TEST(wait_until([count] {
        return cut_test::parcelport::instance->get_pending_parcels_count(
                   false) >= count;
    }));
}

// Cut the link. With give_up the parcelport gives up what it has queued while
// the messages are still being written. Otherwise the parcels leave the queue
// when they are to be sent next, and the link is found to be lost.
void cut(hpx::parcelset::locality const& there, bool const give_up)
{
    cut_test::parcelport& pp = *cut_test::parcelport::instance;
    pp.linked.store(false, std::memory_order_release);
    if (give_up)
    {
        pp.give_up_queued(there);
    }

    std::vector<std::shared_ptr<cut_test::sender>> writing;
    {
        std::lock_guard<hpx::spinlock> l(cut_test::sender::mtx);
        std::swap(writing, cut_test::sender::writing);
    }
    for (auto const& connection : writing)
    {
        connection->fail();
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_resend(hpx::id_type const& peer,
    hpx::parcelset::locality const& there, bool const give_up)
{
    hpx::id_type const promise_id = make_promise_action()(peer);
    hpx::future<int> received = hpx::async(wait_for_value_action(), peer);
    hpx::id_type object_id = hpx::new_<object>(hpx::find_here()).get();
    HPX_TEST_EQ(num_objects.load(std::memory_order_relaxed), 1);

    link(there);
    std::vector<hpx::future<int>> const written = occupy_connections(peer);

    std::vector<hpx::future<int>> queued;
    for (int i = 1; i != 4; ++i)
    {
        queued.push_back(hpx::async(call_action(), peer, i));
    }
    hpx::future<int> used = hpx::async(use_object_action(), peer, object_id);
    hpx::set_lco_value(promise_id, 42);
    auto const posted = post_call(peer);
    wait_for_queued(6);

    // not queued yet, its argument isn't ready
    hpx::promise<int> argument;
    hpx::future<int> waiting = hpx::async(
        call_with_future_action(), peer, argument.get_future().share());

    cut(there, give_up);
    argument.set_value(7);

    // everything that was queued arrives
    for (int i = 1; i != 4; ++i)
    {
        hpx::future<int>& f = queued[i - 1];
        bool const ready = f.wait_for(time_limit) == hpx::future_status::ready;
        HPX_TEST(ready);
        if (ready)
        {
            HPX_TEST_EQ(f.get(), i);
        }
    }

    bool const was_used =
        used.wait_for(time_limit) == hpx::future_status::ready;
    HPX_TEST(was_used);
    if (was_used)
    {
        HPX_TEST_EQ(used.get(), 1);
    }

    bool const has_waited =
        waiting.wait_for(time_limit) == hpx::future_status::ready;
    HPX_TEST(has_waited);
    if (has_waited)
    {
        HPX_TEST_EQ(waiting.get(), 7);
    }

    bool const was_received =
        received.wait_for(time_limit) == hpx::future_status::ready;
    HPX_TEST(was_received);
    if (was_received)
    {
        HPX_TEST_EQ(received.get(), 42);
    }

    // The messages that were being written have failed, and their calls never
    // ran: only the five calls that were queued and the one that waited for its
    // argument did, once each.
    test_failed(written);
    HPX_TEST(wait_until([&] { return posted->total() != 0; }));
    int num_ran = 0;
    HPX_TEST(wait_until([&] {
        num_ran += take_num_calls_action()(peer);
        return num_ran >= 6;
    }));
    HPX_TEST_EQ(num_ran, 6);
    HPX_TEST_EQ(posted->succeeded.load(std::memory_order_acquire), 1);
    HPX_TEST_EQ(posted->total(), 1);

    // all credits of the id came back
    object_id = hpx::invalid_id;
    HPX_TEST(wait_until(
        [] { return num_objects.load(std::memory_order_relaxed) == 0; }));
}

#if defined(HPX_HAVE_FORCE_DISCONNECT)
void test_fenced(hpx::id_type const& peer,
    hpx::parcelset::locality const& there, std::uint64_t const epoch)
{
    namespace detail = hpx::parcelset::detail;
    std::uint32_t const peer_id = hpx::naming::get_locality_id_from_id(peer);

    link(there);
    std::vector<hpx::future<int>> const written = occupy_connections(peer);
    auto const queued = post_call(peer);
    wait_for_queued(1);

    HPX_TEST(detail::locality_lost(peer_id, epoch));
    cut(there, true);

    test_failed(written);

    // the parcel isn't sent, its write handler gets the error
    HPX_TEST(wait_until([&] { return queued->total() != 0; }));
    HPX_TEST_EQ(queued->disconnected.load(std::memory_order_acquire), 1);

    // The peer is reached again. The parcel handler still has the test's
    // parcelport as its choice, which has to pass the parcel on. Nothing of the
    // above has arrived at the peer.
    detail::locality_rejoined(peer_id, epoch + 1);
    HPX_TEST_EQ(call_action()(peer, 2), 2);
    HPX_TEST_EQ(take_num_calls_action()(peer), 1);
    HPX_TEST_EQ(queued->total(), 1);
}
#endif

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        hpx::id_type const& peer = peers.front();
        hpx::parcelset::locality const there =
            hpx::agas::resolve_locality(peer.get_gid())->at("cut_test");

        test_resend(peer, there, true);
        test_resend(peer, there, false);
#if defined(HPX_HAVE_FORCE_DISCONNECT)
        test_fenced(peer, there, 1);
#endif
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // add the test's parcelport to those of HPX
    parcelport_cut_test_factory_init(
        hpx::parcelset::parcelhandler::get_parcelport_factories());

    hpx::init_params params;
    params.cfg = {"hpx.parcel.cut_test.max_connections_per_locality!=" +
        std::to_string(num_connections)};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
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
