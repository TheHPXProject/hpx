//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks that the thread created for an action has the size given to the
// action with HPX_ACTION_HAS_TASK_SIZE, or the size of a function given one
// with hpx::threads::with_task_size or a C++26 annotation and bound to the
// action. HPX_ACTION_HAS_TASK_SIZE overrides the size of such a function. A
// scheduler that counts the sizes it is asked to create threads with sees it.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/functional.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

using hpx::threads::task_size;

namespace {

    std::array<std::atomic<int>, 5> created_with{};

    using base_scheduler =
        hpx::threads::policies::local_priority_queue_scheduler<>;

    struct counting_scheduler : base_scheduler
    {
        using base_scheduler::base_scheduler;

        void create_thread(hpx::threads::thread_init_data& data,
            hpx::threads::thread_id_ref_type* id, hpx::error_code& ec) override
        {
            ++created_with[static_cast<std::size_t>(
                data.schedulehint.task_size())];
            base_scheduler::create_thread(data, id, ec);
        }
    };

    // Runs f and checks how many threads it created with each known size.
    // Threads created by the runtime itself have no size, so they don't count.
    template <typename F>
    void check_sizes(F&& f, int small_, int medium, int large)
    {
        auto const count = [](task_size s) {
            return created_with[static_cast<std::size_t>(s)].load();
        };
        int const small_before = count(task_size::small_);
        int const medium_before = count(task_size::medium);
        int const large_before = count(task_size::large);

        HPX_FORWARD(F, f)();

        HPX_TEST_EQ(count(task_size::small_) - small_before, small_);
        HPX_TEST_EQ(count(task_size::medium) - medium_before, medium);
        HPX_TEST_EQ(count(task_size::large) - large_before, large);
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// a function without a size
int plain()
{
    return 42;
}
HPX_PLAIN_ACTION(plain, plain_action)

// an action given a size
int medium_function()
{
    return 42;
}
HPX_PLAIN_ACTION(medium_function, medium_action)
HPX_ACTION_HAS_TASK_SIZE(medium_action, task_size::medium)

#if !defined(HPX_GCC_VERSION) || defined(HPX_CLANG_VERSION) ||                 \
    HPX_GCC_VERSION >= 130000
// a function given a size with with_task_size, bound to an action
int sized()
{
    return 42;
}

struct sized_action
  : hpx::actions::make_action_t<decltype(hpx::small_task(&sized)),
        hpx::small_task(&sized), sized_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(sized_action, sized_action)
HPX_REGISTER_ACTION(sized_action, sized_action)

// an action given a size, which overrides the one of its function
struct overriding_action
  : hpx::actions::make_action_t<decltype(hpx::small_task(&sized)),
        hpx::small_task(&sized), overriding_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(overriding_action, overriding_action)
HPX_ACTION_HAS_TASK_SIZE(overriding_action, task_size::large)
HPX_REGISTER_ACTION(overriding_action, overriding_action)
#endif

// a direct action doesn't create a thread
HPX_PLAIN_DIRECT_ACTION(medium_function, medium_direct_action)
HPX_ACTION_HAS_TASK_SIZE(medium_direct_action, task_size::medium)

///////////////////////////////////////////////////////////////////////////////
// a component action given a size
struct server : hpx::components::component_base<server>
{
    int get() const
    {
        return 42;
    }

    // The priority and stack size of the thread the action runs on, to check
    // that HPX_ACTION_HAS_PRIORITY and HPX_ACTION_USES_LARGE_STACK apply to
    // component actions as well (#8019).
    int get_priority() const
    {
        return static_cast<int>(
            hpx::threads::get_thread_priority(hpx::threads::get_self_id()));
    }

    std::ptrdiff_t get_stacksize() const
    {
        return hpx::threads::get_stack_size(hpx::threads::get_self_id());
    }

    HPX_DEFINE_COMPONENT_ACTION(server, get, get_action)
    HPX_DEFINE_COMPONENT_ACTION(server, get_priority, get_priority_action)
    HPX_DEFINE_COMPONENT_ACTION(server, get_stacksize, get_stacksize_action)
};

using server_type = hpx::components::component<server>;
HPX_REGISTER_COMPONENT(server_type, server)

// The task size, the priority and the stack size of an action are given
// between its declaration and its registration: the registration uses them
HPX_REGISTER_ACTION_DECLARATION(server::get_action, server_get_action)
HPX_ACTION_HAS_TASK_SIZE(server::get_action, task_size::large)
HPX_REGISTER_ACTION(server::get_action, server_get_action)

HPX_REGISTER_ACTION_DECLARATION(
    server::get_priority_action, server_get_priority_action)
HPX_ACTION_HAS_PRIORITY(
    server::get_priority_action, hpx::threads::thread_priority::high)
HPX_REGISTER_ACTION(server::get_priority_action, server_get_priority_action)

HPX_REGISTER_ACTION_DECLARATION(
    server::get_stacksize_action, server_get_stacksize_action)
HPX_ACTION_USES_LARGE_STACK(server::get_stacksize_action)
HPX_REGISTER_ACTION(server::get_stacksize_action, server_get_stacksize_action)

#if defined(HPX_HAVE_CXX26_REFLECTION)
HPX_COMPONENT_ACTION(server, get_priority, high_priority_action);
HPX_ACTION_HAS_PRIORITY(
    high_priority_action, hpx::threads::thread_priority::high)

HPX_COMPONENT_ACTION(server, get_stacksize, large_stack_action);
HPX_ACTION_USES_LARGE_STACK(large_stack_action)
#endif

///////////////////////////////////////////////////////////////////////////////
// Plain actions that return the priority and the stack size of the thread
// they run on, to call them through a distribution policy
int current_priority()
{
    return static_cast<int>(
        hpx::threads::get_thread_priority(hpx::threads::get_self_id()));
}
HPX_DECLARE_ACTION(current_priority, high_priority_plain_action)
HPX_ACTION_HAS_PRIORITY(
    high_priority_plain_action, hpx::threads::thread_priority::high)
HPX_PLAIN_ACTION(current_priority, high_priority_plain_action)

std::ptrdiff_t current_stacksize()
{
    return hpx::threads::get_stack_size(hpx::threads::get_self_id());
}
HPX_DECLARE_ACTION(current_stacksize, large_stack_plain_action)
HPX_ACTION_USES_LARGE_STACK(large_stack_plain_action)
HPX_PLAIN_ACTION(current_stacksize, large_stack_plain_action)

// The same functions with a huge stack. hpx_main runs on a large stack, so
// these can't run inline there, and a deferred call creates their thread
HPX_DECLARE_ACTION(current_priority, huge_stack_priority_plain_action)
HPX_ACTION_USES_HUGE_STACK(huge_stack_priority_plain_action)
HPX_PLAIN_ACTION(current_priority, huge_stack_priority_plain_action)

HPX_DECLARE_ACTION(current_stacksize, huge_stack_plain_action)
HPX_ACTION_USES_HUGE_STACK(huge_stack_plain_action)
HPX_PLAIN_ACTION(current_stacksize, huge_stack_plain_action)

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_CXX26_REFLECTION)
// a reflection based action given a size
int reflected()
{
    return 42;
}
using reflected_action = hpx::actions::reflect_action<^^reflected>;
HPX_ACTION_HAS_TASK_SIZE(reflected_action, task_size::medium)
#endif

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_CXX26_REFLECTION) &&                                      \
    defined(HPX_HAVE_CXX26_REFLECTION_ANNOTATIONS)
