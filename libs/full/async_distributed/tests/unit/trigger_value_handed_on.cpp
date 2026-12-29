//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An action that runs with a continuation delivers its result to the LCO of
// the continuation (hpx::actions::trigger), or the exception it threw. An
// error that keeps the result from being sent must reach the LCO, exactly
// once:
//  - a continuation callback that throws completes the future of
//    hpx::async_continue with that exception,
//  - a result that fails to serialize completes the future with the exception
//    the serialization threw (the parcel layer reports it through the write
//    handler of the result's parcel). The same holds for a set_value action
//    posted directly, and for a value sent with a continuation: the LCO of
//    the continuation gets the exception as well,
//  - a direct action run here with a continuation without destination passes
//    the failure to forward its exception on to the caller.
// A continuation of a derived type delivers the value as well.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/include/post.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The value sent to the LCO, a type of its own for this test.
struct test_value
{
    std::uint32_t locality = 0;
    int value = 0;

    // sending this value fails
    static constexpr int unserializable = -2;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::output_archive>)
        {
            if (value == unserializable)
            {
                throw std::runtime_error("test_value");
            }
        }
        // clang-format off
        ar & locality & value;
        // clang-format on
    }
};

using base_lco_type = hpx::lcos::base_lco_with_value<test_value>;
using set_value_action = base_lco_type::set_value_action;
using get_value_action = base_lco_type::get_value_action;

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
        std::cerr << "counting_lco: error received: " << hpx::get_error_what(e)
                  << "\n";
        errors_.fetch_add(1, std::memory_order_relaxed);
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
// A result that fails to serialize. The parcel carrying it is never sent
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

// The value is sent from the other locality, without hpx::set_lco_value: the
// parcel layer finds the LCO to tell through the action.
void post_unserializable(hpx::id_type const& lco)
{
    hpx::post<hpx::lcos::base_lco_with_value<failing_value>::set_value_action>(
        lco, failing_value{});
}
HPX_PLAIN_ACTION(post_unserializable, post_unserializable_action)

// The value is sent along with a continuation that waits for its arrival.
void set_unserializable(hpx::id_type const& lco, hpx::id_type const& cont)
{
    hpx::post<hpx::lcos::base_lco_with_value<failing_value>::set_value_action>(
        hpx::actions::typed_continuation<void, hpx::util::unused_type>(cont),
        lco, failing_value{});
}
HPX_PLAIN_ACTION(set_unserializable, set_unserializable_action)

// The future must hold the exception the serialization threw.
template <typename T>
void check_send_error(hpx::future<T>& f)
{
    // without the error the future is never completed: don't wait forever
    HPX_TEST(f.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    if (!f.is_ready())
    {
        return;
    }

    std::string what;
    try
    {
        f.get();
    }
    catch (std::exception const& e)
    {
        what = e.what();
    }
    HPX_TEST_MSG(what.find("failing_value") != std::string::npos, what);
}

template <typename Action>
void test_result_serialization_fails(hpx::id_type const& there)
{
    hpx::future<failing_value> f = hpx::async<Action>(there);
    check_send_error(f);
}

void test_posted_value_serialization_fails(hpx::id_type const& there)
{
    hpx::distributed::promise<failing_value> p;
    hpx::future<failing_value> f = p.get_future();

    hpx::post<post_unserializable_action>(there, p.get_id());
    check_send_error(f);
}

void test_value_with_continuation_serialization_fails(hpx::id_type const& there)
{
    hpx::distributed::promise<failing_value> p;
    hpx::future<failing_value> f = p.get_future();
    hpx::distributed::promise<void> cont;
    hpx::future<void> f_cont = cont.get_future();

    hpx::post<set_unserializable_action>(there, p.get_id(), cont.get_id());

    // both are waited for, both get the error
    check_send_error(f);
    check_send_error(f_cont);
}

// An argument that fails to serialize: the call isn't sent.
void take_unserializable(failing_value) {}
HPX_PLAIN_ACTION(take_unserializable, take_unserializable_action)

void test_argument_serialization_fails(hpx::id_type const& there)
{
    hpx::future<void> f =
        hpx::async<take_unserializable_action>(there, failing_value{});
    check_send_error(f);

    // the callback of the call finds the exception in the parcel
    hpx::promise<std::exception_ptr> p;
    hpx::future<std::exception_ptr> f_error = p.get_future();
    f = hpx::async_cb<take_unserializable_action>(
        there,
        [&p](std::error_code const& ec, hpx::parcelset::parcel const& parcel) {
            HPX_TEST(ec);
            p.set_value(parcel.send_error());
        },
        failing_value{});
    check_send_error(f);

    if (f_error.wait_for(std::chrono::seconds(10)) != hpx::future_status::ready)
    {
        // The callback may still run and use the promise: report the failure
        // and leave.
        HPX_TEST_MSG(false, "the callback wasn't called");
        hpx::util::report_errors();
        std::exit(1);
    }
    HPX_TEST(hpx::get_error_what(f_error.get()).find("failing_value") !=
        std::string::npos);
}

// The LCO gets the error exactly once, and no value.
void post_failing_test_value(hpx::id_type const& lco)
{
    hpx::post<set_value_action>(lco, test_value{0, test_value::unserializable});
}
HPX_PLAIN_ACTION(post_failing_test_value, post_failing_test_value_action)

void test_error_arrives_once(hpx::id_type const& there)
{
    hpx::id_type const lco = hpx::new_<counting_lco>(hpx::find_here()).get();
    std::shared_ptr<counting_lco> const ptr =
        hpx::get_ptr<counting_lco>(hpx::launch::sync, lco);

    hpx::async<post_failing_test_value_action>(there, lco).get();
    for (int i = 0; i != 1000 && ptr->errors() == 0; ++i)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // leave time for a second one
    hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
    HPX_TEST_EQ(ptr->errors(), 1);
    HPX_TEST_EQ(ptr->values(), 0);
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

int hpx_main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    if (localities.empty())
    {
        std::cout << "this test requires at least two localities\n";
        return hpx::finalize();
    }

    hpx::id_type const there = localities[0];

    // a result that fails to serialize completes the future with the error
    test_result_serialization_fails<produce_unserializable_action>(there);
    test_result_serialization_fails<produce_unserializable_direct_action>(
        there);
    test_argument_serialization_fails(there);
    test_posted_value_serialization_fails(there);
    test_error_arrives_once(there);
    test_value_with_continuation_serialization_fails(there);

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
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
