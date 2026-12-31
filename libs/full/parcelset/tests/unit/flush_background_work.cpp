//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcelport whose messages move on only through its background work is
// stopped (see parcelport_impl::flush_parcels_for_shutdown):
//
//  - the flush drives the background work, no other thread does;
//  - messages that are slow, but complete one after the other, are all waited
//    for, also if that takes longer than flush_timeout altogether;
//  - that is so as well if each message that completes leads to the next one,
//    so that the number of those being sent stays the same;
//  - if no message completes for flush_timeout, those being sent are aborted,
//    and the parcels still queued fail.

// The test's parcelport instantiates parcelport_impl in this executable, see
// resend_queued_parcels.cpp.
#define HPX_PARCELPORT_IMPL_EXPORT HPX_ALWAYS_EXPORT

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/testing.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/include/actions.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

void nothing() {}
HPX_PLAIN_ACTION(nothing, nothing_action)

namespace flush_test {

    class locality
    {
    public:
        static constexpr char const* type() noexcept
        {
            return "flush_test";
        }

        explicit operator bool() const noexcept
        {
            return true;
        }

        void save(hpx::serialization::output_archive&) const {}
        void load(hpx::serialization::input_archive&) {}

    private:
        friend bool operator==(locality const&, locality const&) noexcept
        {
            return true;
        }
        friend bool operator<(locality const&, locality const&) noexcept
        {
            return false;
        }
        friend std::ostream& operator<<(std::ostream& os, locality const&)
        {
            return os;
        }
    };

    // Keeps its message until the test completes it.
    struct sender : hpx::parcelset::parcelport_connection<sender>
    {
        using callback_fn_type =
            hpx::move_only_function<void(std::error_code const&)>;

        void verify_(hpx::parcelset::locality const&) const {}

        template <typename Handler, typename Postprocess>
        void async_write(Handler&& handler, Postprocess&& postprocess)
        {
            handler_ = HPX_FORWARD(Handler, handler);
            postprocess_ = HPX_FORWARD(Postprocess, postprocess);
            HPX_TEST(!writing);
            writing = shared_from_this();
        }

        // may start the next message
        static void complete(std::error_code const& ec)
        {
            auto const connection = std::exchange(writing, nullptr);
            auto handler = HPX_MOVE(connection->handler_);
            auto postprocess = HPX_MOVE(connection->postprocess_);
            handler(ec);
            connection->buffer_.clear();
            postprocess(ec, hpx::parcelset::locality(locality()), connection);
        }

        // the connection whose message is being sent
        static inline std::shared_ptr<sender> writing;

    private:
        callback_fn_type handler_;
        hpx::move_only_function<void(std::error_code const&,
            hpx::parcelset::locality const&, std::shared_ptr<sender>)>
            postprocess_;
    };

    class parcelport;
}    // namespace flush_test

template <>
struct hpx::parcelset::connection_handler_traits<flush_test::parcelport>
{
    using connection_type = flush_test::sender;
    using send_early_parcel = std::false_type;
    using do_background_work = std::true_type;
    using send_immediate_parcels = std::true_type;
    using is_connectionless = std::true_type;

    static constexpr char const* type() noexcept
    {
        return "flush_test";
    }
    static constexpr char const* pool_name() noexcept
    {
        return "parcel-pool-flush-test";
    }
    static constexpr char const* pool_name_postfix() noexcept
    {
        return "-flush-test";
    }
};

namespace flush_test {

    class parcelport final : public hpx::parcelset::parcelport_impl<parcelport>
    {
        using base_type = hpx::parcelset::parcelport_impl<parcelport>;

    public:
        using sender_type = sender;

        // The background work completes one of num_messages after each
        // interval, none if that is zero. If immediate is false, it completes
        // the messages with the queued parcels in the same way.
        parcelport(hpx::util::runtime_configuration const& ini,
            hpx::threads::policies::callback_notifier const& notifier,
            std::size_t num_messages, std::chrono::milliseconds interval,
            bool immediate = true)
          : base_type(ini, hpx::parcelset::locality(locality()), notifier)
          , interval_(interval)
          , last_(std::chrono::steady_clock::now())
          , pending_(num_messages)
          , immediate_(immediate)
        {
        }

        bool do_run()
        {
            return true;
        }
        void do_stop() {}

        bool background_work(
            std::size_t, hpx::parcelset::parcelport_background_mode)
        {
            auto const now = std::chrono::steady_clock::now();
            if (pending_sends() == 0 || interval_ == 0ms ||
                now - last_ < interval_)
            {
                return false;
            }
            last_ = now;
            ++completed;
            if (sender::writing)
            {
                sender::complete(std::error_code());
            }
            else
            {
                --pending_;
            }
            return true;
        }