// an annotated function, HPX_PLAIN_ACTION makes a reflect_action
[[= hpx::task_size::small_]] int annotated_small()
{
    return 42;
}
HPX_PLAIN_ACTION(annotated_small, annotated_small_action)

// an annotated function called with hpx::async<^^f>
[[= hpx::task_size::medium]] int annotated_medium()
{
    return 42;
}

// an annotated function bound to an action through its address
[[= hpx::task_size::large]] int annotated_large()
{
    return 42;
}

struct annotated_pointer_action
  : hpx::actions::make_action_t<decltype(&annotated_large), &annotated_large,
        annotated_pointer_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(
    annotated_pointer_action, annotated_pointer_action)
HPX_REGISTER_ACTION(annotated_pointer_action, annotated_pointer_action)

// the annotation is on an earlier declaration, as in a header
[[= hpx::task_size::small_]] int annotated_declared();

int annotated_declared()
{
    return 42;
}

[[= hpx::task_size::nano]] int annotated_noexcept() noexcept
{
    return 42;
}

// HPX_ACTION_HAS_TASK_SIZE overrides the annotation
[[= hpx::task_size::small_]] int annotated_overridden()
{
    return 42;
}
HPX_PLAIN_ACTION(annotated_overridden, annotated_overridden_action)
HPX_ACTION_HAS_TASK_SIZE(annotated_overridden_action, task_size::large)

