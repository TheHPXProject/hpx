//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An action that runs with a continuation delivers its result to the LCO of
// the continuation (hpx::actions::trigger), or the exception it threw. Once the
// parcel layer has accepted a parcel (see parcel::set_accepted), sending it
// doesn't throw anymore: the parcel may be delivered regardless, and an error
// is reported through its write handler. Otherwise an LCO could get the value
// and an error on top of it: the first message completes the LCO, and an LCO
// may be gone by then (a promise deletes itself once it has its value), so a
// second message would reach a deleted object.
//
// This test installs a message handler for the action that sets the value of
// the LCO used here. The handler passes the parcel on to the parcelport (which
// accepts it) and throws afterwards. The LCO counts the values and the errors
// it receives: it must see the value only.
//
// An exception that comes before the parcel was accepted must still reach the
// LCO:
//  - a continuation callback that throws completes the future of
//    hpx::async_continue with that exception,
//  - a result that fails to serialize completes the future with that error,
//  - an action that fails after it sent an unrelated parcel (which went
//    through the throwing message handler) delivers its own exception.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/include/parcelset.hpp>
#include <hpx/include/post.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The value sent to the LCO. A type of its own, so that the set_value action
// for it, and the message handler installed for that action below, are used
// by this test only.
struct test_value
{
    std::uint32_t locality;
    int value;
};

using base_lco_type = hpx::lcos::base_lco_with_value<test_value>;
using set_value_action = base_lco_type::set_value_action;
using get_value_action = base_lco_type::get_value_action;

///////////////////////////////////////////////////////////////////////////////
// Number of parcels the message handler below has passed on before throwing.
std::atomic<int> parcels_handed_on(0);

// A message handler that takes the parcel, hands it on to the parcelport (it
// will be delivered), and then throws, as a message handler that runs out of
// memory while it updates its own state after accepting the parcel would.
struct throwing_message_handler final
  : hpx::parcelset::policies::message_handler
{
    void put_parcel(hpx::parcelset::locality const& dest,
        hpx::parcelset::parcel p, write_handler_type f) override
    {
        // the parcelport the parcel handler picked for this destination
        hpx::parcelset::parcelport* const pp =
            hpx::get_runtime_distributed().get_parcel_handler().find_parcelport(
                dest.type());
        HPX_TEST(pp != nullptr);
        if (pp == nullptr)
        {
            return;    // the test has failed already
        }

        pp->put_parcel(dest, HPX_MOVE(p), HPX_MOVE(f));
        parcels_handed_on.fetch_add(1, std::memory_order_relaxed);

        HPX_THROW_EXCEPTION(hpx::error::network_error,
            "throwing_message_handler::put_parcel",
            "failing after the parcel was handed on");
    }

    bool flush(flush_mode, bool) override
    {
        return false;    // nothing is buffered
    }
};

// Install the message handler for the set_value action of the LCO. This has to
// be visible before the action is registered below.
template <>
struct hpx::traits::action_message_handler<set_value_action>
{
    static hpx::parcelset::policies::message_handler* call(
        hpx::parcelset::locality const&)
    {
        static throwing_message_handler handler;
        return &handler;
    }
};

HPX_REGISTER_ACTION_DECLARATION(set_value_action, test_value_set_value_action)
HPX_REGISTER_ACTION(set_value_action, test_value_set_value_action)
HPX_REGISTER_ACTION_DECLARATION(get_value_action, test_value_get_value_action)
HPX_REGISTER_ACTION(get_value_action, test_value_get_value_action)

