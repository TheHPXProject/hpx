//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A wrapper of a function (see hpx::traits::wrapped_function_traits) has the
// annotation and the address of the function it wraps.

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_support.hpp>

#include <cstddef>
#include <cstring>
#include <memory>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
// a wrapper declared with a specialization
template <typename F>
struct wrapper
{
    F f;

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        return f(std::forward<Ts>(ts)...);
    }
};

template <typename F>
struct hpx::traits::wrapped_function_traits<wrapper<F>>
{
    using type = F;

    static constexpr F const& unwrap(wrapper<F> const& w) noexcept
    {
        return w.f;
    }
};

// a wrapper declared with its members
template <typename F>
class member_wrapper
{
public:
    using wrapped_function_type = F;

    explicit member_wrapper(F f)
      : f_(std::move(f))
    {
    }

    F const& wrapped_function() const noexcept
    {
        return f_;
    }

    template <typename... Ts>
    decltype(auto) operator()(Ts&&... ts) const
    {
        return f_(std::forward<Ts>(ts)...);
    }

private:
    F f_;
};

// a function with an annotation
struct annotated
{
    void operator()() const {}
};

template <>
struct hpx::traits::get_function_annotation<annotated>
{
    static constexpr char const* call(annotated const&) noexcept
    {
        return "annotated";
    }
};

void free_function() {}

///////////////////////////////////////////////////////////////////////////////
void test_annotation()
{
    wrapper<annotated> const w{};
    member_wrapper<annotated> const m{annotated{}};
    wrapper<member_wrapper<annotated>> const wm{m};

    char const* name =
        hpx::traits::get_function_annotation<wrapper<annotated>>::call(w);
    HPX_TEST(name != nullptr && std::strcmp(name, "annotated") == 0);

    name =
        hpx::traits::get_function_annotation<member_wrapper<annotated>>::call(
            m);
    HPX_TEST(name != nullptr && std::strcmp(name, "annotated") == 0);

    name = hpx::traits::get_function_annotation<
        wrapper<member_wrapper<annotated>>>::call(wm);
    HPX_TEST(name != nullptr && std::strcmp(name, "annotated") == 0);

    // the annotation handle is the one of the wrapped function
    [[maybe_unused]] auto const handle =
        hpx::traits::get_function_annotation_tracing<wrapper<annotated>>::call(
            w);
}

void test_address()
{
    // a wrapped object: the address of the wrapped object, not the wrapper's
    member_wrapper<annotated> const m{annotated{}};
    HPX_TEST_EQ(
        hpx::traits::get_function_address<member_wrapper<annotated>>::call(m),
        reinterpret_cast<std::size_t>(std::addressof(m.wrapped_function())));

    // a wrapped function pointer: the address of the function
    wrapper<void (*)()> const w{&free_function};
    HPX_TEST_EQ(hpx::traits::get_function_address<wrapper<void (*)()>>::call(w),
        reinterpret_cast<std::size_t>(&free_function));
}

int main()
{
    test_annotation();
    test_address();
    return hpx::util::report_errors();
}