// small_task overrides the annotation
[[= hpx::task_size::large]] int annotated_wrapped()
{
    return 42;
}

struct annotated_wrapped_action
  : hpx::actions::make_action_t<decltype(hpx::small_task(&annotated_wrapped)),
        hpx::small_task(&annotated_wrapped), annotated_wrapped_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(
    annotated_wrapped_action, annotated_wrapped_action)
HPX_REGISTER_ACTION(annotated_wrapped_action, annotated_wrapped_action)

// an unknown size counts as no annotation
[[= hpx::task_size::unknown]] int annotated_unknown()
{
    return 42;
}

[[= hpx::task_size::unknown, = hpx::task_size::small_]] int
annotated_unknown_and_small()
{
    return 42;
}

// An unannotated explicit specialization isn't checked, as compilers differ:
// Clang gives it the annotation of the template and GCC 16 doesn't. One with
// the same annotation as the template works on both, so it is checked.
template <typename T>
[[= hpx::task_size::medium]] int annotated_template()
{
    return 42;
}

template <>
[[= hpx::task_size::medium]] int annotated_template<double>()
{
    return 42;
}

// an annotated member function, HPX_DEFINE_COMPONENT_ACTION makes a
// reflect_component_action
struct annotated_server : hpx::components::component_base<annotated_server>
{
    [[= hpx::task_size::medium]] int get() const
    {
        return 42;
    }

    [[= hpx::task_size::large]] int get_large() const
    {
        return 42;
    }

    [[= hpx::task_size::small_]] int get_overridden() const
    {
        return 42;
    }

    HPX_DEFINE_COMPONENT_ACTION(annotated_server, get, get_action)
};

// HPX_COMPONENT_ACTION makes a reflect_component_action as well
HPX_COMPONENT_ACTION(annotated_server, get_large, annotated_get_large_action);

// HPX_ACTION_HAS_TASK_SIZE overrides the annotation
HPX_COMPONENT_ACTION(
    annotated_server, get_overridden, annotated_get_overridden_action);
HPX_ACTION_HAS_TASK_SIZE(annotated_get_overridden_action, task_size::large)

using annotated_server_type = hpx::components::component<annotated_server>;
HPX_REGISTER_COMPONENT(annotated_server_type, annotated_server)

HPX_REGISTER_ACTION_DECLARATION(
    annotated_server::get_action, annotated_server_get_action)
HPX_REGISTER_ACTION(annotated_server::get_action, annotated_server_get_action)

// annotated member functions bound to actions through member function
// pointers, as make_action_t and hpx::async<&C::f> do
struct member_base
{
    [[= hpx::task_size::medium]] int get_inherited() const
    {
        return 42;
    }
};