///////////////////////////////////////////////////////////////////////////////
// An LCO that counts what it receives. Unlike a promise, it stays alive after
// it got its value, so an error that arrives after the value is seen here
// instead of reaching a deleted object.
class counting_lco
  : public base_lco_type
  , public hpx::components::managed_component_base<counting_lco>
{
    using base_type = hpx::components::managed_component_base<counting_lco>;

public:
    using base_type_holder = base_lco_type;

    // disambiguate base classes
    using base_type::finalize;
    using wrapping_type = base_type::wrapping_type;

    static hpx::components::component_type get_component_type()
    {
        return hpx::components::get_component_type<counting_lco>();
    }
    static void set_component_type(hpx::components::component_type type)
    {
        hpx::components::set_component_type<counting_lco>(type);
    }

    void set_value(test_value&& v) override
    {
        values_.fetch_add(1, std::memory_order_relaxed);

        // set_value of a local promise throws if it is called a second time,
        // the count above records the value anyway
        value_received_.set_value(v.value);
    }

    void set_exception(std::exception_ptr const& e) override
    {
        std::string what = hpx::get_error_what(e);
        std::cerr << "counting_lco: error received: " << what << "\n";

        // keep the message of the first error, for wait_for_error
        if (errors_.fetch_add(1, std::memory_order_relaxed) == 0)
        {
            error_received_.set_value(HPX_MOVE(what));
        }
    }

    test_value get_value() override
    {
        return test_value{};
    }

    // Wait for the value and return it. Return -1 if it doesn't arrive in
    // time: a test that fails must not hang.
    int wait_for_value()
    {
        if (value_.wait_for(std::chrono::seconds(10)) !=
            hpx::future_status::ready)
        {
            return -1;
        }
        return value_.get();
    }

    // Wait for an error and return its message. Return an empty string if
    // none arrives in time.
    std::string wait_for_error()
    {
        if (error_.wait_for(std::chrono::seconds(10)) !=
            hpx::future_status::ready)
        {
            return {};
        }
        return error_.get();
    }

    // Give a message that isn't expected time to arrive: there is no event
    // to wait for.
    void settle() const
    {
        hpx::this_thread::sleep_for(std::chrono::seconds(2));
    }

    int values() const noexcept
    {
        return values_.load(std::memory_order_relaxed);
    }

    int errors() const noexcept
    {
        return errors_.load(std::memory_order_relaxed);
    }

private:
    hpx::promise<int> value_received_;
    hpx::shared_future<int> value_ = value_received_.get_future();
    hpx::promise<std::string> error_received_;
    hpx::shared_future<std::string> error_ = error_received_.get_future();
    std::atomic<int> values_{0};
    std::atomic<int> errors_{0};
};

using counting_lco_component = hpx::components::managed_component<counting_lco>;
HPX_REGISTER_DERIVED_COMPONENT_FACTORY(counting_lco_component,
    counting_lco_component, "base_lco_with_value_trigger_test_value")

///////////////////////////////////////////////////////////////////////////////
// The actions whose results are sent to the LCO: one is scheduled on a thread
// of its own (its result is delivered by hpx::actions::trigger), the other one
// runs directly when its parcel is decoded (hpx::detail::call_sync).
test_value produce(int value)
{
    return test_value{hpx::get_locality_id(), value};
}
HPX_PLAIN_ACTION(produce, produce_action)

test_value produce_direct(int value)
{
    return test_value{hpx::get_locality_id(), value};
}
HPX_PLAIN_DIRECT_ACTION(produce_direct, produce_direct_action)

///////////////////////////////////////////////////////////////////////////////
template <typename Action>
void test_value_handed_on(hpx::id_type const& there, int value)
{
    hpx::id_type const lco = hpx::new_<counting_lco>(hpx::find_here()).get();
    std::shared_ptr<counting_lco> const ptr =
        hpx::get_ptr<counting_lco>(hpx::launch::sync, lco);

    // run the action on the other locality, its result goes to the LCO here
    hpx::post_c<Action>(lco, there, value);

    // the value arrives, although sending it threw on the other locality
    HPX_TEST_EQ(ptr->wait_for_value(), value);

    // Before the fix, the error followed the value right away
    ptr->settle();

    HPX_TEST_EQ(ptr->values(), 1);
    HPX_TEST_EQ(ptr->errors(), 0);
}

///////////////////////////////////////////////////////////////////////////////
// A continuation of a type derived from the continuation type of the action,
// which hpx::post accepts as well. A direct action that runs right away here
// (hpx::detail::call_sync) must deliver its result through it.
struct derived_continuation
  : hpx::actions::typed_continuation<test_value, test_value>
{
    using base_type = hpx::actions::typed_continuation<test_value, test_value>;
    using base_type::base_type;
};

