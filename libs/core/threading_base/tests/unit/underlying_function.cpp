//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The wrappers that give a function a task size, a stack size or a name do what
// the function they wrap does (see hpx::traits::underlying_function): the
// traits that know an operation, a comparison or an identity see it through any
// of them, at any depth. What is given to a wrapper still wins over what the
// function inside has.

#include <hpx/functional.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <chrono>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>

namespace traits = hpx::traits;
using hpx::threads::task_size;
using hpx::threads::thread_stacksize;
using traits::binary_operation;
using traits::comparison_kind;
using traits::comparison_order;

namespace {

    // a wrapper of another library
    template <typename F>
    struct declared
    {
        using wrapped_function_type = F;

        F f;

        constexpr F const& wrapped_function() const noexcept
        {
            return f;
        }

        // (annotated_function can be called as non-const only)
        template <typename... Ts>
        constexpr decltype(auto) operator()(Ts&&... ts)
        {
            return f(std::forward<Ts>(ts)...);
        }

        template <typename... Ts>
        constexpr decltype(auto) operator()(Ts&&... ts) const
        {
            return f(std::forward<Ts>(ts)...);
        }
    };

    // every wrapper, as a function object that wraps another one
    struct sized
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::large_task(f);
        }
    };

    struct timed
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::timed_task(f, std::chrono::nanoseconds(5));
        }
    };

    struct stack_sized
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::large_stack(f);
        }
    };

    struct size_of
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::threads::detail::with_task_size(f, task_size::medium);
        }
    };

    // (the function itself without thread descriptions)
    struct annotated
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::annotated_function(f, "annotated");
        }
    };

    struct marked
    {
        template <typename F>
        auto operator()(F f) const
        {
            return hpx::simd_safe(f);
        }
    };

    struct other_library
    {
        template <typename F>
        auto operator()(F f) const
        {
            return declared<F>{f};
        }
    };

    template <typename F>
    task_size size_for_ints(F const& f)
    {
        return traits::get_task_size_for<F, int, int>::call(f);
    }

    template <typename F>
    hpx::chrono::picoseconds time_of(F const& f)
    {
        return traits::get_task_timing<F>::call(f).time;
    }

    template <typename F>
    thread_stacksize stacksize_of(F const& f)
    {
        return traits::get_stack_size<F>::call(f);
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// wrap gives the wrapped function object
template <typename Wrap>
void test_operation(Wrap const& wrap)
{
    using plus = decltype(wrap(std::plus<>{}));
    static_assert(
        traits::binary_operation_of_v<plus, int> == binary_operation::plus);
    static_assert(traits::binary_operation_of_v<plus const&, int> ==
        binary_operation::plus);

    // a typed operation counts for its own type only
    using minus = decltype(wrap(std::minus<int>{}));
    static_assert(
        traits::binary_operation_of_v<minus, int> == binary_operation::minus);
    static_assert(
        traits::binary_operation_of_v<minus, long> == binary_operation::none);

    using less = decltype(wrap(std::less<>{}));
    static_assert(
        traits::comparator_order_v<less, int> == comparison_order::ascending);
    static_assert(traits::comparison_of_v<less, int> == comparison_kind::less);
    static_assert(
        traits::comparison_of_v<decltype(wrap(std::less_equal<>{})), int> ==
        comparison_kind::less_equal);

    using equal_to = decltype(wrap(std::equal_to<>{}));
    static_assert(traits::is_equality_predicate_v<equal_to, int>);
    static_assert(!traits::is_equality_predicate_v<less, int>);

    static_assert(
        traits::is_identity_projection_v<decltype(wrap(hpx::identity{}))>);
    static_assert(
        traits::is_identity_projection_v<decltype(wrap(std::identity{}))>);

    // a function nothing is known about stays unknown
    auto const lambda = [](int a, int b) { return a + b; };
    using unknown = decltype(wrap(lambda));
    static_assert(
        traits::binary_operation_of_v<unknown, int> == binary_operation::none);
    static_assert(
        traits::comparison_of_v<unknown, int> == comparison_kind::none);
    static_assert(!traits::is_identity_projection_v<unknown>);

    HPX_TEST_EQ(wrap(std::plus<>{})(40, 2), 42);
}

template <typename Outer>
void test_nested(Outer const& outer)
{
    auto const nest = [&](auto const& inner) {
        test_operation([&](auto f) { return outer(inner(f)); });
    };

    test_operation(outer);
    nest(sized{});
    nest(timed{});
    nest(stack_sized{});
    nest(size_of{});
    nest(annotated{});
    nest(marked{});
    nest(other_library{});
}

///////////////////////////////////////////////////////////////////////////////
// simd_safe and the annotations don't hide each other, in any order
template <typename F, typename G>
void test_same_annotations(F const& f, G const& g)
{
    HPX_TEST(
        traits::get_task_size<F>::call(f) == traits::get_task_size<G>::call(g));

    // a marked function without a size is a nano task, for the marked one f
    HPX_TEST(size_for_ints(f) ==
        (size_for_ints(g) != task_size::unknown ? size_for_ints(g) :
                                                  task_size::nano));
    HPX_TEST(time_of(f) == time_of(g));
    HPX_TEST(stacksize_of(f) == stacksize_of(g));
    auto const timing_f = traits::get_task_timing<F>::call(f);
    auto const timing_g = traits::get_task_timing<G>::call(g);
    HPX_TEST_EQ(timing_f.bytes, timing_g.bytes);
    HPX_TEST_EQ(timing_f.factor, timing_g.factor);
    HPX_TEST_EQ(timing_f.footprint, timing_g.footprint);
    HPX_TEST(timing_f.operations == timing_g.operations);
    HPX_TEST(timing_f.core_cost == timing_g.core_cost);
    static_assert(traits::is_memory_bound_builtin_operation<F>::value ==
        traits::is_memory_bound_builtin_operation<G>::value);

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    // both have the name given, or none
    char const* const name = traits::get_function_annotation<F>::call(f);
    char const* const expected = traits::get_function_annotation<G>::call(g);
    HPX_TEST_EQ(name == nullptr, expected == nullptr);
    if (name != nullptr && expected != nullptr)
    {
        HPX_TEST_EQ(std::string(name), std::string(expected));
    }
#endif
}

// Known says whether f is safe without the mark
template <bool Known, typename Outer, typename Inner, typename F>
void test_mark(Outer const& outer, Inner const& inner, F const& f)
{
    auto const expected = outer(inner(f));
    static_assert(Known == traits::is_simd_safe_v<decltype(expected), int>);

    auto const test = [&](auto const& g) {
        static_assert(traits::is_simd_safe_v<decltype(g), int>);
        test_same_annotations(g, expected);
    };
    test(hpx::simd_safe(outer(inner(f))));
    test(outer(hpx::simd_safe(inner(f))));
    test(outer(inner(hpx::simd_safe(f))));
}

template <typename Outer>
void test_marks(Outer const& outer)
{
    auto const test = [&](auto const& inner) {
        test_mark<true>(outer, inner, std::plus<>{});
        test_mark<false>(outer, inner, [](auto a, auto b) { return a + b; });

        // what the function inside has, a size in bytes included
        test_mark<true>(outer, inner,
            hpx::threads::detail::with_task_size(std::plus<>{},
                hpx::threads::task_size_and_time{task_size::nano,
                    hpx::chrono::picoseconds(4000), 64, 1.5f, 128}));
    };
    test(sized{});
    test(timed{});
    test(stack_sized{});
    test(size_of{});
    test(annotated{});
    test(other_library{});
}

///////////////////////////////////////////////////////////////////////////////
void test_underlying_function()
{
    auto const f = hpx::nano_task(std::plus<>{});
    static_assert(std::is_same_v<
        traits::underlying_function_t<std::remove_const_t<decltype(f)>>,
        std::plus<>>);
    HPX_TEST_EQ(&traits::get_underlying_function(f), &f.f);

    // the wrappers that give a size don't pass on the one of the function
    static_assert(!traits::wrapping_function<std::remove_const_t<decltype(f)>>);

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    // a reference wrapper is unwrapped by annotated_function
    std::plus<> plus;
    auto const a = hpx::annotated_function(std::ref(plus), "plus");
    static_assert(std::is_same_v<
        traits::underlying_function_t<std::remove_const_t<decltype(a)>>,
        std::plus<>>);
    HPX_TEST_EQ(&traits::get_underlying_function(a), &plus);
#endif
}

///////////////////////////////////////////////////////////////////////////////
// what is given to a wrapper wins over what the function inside has
void test_sizes()
{
    using namespace std::chrono_literals;
    using hpx::chrono::picoseconds;

    std::plus<> const plus;
    HPX_TEST(size_for_ints(plus) == task_size::nano);

    // the size given, not the one of the operation
    auto const large = hpx::large_task(plus);
    HPX_TEST(size_for_ints(large) == task_size::large);
    HPX_TEST(size_for_ints(hpx::small_task(large)) == task_size::small_);
    HPX_TEST(!traits::is_memory_bound_builtin_operation<
        std::remove_const_t<decltype(large)>>::value);

    // a size given to a timed function replaces its time
    auto const slow = hpx::timed_task(plus, 5ns);
    HPX_TEST(time_of(slow) == picoseconds(5000));
    HPX_TEST(time_of(hpx::nano_task(slow)) == picoseconds(0));

    // the other wrappers keep the size of the operation, and that it costs
    // about the bytes of its operands
    auto const test_keeps = [&](auto const& wrap) {
        using wrapped = decltype(wrap(plus));
        HPX_TEST(size_for_ints(wrap(plus)) == task_size::nano);
        static_assert(traits::get_task_size_for<wrapped, int, int>::value ==
            task_size::nano);
        static_assert(traits::get_task_size_for<wrapped, std::string,
                          std::string>::value == task_size::unknown);
        static_assert(traits::get_task_size_v<wrapped> == task_size::unknown);
        static_assert(
            traits::is_memory_bound_builtin_operation<wrapped>::value);
        static_assert(traits::is_transparent_builtin_operation<wrapped>::value);

        // and a size or time given to the function inside
        HPX_TEST(size_for_ints(wrap(large)) == task_size::large);
        HPX_TEST(time_of(wrap(slow)) == picoseconds(5000));
        static_assert(!traits::is_memory_bound_builtin_operation<decltype(wrap(
                large))>::value);
    };
    test_keeps(stack_sized{});
    test_keeps(annotated{});
    test_keeps(marked{});
    test_keeps(other_library{});
    test_keeps([](auto f) { return hpx::large_stack(annotated{}(f)); });
    test_keeps([](auto f) { return annotated{}(hpx::large_stack(f)); });
}

void test_stack_sizes()
{
    auto const large = hpx::large_stack(std::plus<>{});

    // every other wrapper keeps the stack size of the function inside
    HPX_TEST(stacksize_of(sized{}(large)) == thread_stacksize::large);
    HPX_TEST(stacksize_of(timed{}(large)) == thread_stacksize::large);
    HPX_TEST(stacksize_of(size_of{}(large)) == thread_stacksize::large);
    HPX_TEST(stacksize_of(annotated{}(large)) == thread_stacksize::large);
    HPX_TEST(stacksize_of(marked{}(large)) == thread_stacksize::large);
    HPX_TEST(stacksize_of(other_library{}(large)) == thread_stacksize::large);

    // the outer of two wins
    HPX_TEST(stacksize_of(hpx::small_stack(other_library{}(large))) ==
        thread_stacksize::small_);
}

int main()
{
    test_nested(sized{});
    test_nested(timed{});
    test_nested(stack_sized{});
    test_nested(size_of{});
    test_nested(annotated{});
    test_nested(marked{});
    test_nested(other_library{});

    test_marks(sized{});
    test_marks(timed{});
    test_marks(stack_sized{});
    test_marks(size_of{});
    test_marks(annotated{});
    test_marks(other_library{});

    test_underlying_function();
    test_sizes();
    test_stack_sizes();

    return hpx::util::report_errors();
}