struct member_server
  : hpx::components::component_base<member_server>
  , member_base
{
    // Comparing a pointer to a virtual member is not a constant expression,
    // so the lookup of every member declared below passes this one first.
    [[= hpx::task_size::medium]] virtual int get_virtual() const
    {
        return 42;
    }

    // A pointer to a consteval member can't be reflected as a constant, so
    // the lookup must not try. GCC 16 accepts it either way, this is for the
    // Clang CI job.
    consteval int get_consteval() const
    {
        return 42;
    }

    [[= hpx::task_size::small_]] int get_small() const
    {
        return 42;
    }

    // the same type as get_small, but another size
    [[= hpx::task_size::large]] int get_large() const
    {
        return 42;
    }

    int get_plain() const
    {
        return 42;
    }

    [[= hpx::task_size::small_]] int get_overload(int) const
    {
        return 42;
    }

    [[= hpx::task_size::large]] int get_overload(double) const
    {
        return 42;
    }

    [[= hpx::task_size::small_]] int get_overridden() const
    {
        return 42;
    }

    // the other three kinds of member function pointer actions
    [[= hpx::task_size::small_]] int get_mutable()
    {
        return 42;
    }

    [[= hpx::task_size::medium]] int get_noexcept() noexcept
    {
        return 42;
    }

    [[= hpx::task_size::large]] int get_const_noexcept() const noexcept
    {
        return 42;
    }
};

using member_server_type = hpx::components::component<member_server>;
HPX_REGISTER_COMPONENT(member_server_type, member_server)

using member_overload_int = int (member_server::*)(int) const;
using member_overload_double = int (member_server::*)(double) const;

struct member_small_action
  : hpx::actions::make_action_t<decltype(&member_server::get_small),
        &member_server::get_small, member_small_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(member_small_action, member_small_action)
HPX_REGISTER_ACTION(member_small_action, member_small_action)

struct member_plain_action
  : hpx::actions::make_action_t<decltype(&member_server::get_plain),
        &member_server::get_plain, member_plain_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(member_plain_action, member_plain_action)
HPX_REGISTER_ACTION(member_plain_action, member_plain_action)

struct member_overload_int_action
  : hpx::actions::make_action_t<member_overload_int,
        static_cast<member_overload_int>(&member_server::get_overload),
        member_overload_int_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(
    member_overload_int_action, member_overload_int_action)
HPX_REGISTER_ACTION(member_overload_int_action, member_overload_int_action)

struct member_overload_double_action
  : hpx::actions::make_action_t<member_overload_double,
        static_cast<member_overload_double>(&member_server::get_overload),
        member_overload_double_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(
    member_overload_double_action, member_overload_double_action)
HPX_REGISTER_ACTION(
    member_overload_double_action, member_overload_double_action)

// HPX_ACTION_HAS_TASK_SIZE overrides the annotation
struct member_overridden_action
  : hpx::actions::make_action_t<decltype(&member_server::get_overridden),
        &member_server::get_overridden, member_overridden_action>
{
};
HPX_REGISTER_ACTION_DECLARATION(
    member_overridden_action, member_overridden_action)
HPX_ACTION_HAS_TASK_SIZE(member_overridden_action, task_size::large)
HPX_REGISTER_ACTION(member_overridden_action, member_overridden_action)
#endif