void test_derived_continuation(int value)
{
    hpx::id_type const lco = hpx::new_<counting_lco>(hpx::find_here()).get();
    std::shared_ptr<counting_lco> const ptr =
        hpx::get_ptr<counting_lco>(hpx::launch::sync, lco);

    hpx::post<produce_direct_action>(
        derived_continuation(lco), hpx::find_here(), value);

    HPX_TEST_EQ(ptr->wait_for_value(), value);
    HPX_TEST_EQ(ptr->values(), 1);
    HPX_TEST_EQ(ptr->errors(), 0);
}

///////////////////////////////////////////////////////////////////////////////
// A direct action that fails. Run right away here with a continuation that has
// no destination, forwarding its exception throws as well: that exception
// must reach the caller of hpx::post, not end the program.
test_value produce_throwing(int)
{
    throw std::runtime_error("produce_throwing");
}
HPX_PLAIN_DIRECT_ACTION(produce_throwing, produce_throwing_direct_action)

void test_forwarding_error_throws()
{
    bool caught = false;
    try
    {
        hpx::post<produce_throwing_direct_action>(
            hpx::actions::typed_continuation<test_value, test_value>(),
            hpx::find_here(), 0);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::invalid_status;
    }
    HPX_TEST(caught);
}

///////////////////////////////////////////////////////////////////////////////
// Actions that send an unrelated parcel, whose message handler throws after the
// parcel was accepted, and fail afterwards. Their own exception must reach
// their continuation: sending the unrelated parcel doesn't throw, and nothing
// that happened to it may be taken for the fate of the result.
test_value produce_failing(hpx::id_type const& other, int value)
{
    hpx::post<set_value_action>(
        other, test_value{hpx::get_locality_id(), value});
    throw std::runtime_error("produce_failing");
}
HPX_PLAIN_ACTION(produce_failing, produce_failing_action)

test_value produce_failing_direct(hpx::id_type const& other, int value)
{
    hpx::post<set_value_action>(
        other, test_value{hpx::get_locality_id(), value});
    throw std::runtime_error("produce_failing");
}
HPX_PLAIN_DIRECT_ACTION(produce_failing_direct, produce_failing_direct_action)

template <typename Action>
void test_unrelated_send_then_failure(hpx::id_type const& there, int value)
{
    hpx::id_type const lco = hpx::new_<counting_lco>(hpx::find_here()).get();
    std::shared_ptr<counting_lco> const ptr =
        hpx::get_ptr<counting_lco>(hpx::launch::sync, lco);

    hpx::id_type const other = hpx::new_<counting_lco>(hpx::find_here()).get();
    std::shared_ptr<counting_lco> const other_ptr =
        hpx::get_ptr<counting_lco>(hpx::launch::sync, other);

    hpx::post_c<Action>(lco, there, other, value);

    // the unrelated parcel arrives, the continuation gets the exception of
    // the action
    HPX_TEST_EQ(other_ptr->wait_for_value(), value);
    HPX_TEST(
        ptr->wait_for_error().find("produce_failing") != std::string::npos);

    ptr->settle();
    HPX_TEST_EQ(ptr->values(), 0);
    HPX_TEST_EQ(ptr->errors(), 1);
    HPX_TEST_EQ(other_ptr->values(), 1);
    HPX_TEST_EQ(other_ptr->errors(), 0);
}

///////////////////////////////////////////////////////////////////////////////
// A result that fails to serialize. The parcel carrying it is never accepted
// (serializing it throws while the parcel is prepared), so the error must reach
// the future instead.
struct failing_value
{
    int value = 0;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::output_archive>)
        {
            throw std::runtime_error("failing_value");
        }
        ar & value;
    }
};

HPX_REGISTER_BASE_LCO_WITH_VALUE_DECLARATION(failing_value, failing_value_lco)
HPX_REGISTER_BASE_LCO_WITH_VALUE(failing_value, failing_value_lco)

failing_value produce_unserializable()
{
    return failing_value{};
}
HPX_PLAIN_ACTION(produce_unserializable, produce_unserializable_action)

failing_value produce_unserializable_direct()
{
    return failing_value{};
}
HPX_PLAIN_DIRECT_ACTION(
    produce_unserializable_direct, produce_unserializable_direct_action)