        std::size_t pending_sends() const noexcept
        {
            return pending_ + (sender::writing ? 1 : 0);
        }

        void abort_outgoing_connections(std::error_code const& ec)
        {
            reason = ec;
            aborted += pending_sends();
            pending_ = 0;
            if (sender::writing)
            {
                sender::complete(ec);
            }
        }

        bool can_send_immediate() const noexcept
        {
            return immediate_;
        }
        bool can_send_immediate(hpx::parcelset::locality const&) const noexcept
        {
            return false;    // busy
        }
        bool send_immediate(hpx::parcelset::parcelport*,
            hpx::parcelset::locality const&, sender::parcel_buffer_type,
            sender::callback_fn_type&&)
        {
            HPX_TEST(false);
            return true;
        }
        std::shared_ptr<sender> create_connection(
            hpx::parcelset::locality const&, hpx::error_code&)
        {
            HPX_TEST(!immediate_);
            return std::make_shared<sender>();
        }

        void queue(write_handler_type handler)
        {
            hpx::parcelset::parcel p;
            if (!immediate_)
            {
                // each one fills a message
                p = hpx::parcelset::parcel(
                    hpx::parcelset::detail::create_parcel::call(
                        hpx::naming::get_gid_from_locality_id(1),
                        hpx::naming::address(
                            hpx::naming::get_gid_from_locality_id(1),
                            hpx::components::to_int(hpx::components::
                                    component_enum_type::plain_function),
                            nullptr),
                        nothing_action(), hpx::launch::async));
                p.size() =
                    static_cast<std::size_t>(get_max_outbound_message_size());
                p.buffer_size() = 4096;    // more than it needs
            }
            this->enqueue_parcels(
                hpx::parcelset::locality(locality()), &p, &handler, 1);
        }

        std::string get_locality_name() const override
        {
            return "flush_test";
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

        std::size_t completed = 0;
        std::size_t aborted = 0;
        std::error_code reason;

    private:
        std::chrono::milliseconds interval_;
        std::chrono::steady_clock::time_point last_;
        std::size_t pending_;
        bool immediate_;
    };
}    // namespace flush_test

int main(int argc, char** argv)
{
    hpx::util::set_hpx_prefix("/");
    std::vector<std::string> const config{
        "[hpx.parcel.flush_test]", "flush_timeout = 500"};
    hpx::util::runtime_configuration const ini(
        argc > 0 ? argv[0] : "", hpx::runtime_mode::console, config);
    hpx::threads::policies::callback_notifier const notifier;

    // the runtime does this when it starts: the parcels need the action's id
    hpx::actions::detail::action_registry::instance().fill_missing_typenames();

    // slow: takes 1 s altogether
    {
        flush_test::parcelport pp(ini, notifier, 10, 100ms);
        HPX_TEST(pp.run(false));
        pp.initialized();
        pp.stop();
        HPX_TEST_EQ(pp.completed, std::size_t(10));
        HPX_TEST_EQ(pp.aborted, std::size_t(0));
        HPX_TEST(!pp.reason);
    }

    // slow, and each message that completes leads to the next one
    {
        flush_test::parcelport pp(ini, notifier, 0, 200ms, false);
        HPX_TEST(pp.run(false));
        pp.initialized();

        int sent = 0;
        int failed = 0;
        std::function<void()> const send = [&] {
            pp.queue(
                [&](std::error_code const& ec, hpx::parcelset::parcel const&) {
                    ++(ec ? failed : sent);
                    if (!ec && sent != 5)
                    {
                        send();
                    }
                });
        };
        send();
        pp.stop();
        HPX_TEST_EQ(sent, 5);
        HPX_TEST_EQ(failed, 0);
        HPX_TEST_EQ(pp.completed, std::size_t(5));
        HPX_TEST_EQ(pp.aborted, std::size_t(0));
        HPX_TEST(!pp.reason);
    }

    // stuck
    {
        flush_test::parcelport pp(ini, notifier, 3, 0ms);
        HPX_TEST(pp.run(false));
        pp.initialized();

        int calls = 0;
        std::error_code queued;
        pp.queue([&](std::error_code const& ec, hpx::parcelset::parcel const&) {
            ++calls;
            queued = ec;
        });

        auto const start = std::chrono::steady_clock::now();
        pp.stop();
        auto const elapsed = std::chrono::steady_clock::now() - start;
        HPX_TEST(elapsed >= 500ms);
        HPX_TEST(elapsed < 10s);
        HPX_TEST_EQ(pp.completed, std::size_t(0));
        HPX_TEST_EQ(pp.aborted, std::size_t(3));
        HPX_TEST(pp.reason == std::make_error_code(std::errc::timed_out));
        HPX_TEST_EQ(calls, 1);
        HPX_TEST(queued == std::make_error_code(std::errc::timed_out));
    }

    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
#endif