///////////////////////////////////////////////////////////////////////////////
void test_plain_actions()
{
    hpx::id_type const here = hpx::find_here();

    check_sizes([&] { HPX_TEST_EQ(hpx::async<plain_action>(here).get(), 42); },
        0, 0, 0);
    check_sizes([&] { HPX_TEST_EQ(hpx::async<medium_action>(here).get(), 42); },
        0, 1, 0);
#if !defined(HPX_GCC_VERSION) || defined(HPX_CLANG_VERSION) ||                 \
    HPX_GCC_VERSION >= 130000
    check_sizes(
        [&] { HPX_TEST_EQ(hpx::async<overriding_action>(here).get(), 42); }, 0,
        0, 1);
    check_sizes([&] { HPX_TEST_EQ(hpx::async<sized_action>(here).get(), 42); },
        1, 0, 0);
#endif
    check_sizes(
        [&] { HPX_TEST_EQ(hpx::async<medium_direct_action>(here).get(), 42); },
        0, 0, 0);

    // hpx::post creates the thread the same way
    check_sizes([&] { hpx::post<medium_action>(here); }, 0, 1, 0);

    static_assert(
        hpx::traits::action_task_size_v<plain_action> == task_size::unknown);
    static_assert(
        hpx::traits::action_task_size_v<medium_action> == task_size::medium);
#if !defined(HPX_GCC_VERSION) || defined(HPX_CLANG_VERSION) ||                 \
    HPX_GCC_VERSION >= 130000
    static_assert(
        hpx::traits::action_task_size_v<overriding_action> == task_size::large);
    static_assert(
        hpx::traits::action_task_size_v<sized_action> == task_size::small_);
#endif
}

void test_component_actions()
{
    hpx::id_type const id = hpx::new_<server>(hpx::find_here()).get();

    check_sizes(
        [&] { HPX_TEST_EQ(hpx::async<server::get_action>(id).get(), 42); }, 0,
        0, 1);

    // hpx::async takes the priority and stack size from the action, both with
    // an action object and with the action as template argument
    int const high = static_cast<int>(hpx::threads::thread_priority::high);
    std::ptrdiff_t const large =
        hpx::threads::get_stack_size(hpx::threads::thread_stacksize::large);

    HPX_TEST_EQ(hpx::async(server::get_priority_action(), id).get(), high);
    HPX_TEST_EQ(hpx::async(server::get_stacksize_action(), id).get(), large);
    HPX_TEST_EQ(hpx::async<server::get_priority_action>(id).get(), high);
    HPX_TEST_EQ(hpx::async<server::get_stacksize_action>(id).get(), large);

    hpx::components::client<server> const c(id);
    HPX_TEST_EQ(hpx::async<server::get_priority_action>(c).get(), high);
    HPX_TEST_EQ(hpx::async<server::get_stacksize_action>(c).get(), large);

    // hpx::async_cb takes them from the action too. The callback is generic
    // because its arguments depend on the networking support
    auto const cb = [](auto&&...) {};
    HPX_TEST_EQ(
        hpx::async_cb(server::get_priority_action(), id, cb).get(), high);
    HPX_TEST_EQ(
        hpx::async_cb(server::get_stacksize_action(), id, cb).get(), large);
    HPX_TEST_EQ(hpx::async_cb<server::get_priority_action>(id, cb).get(), high);
    HPX_TEST_EQ(
        hpx::async_cb<server::get_stacksize_action>(id, cb).get(), large);
    HPX_TEST_EQ(hpx::async_cb<server::get_priority_action>(c, cb).get(), high);
    HPX_TEST_EQ(
        hpx::async_cb<server::get_stacksize_action>(c, cb).get(), large);
#if defined(HPX_HAVE_CXX26_REFLECTION)
    HPX_TEST_EQ(hpx::async(high_priority_action(), id).get(), high);
    HPX_TEST_EQ(hpx::async(large_stack_action(), id).get(), large);
    HPX_TEST_EQ(hpx::async<high_priority_action>(id).get(), high);
    HPX_TEST_EQ(hpx::async<large_stack_action>(id).get(), large);
#endif
}