template <typename Action>
void test_result_serialization_fails(hpx::id_type const& there)
{
    hpx::future<failing_value> f = hpx::async<Action>(there);

    // without the error the future is never completed: don't wait forever
    HPX_TEST(f.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    if (!f.is_ready())
    {
        return;
    }

    bool caught = false;
    try
    {
        f.get();
    }
    catch (std::exception const& e)
    {
        caught =
            std::string(e.what()).find("failing_value") != std::string::npos;
    }
    HPX_TEST(caught);
}

#if defined(HPX_HAVE_AUTOMATIC_SERIALIZATION_REGISTRATION)
///////////////////////////////////////////////////////////////////////////////
// Actions without a result, for the continuation that only signals completion.
void touch() {}
HPX_PLAIN_ACTION(touch, touch_action)

void touch_direct() {}
HPX_PLAIN_DIRECT_ACTION(touch_direct, touch_direct_action)

// A continuation callback that fails before it sends anything. It is sent
// along with the continuation, so it has to be serializable (it has nothing
// to serialize).
struct throwing_callback
{
    int operator()(hpx::id_type const&, test_value const&) const
    {
        throw std::runtime_error("throwing_callback");
    }

    void operator()(hpx::id_type const&) const
    {
        throw std::runtime_error("throwing_callback");
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// The future must hold the exception of the callback.
template <typename Future>
void check_callback_exception(Future& f)
{
    // without the exception the future is never completed: don't wait forever
    HPX_TEST(f.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    if (!f.is_ready())
    {
        return;
    }

    bool caught = false;
    try
    {
        f.get();
    }
    catch (std::exception const& e)
    {
        caught = std::string(e.what()).find("throwing_callback") !=
            std::string::npos;
    }
    HPX_TEST(caught);
}

// a continuation that delivers a value, with a callback
template <typename Action>
void test_callback_throws(hpx::id_type const& target)
{
    hpx::future<int> f =
        hpx::async_continue<Action>(throwing_callback{}, target, 44);
    check_callback_exception(f);
}

// a continuation that signals completion, with a callback
template <typename Action>
void test_void_callback_throws(hpx::id_type const& target)
{
    hpx::distributed::promise<void> p;
    hpx::future<void> f = p.get_future();

    hpx::post<Action>(
        hpx::actions::typed_continuation<void, hpx::util::unused_type>(
            p.get_id(), throwing_callback{}),
        target);
    check_callback_exception(f);
}
#endif

// The number of parcels the message handler on a locality has handed on.
int get_parcels_handed_on()
{
    return parcels_handed_on.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_parcels_handed_on, get_parcels_handed_on_action)

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    if (localities.empty())
    {
        std::cout << "this test requires at least two localities\n";
        return hpx::finalize();
    }

    hpx::id_type const there = localities[0];

    test_value_handed_on<produce_action>(there, 42);
    test_value_handed_on<produce_direct_action>(there, 43);

    // both values went through the throwing message handler
    HPX_TEST_EQ(hpx::sync<get_parcels_handed_on_action>(there), 2);

    // an unrelated send that is accepted doesn't hide the action's exception
    test_unrelated_send_then_failure<produce_failing_action>(there, 46);
    test_unrelated_send_then_failure<produce_failing_direct_action>(there, 47);

    // the unrelated parcels went through the throwing message handler as well
    HPX_TEST_EQ(hpx::sync<get_parcels_handed_on_action>(there), 4);

    // a result that fails to serialize completes the future with the error
    test_result_serialization_fails<produce_unserializable_action>(there);
    test_result_serialization_fails<produce_unserializable_direct_action>(
        there);

    // a continuation of a derived type, for a direct action run here
    test_derived_continuation(45);

#if defined(HPX_HAVE_AUTOMATIC_SERIALIZATION_REGISTRATION)
    // a callback that throws before anything was sent, here and there
    for (hpx::id_type const& target : {hpx::find_here(), there})
    {
        test_callback_throws<produce_action>(target);
        test_callback_throws<produce_direct_action>(target);
        test_void_callback_throws<touch_action>(target);
        test_void_callback_throws<touch_direct_action>(target);
    }
#endif

    // forwarding the exception of a direct action run here throws (last: a
    // failure ends the program)
    test_forwarding_error_throws();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // the parcel layer uses message handlers only if they are enabled
    hpx::init_params init_args;
    init_args.cfg = {"hpx.parcel.message_handlers=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
