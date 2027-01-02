//  Copyright (c) 2011-2012 Thomas Heller
//  Copyright (c) 2013-2016 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/functional/traits/get_function_address.hpp>
#include <hpx/functional/traits/get_function_annotation.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/tracing.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename F>
        class one_shot_wrapper    //-V690
        {
        public:
            // default constructor is needed for serialization
            constexpr one_shot_wrapper() noexcept = default;

            template <typename F_,
                typename = std::enable_if_t<std::is_constructible_v<F, F_>>>
            constexpr explicit one_shot_wrapper(F_&& f)
              : _f(HPX_FORWARD(F_, f))
            {
            }

            constexpr one_shot_wrapper(one_shot_wrapper&& other) noexcept
              : _f(HPX_MOVE(other._f))
#if defined(HPX_DEBUG)
              , _called(other._called)
#endif
            {
#if defined(HPX_DEBUG)
                other._called = true;
#endif
            }

            one_shot_wrapper& operator=(one_shot_wrapper&& other) noexcept
            {
                _f = HPX_MOVE(other._f);
#if defined(HPX_DEBUG)
                _called = other._called;
                other._called = true;
#endif
                return *this;
            }

            one_shot_wrapper(one_shot_wrapper const& other) = delete;
            one_shot_wrapper& operator=(one_shot_wrapper const&) = delete;

            ~one_shot_wrapper() = default;

            void check_call() noexcept
            {
#if defined(HPX_DEBUG)
                HPX_ASSERT(!_called);
                _called = true;
#endif
            }

            template <typename... Ts>
            constexpr HPX_HOST_DEVICE util::invoke_result_t<F, Ts...>
            operator()(Ts&&... vs)
            {
                check_call();

                return HPX_INVOKE(HPX_MOVE(_f), HPX_FORWARD(Ts, vs)...);
            }

            template <typename Archive>
            void serialize(Archive& ar, unsigned int const /*version*/)
            {
                // clang-format off
                ar & _f;
                // clang-format on
            }

            [[nodiscard]] constexpr std::size_t get_function_address()
                const noexcept
            {
                return traits::get_function_address<F>::call(_f);
            }

            [[nodiscard]] constexpr char const* get_function_annotation()
                const noexcept
            {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
                return traits::get_function_annotation<F>::call(_f);
#else
                return nullptr;
#endif
            }

            [[nodiscard]] hpx::tracing::annotation_handle
            get_function_annotation_tracing() const
            {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
                return traits::get_function_annotation_tracing<F>::call(_f);
#else
                static auto sh =
                    hpx::tracing::create_annotation_handle("one_shot_wrapper");
                return sh;
#endif
            }

            template <threads::task_size Size = threads::task_size::unknown>
            [[nodiscard]] constexpr threads::task_size get_task_size()
                const noexcept
            {
                return traits::get_task_size<F, Size>::call(_f);
            }

            [[nodiscard]] constexpr threads::task_size_and_time
            get_task_timing() const noexcept
            {
                return traits::get_task_timing<F>::call(_f);
            }

            template <threads::thread_stacksize Default =
                          threads::thread_stacksize::unknown>
            [[nodiscard]] constexpr threads::thread_stacksize get_stack_size()
                const noexcept
            {
                return traits::get_stack_size<F, Default>::call(_f);
            }

        public:    // exposition-only
            F _f;
#if defined(HPX_DEBUG)
            bool _called = false;
#endif
        };
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename F>
    constexpr detail::one_shot_wrapper<std::decay_t<F>> one_shot(F&& f)
    {
        using result_type = detail::one_shot_wrapper<std::decay_t<F>>;
        return result_type(HPX_FORWARD(F, f));
    }
}    // namespace hpx::util

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
namespace hpx::traits {

    ///////////////////////////////////////////////////////////////////////////
    template <typename F>
    struct get_function_address<util::detail::one_shot_wrapper<F>>
    {
        [[nodiscard]] static constexpr std::size_t call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            return f.get_function_address();
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename F>
    struct get_function_annotation<util::detail::one_shot_wrapper<F>>
    {
        [[nodiscard]] static constexpr char const* call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            return f.get_function_annotation();
        }
    };

    template <typename F>
    struct get_function_annotation_tracing<util::detail::one_shot_wrapper<F>>
    {
        [[nodiscard]] static hpx::tracing::annotation_handle call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            return f.get_function_annotation_tracing();
        }
    };
}    // namespace hpx::traits
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::traits {

    // the wrapper runs as long as the function it calls
    template <threads::task_size Size, typename F>
    struct get_task_size<util::detail::one_shot_wrapper<F>, Size>
      : get_task_size<F, Size>
    {
        [[nodiscard]] static constexpr threads::task_size call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            return f.template get_task_size<Size>();
        }
    };

    // the timing of the function it calls, the size may have been given for the
    // wrapper
    template <typename F>
    struct get_task_timing<util::detail::one_shot_wrapper<F>>
    {
        [[nodiscard]] static constexpr threads::task_size_and_time call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            threads::task_size_and_time timing = f.get_task_timing();
            timing.size =
                get_task_size<util::detail::one_shot_wrapper<F>>::call(f);
            return timing;
        }
    };

    // the stack size is the one of the function it calls
    template <threads::thread_stacksize Default, typename F>
    struct get_stack_size<util::detail::one_shot_wrapper<F>, Default>
      : get_stack_size<F, Default>
    {
        [[nodiscard]] static constexpr threads::thread_stacksize call(
            util::detail::one_shot_wrapper<F> const& f) noexcept
        {
            return f.template get_stack_size<Default>();
        }
    };
}    // namespace hpx::traits

///////////////////////////////////////////////////////////////////////////////
namespace hpx::serialization {

    HPX_CXX_CORE_EXPORT template <typename Archive, typename F>
    void serialize(Archive& ar,
        ::hpx::util::detail::one_shot_wrapper<F>& one_shot_wrapper,
        unsigned int const version = 0)
    {
        one_shot_wrapper.serialize(ar, version);
    }
}    // namespace hpx::serialization

namespace hpx::traits {

    template <typename F>
    struct needs_preprocessing<hpx::util::detail::one_shot_wrapper<F>>
      : std::bool_constant<needs_preprocessing_v<F>>
    {
    };
}    // namespace hpx::traits