void test_distribution_policy_actions()
{
    // hpx::async takes the priority and stack size from the action with a
    // distribution policy as well, in both forms
    int const high = static_cast<int>(hpx::threads::thread_priority::high);
    std::ptrdiff_t const large =
        hpx::threads::get_stack_size(hpx::threads::thread_stacksize::large);

    HPX_TEST_EQ(
        hpx::async<high_priority_plain_action>(hpx::default_layout).get(),
        high);
    HPX_TEST_EQ(
        hpx::async<large_stack_plain_action>(hpx::default_layout).get(), large);
    HPX_TEST_EQ(
        hpx::async(high_priority_plain_action(), hpx::default_layout).get(),
        high);
    HPX_TEST_EQ(
        hpx::async(large_stack_plain_action(), hpx::default_layout).get(),
        large);

    // and so does hpx::async_cb
    auto const cb = [](auto&&...) {};
    HPX_TEST_EQ(
        hpx::async_cb<high_priority_plain_action>(hpx::default_layout, cb)
            .get(),
        high);
    HPX_TEST_EQ(
        hpx::async_cb<large_stack_plain_action>(hpx::default_layout, cb).get(),
        large);
    HPX_TEST_EQ(
        hpx::async_cb(high_priority_plain_action(), hpx::default_layout, cb)
            .get(),
        high);
    HPX_TEST_EQ(
        hpx::async_cb(large_stack_plain_action(), hpx::default_layout, cb)
            .get(),
        large);

    // a deferred policy keeps its priority and stack size too; the thread is
    // created on get()
    std::ptrdiff_t const huge =
        hpx::threads::get_stack_size(hpx::threads::thread_stacksize::huge);
    HPX_TEST_LT(hpx::this_thread::get_stack_size(), huge);

    hpx::launch::deferred_policy const deferred(
        hpx::threads::thread_priority::high,
        hpx::threads::thread_stacksize::huge);
    HPX_TEST_EQ(hpx::async<huge_stack_priority_plain_action>(
                    deferred, hpx::default_layout)
                    .get(),
        high);
    HPX_TEST_EQ(
        hpx::async<huge_stack_plain_action>(deferred, hpx::default_layout)
            .get(),
        huge);
}

void test_reflected_actions()
{
#if defined(HPX_HAVE_CXX26_REFLECTION)
    hpx::id_type const here = hpx::find_here();

    check_sizes(
        [&] { HPX_TEST_EQ(hpx::async<reflected_action>(here).get(), 42); }, 0,
        1, 0);
#endif
}

void test_annotated_actions()
{
#if defined(HPX_HAVE_CXX26_REFLECTION) &&                                      \
    defined(HPX_HAVE_CXX26_REFLECTION_ANNOTATIONS)
    using hpx::actions::make_action_t;
    using hpx::actions::reflect_action;
    using hpx::traits::action_task_size_v;

    hpx::id_type const here = hpx::find_here();

    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<annotated_small_action>(here).get(), 42);
        },
        1, 0, 0);
    check_sizes([&] { hpx::post<annotated_small_action>(here); }, 1, 0, 0);
    check_sizes(
        [&] { HPX_TEST_EQ(hpx::async<^^annotated_medium>(here).get(), 42); }, 0,
        1, 0);
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<annotated_pointer_action>(here).get(), 42);
        },
        0, 0, 1);
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<annotated_overridden_action>(here).get(), 42);
        },
        0, 0, 1);
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<annotated_wrapped_action>(here).get(), 42);
        },
        1, 0, 0);

    hpx::id_type const id = hpx::new_<annotated_server>(here).get();
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<annotated_server::get_action>(id).get(), 42);
        },
        0, 1, 0);
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<annotated_get_large_action>(id).get(), 42);
        },
        0, 0, 1);
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<annotated_get_overridden_action>(id).get(), 42);
        },
        0, 0, 1);

    static_assert(action_task_size_v<reflect_action<^^annotated_medium>> ==
        task_size::medium);
    static_assert(
        action_task_size_v<make_action_t<decltype(&annotated_noexcept),
            &annotated_noexcept>> == task_size::nano);
    static_assert(action_task_size_v<reflect_action<^^annotated_declared>> ==
        task_size::small_);
    static_assert(
        action_task_size_v<make_action_t<decltype(&annotated_declared),
            &annotated_declared>> == task_size::small_);

    // functions without a (known) size
    static_assert(
        action_task_size_v<reflect_action<^^plain>> == task_size::unknown);
    static_assert(action_task_size_v<make_action_t<decltype(&plain), &plain>> ==
        task_size::unknown);
    static_assert(action_task_size_v<reflect_action<^^annotated_unknown>> ==
        task_size::unknown);
    static_assert(
        action_task_size_v<reflect_action<^^annotated_unknown_and_small>> ==
        task_size::small_);

    static_assert(
        action_task_size_v<make_action_t<decltype(&annotated_template<int>),
            &annotated_template<int>>> == task_size::medium);
    static_assert(
        action_task_size_v<make_action_t<decltype(&annotated_template<double>),
            &annotated_template<double>>> == task_size::medium);

    // an action bound to a member function pointer reads the annotation of the
    // member function
    static_assert(
        action_task_size_v<make_action_t<decltype(&annotated_server::get),
            &annotated_server::get>> == task_size::medium);

    hpx::id_type const member_id = hpx::new_<member_server>(here).get();
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<member_small_action>(member_id).get(), 42);
        },
        1, 0, 0);
#if defined(HPX_HAVE_AUTOMATIC_SERIALIZATION_REGISTRATION) ||                  \
    !defined(HPX_HAVE_NETWORKING)
    // hpx::async<&C::f> makes the same action as make_action_t
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<&member_server::get_large>(member_id).get(), 42);
        },
        0, 0, 1);
#endif
    check_sizes(
        [&] {
            HPX_TEST_EQ(hpx::async<member_plain_action>(member_id).get(), 42);
        },
        0, 0, 0);
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<member_overload_int_action>(member_id, 1).get(), 42);
        },
        1, 0, 0);
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<member_overload_double_action>(member_id, 1.0).get(),
                42);
        },
        0, 0, 1);
    check_sizes(
        [&] {
            HPX_TEST_EQ(
                hpx::async<member_overridden_action>(member_id).get(), 42);
        },
        0, 0, 1);

    static_assert(
        action_task_size_v<make_action_t<decltype(&member_server::get_virtual),
            &member_server::get_virtual>> == task_size::medium);

    // get_small is declared after the consteval member get_consteval
    static_assert(
        action_task_size_v<make_action_t<decltype(&member_server::get_small),
            &member_server::get_small>> == task_size::small_);

    static_assert(
        action_task_size_v<make_action_t<decltype(&member_server::get_mutable),
            &member_server::get_mutable>> == task_size::small_);
    static_assert(
        action_task_size_v<make_action_t<decltype(&member_server::get_noexcept),
            &member_server::get_noexcept>> == task_size::medium);
    static_assert(
        action_task_size_v<
            make_action_t<decltype(&member_server::get_const_noexcept),
                &member_server::get_const_noexcept>> == task_size::large);

    // the member is looked up in the class that declares it
    static_assert(std::is_same_v<decltype(&member_server::get_inherited),
        int (member_base::*)() const>);
    static_assert(action_task_size_v<
                      make_action_t<decltype(&member_server::get_inherited),
                          &member_server::get_inherited>> == task_size::medium);
#endif
}

int hpx_main(int, char*[])
{
    test_plain_actions();
    test_component_actions();
    test_distribution_policy_actions();
    test_reflected_actions();
    test_annotated_actions();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.rp_callback = [](auto& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            [](hpx::threads::thread_pool_init_parameters thread_pool_init,
                hpx::threads::policies::thread_queue_init_parameters
                    thread_queue_init)
                -> std::unique_ptr<hpx::threads::thread_pool_base> {
                counting_scheduler::init_parameter_type init(
                    thread_pool_init.num_threads_,
                    thread_pool_init.affinity_data_, std::size_t(-1),
                    thread_queue_init);
                auto scheduler = std::make_unique<counting_scheduler>(init);

                return std::make_unique<hpx::threads::detail::
                        scheduled_thread_pool<counting_scheduler>>(
                    std::move(scheduler), thread_pool_init);
            });
    };

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#endif
