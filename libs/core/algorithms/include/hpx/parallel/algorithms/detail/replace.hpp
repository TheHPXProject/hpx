//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/util/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ratio>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The sequential dispatch points of replace, replace_if, replace_copy and
    // replace_copy_if are templates on the kind of the policy only (see
    // policy_kind_t): the datapar overloads (see datapar/replace.hpp) ask it
    // whether it is a vectorpack policy and for its lane count. The parallel
    // algorithms call them for each part of the range (see the iterations
    // below).

    // The loop of replace and replace_if: the unsequenced one for the kinds
    // of the unsequenced policies.
    template <typename ExPolicy, typename Iter, typename Sent, typename F>
    constexpr Iter replace_loop(Iter first, Sent last, F&& f)
    {
        if constexpr (hpx::is_unsequenced_execution_policy_v<ExPolicy>)
        {
            return util::loop(
                hpx::execution::unseq, first, last, HPX_FORWARD(F, f));
        }
        else
        {
            return util::loop(
                hpx::execution::seq, first, last, HPX_FORWARD(F, f));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_replace_t final
      : hpx::detail::tag_dispatch<sequential_replace_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename T1, typename T2,
            typename Proj>
        static constexpr InIter invoke_default(InIter first, Sent last,
            T1 const& old_value, T2 const& new_value, Proj&& proj)
        {
            return replace_loop<ExPolicy>(
                first, last, [&old_value, &new_value, &proj](auto&& v) {
                    if (HPX_INVOKE(proj, *v) == old_value)
                    {
                        *v = new_value;
                    }
                });
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_replace_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::replace;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_replace_t<policy_kind_t<ExPolicy>>
        sequential_replace = sequential_replace_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_replace(Args&&... args)
    {
        return sequential_replace_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_replace_if_t final
      : hpx::detail::tag_dispatch<sequential_replace_if_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename F, typename T,
            typename Proj>
        static constexpr InIter invoke_default(
            InIter first, Sent last, F&& f, T const& new_value, Proj&& proj)
        {
            return replace_loop<ExPolicy>(
                first, last, [&f, &new_value, &proj](auto&& v) {
                    if (HPX_INVOKE(f, HPX_INVOKE(proj, *v)))
                    {
                        *v = new_value;
                    }
                });
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_replace_if_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::replace;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_replace_if_t<policy_kind_t<ExPolicy>>
        sequential_replace_if =
            sequential_replace_if_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_replace_if(Args&&... args)
    {
        return sequential_replace_if_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_replace_copy_t final
      : hpx::detail::tag_dispatch<sequential_replace_copy_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter, typename T,
            typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent sent, OutIter dest, T const& old_value,
            T const& new_value, Proj&& proj)
        {
            for (/* */; first != sent; ++first)
            {
                if (HPX_INVOKE(proj, *first) == old_value)
                    *dest++ = new_value;
                else
                    *dest++ = *first;
            }
            return util::in_out_result<InIter, OutIter>{first, dest};
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_replace_copy_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::replace;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_replace_copy_t<policy_kind_t<ExPolicy>>
        sequential_replace_copy =
            sequential_replace_copy_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_replace_copy(Args&&... args)
    {
        return sequential_replace_copy_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_replace_copy_if_t final
      : hpx::detail::tag_dispatch<sequential_replace_copy_if_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIter, typename Sent, typename OutIter, typename F,
            typename T, typename Proj>
        static constexpr util::in_out_result<InIter, OutIter> invoke_default(
            InIter first, Sent sent, OutIter dest, F&& f, T const& new_value,
            Proj&& proj)
        {
            for (/* */; first != sent; ++first)
            {
                if (HPX_INVOKE(f, HPX_INVOKE(proj, *first)))
                {
                    *dest++ = new_value;
                }
                else
                {
                    *dest++ = *first;
                }
            }
            return util::in_out_result<InIter, OutIter>{first, dest};
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_replace_copy_if_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::replace;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_replace_copy_if_t<policy_kind_t<ExPolicy>>
        sequential_replace_copy_if =
            sequential_replace_copy_if_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_replace_copy_if(
        Args&&... args)
    {
        return sequential_replace_copy_if_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Calls f with the begin and the end of the part of count elements
    // starting at first: the end iterator where it is found in constant time,
    // a counted iterator and its sentinel otherwise (the elements of a part
    // aren't traversed twice).
    template <typename Iter, typename F>
    constexpr void replace_with_part(Iter first, std::size_t count, F&& f)
    {
        if constexpr (std::random_access_iterator<Iter>)
        {
            f(first,
                std::next(
                    first, static_cast<std::iter_difference_t<Iter>>(count)));
        }
        else
        {
            f(std::counted_iterator(
                  first, static_cast<std::iter_difference_t<Iter>>(count)),
                std::default_sentinel);
        }
    }

    // A copy of a value the parallel replace algorithms keep until the parts
    // are processed (with the task policies after the call returned): an
    // array, for instance a string literal assigned to std::string elements,
    // is copied element by element, as a lambda capture copies it.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct replace_value
    {
        T value;

        // NOLINTNEXTLINE(google-explicit-constructor)
        constexpr replace_value(T const& v)
          : value(v)
        {
        }

        [[nodiscard]] constexpr T const& get() const noexcept
        {
            return value;
        }
    };

    template <typename T, std::size_t N>
    struct replace_value<T[N]>
    {
        T value[N];

        // NOLINTNEXTLINE(google-explicit-constructor)
        constexpr replace_value(T const (&v)[N])
          : replace_value(v, std::make_index_sequence<N>())
        {
        }

        // (the elements are copy constructed, as by a lambda capture)
        template <std::size_t... Is>
        constexpr replace_value(T const (&v)[N], std::index_sequence<Is...>)
          : value{v[Is]...}
        {
        }

        [[nodiscard]] constexpr auto const& get() const noexcept
        {
            return value;
        }
    };

    // The predicate of replace and replace_copy for an old value of type T:
    // compare_to, or for an array (for instance a string literal compared
    // with std::string elements) one that keeps a copy of it (replace_value)
    // and compares it with the elements, as a lambda capture does.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct replace_compare_array
    {
        replace_value<T> value_;

        template <typename U>
        constexpr bool operator()(U const& u) const
        {
            return value_.get() == u;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    constexpr auto replace_predicate(T const& old_value)
    {
        if constexpr (std::is_array_v<T>)
        {
            return replace_compare_array<T>{old_value};
        }
        else
        {
            return compare_to<T>(old_value);
        }
    }

    // The loop bodies of the parallel replace, replace_if, replace_copy and
    // replace_copy_if: they process a part as the sequential algorithm does
    // for the policy (a datapar kernel or the element-wise loop). Types of
    // their own, so that the size of an element and the number of elements a
    // call handles can be given for the datapar kernels (see
    // datapar/replace.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T1, typename T2,
        typename Proj>
    struct replace_iteration
    {
        replace_value<T1> old_value_;
        replace_value<T2> new_value_;
        Proj proj_;

        template <typename Iter>
        void operator()(Iter part_begin, std::size_t part_size, std::size_t)
        {
            replace_with_part(
                part_begin, part_size, [this](auto begin, auto end) {
                    sequential_replace<ExPolicy>(
                        begin, end, old_value_.get(), new_value_.get(), proj_);
                });
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F, typename T,
        typename Proj>
    struct replace_if_iteration
    {
        static constexpr bool in_place = true;
        using predicate_type = F;
        using new_value_type = T;
        using projection_type = Proj;

        F f_;
        replace_value<T> new_value_;
        Proj proj_;

        template <typename Iter>
        void operator()(Iter part_begin, std::size_t part_size, std::size_t)
        {
            replace_with_part(
                part_begin, part_size, [this](auto begin, auto end) {
                    sequential_replace_if<ExPolicy>(
                        begin, end, f_, new_value_.get(), proj_);
                });
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Proj>
    struct replace_copy_iteration
    {
        replace_value<T> old_value_;
        replace_value<T> new_value_;
        Proj proj_;

        template <typename ZipIter>
        void operator()(ZipIter part_begin, std::size_t part_size, std::size_t)
        {
            auto iters = part_begin.get_iterator_tuple();
            replace_with_part(hpx::get<0>(iters), part_size,
                [this, dest = hpx::get<1>(iters)](auto begin, auto end) {
                    sequential_replace_copy<ExPolicy>(begin, end, dest,
                        old_value_.get(), new_value_.get(), proj_);
                });
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F, typename T,
        typename Proj>
    struct replace_copy_if_iteration
    {
        static constexpr bool in_place = false;
        using predicate_type = F;
        using new_value_type = T;
        using projection_type = Proj;

        F f_;
        replace_value<T> new_value_;
        Proj proj_;

        template <typename ZipIter>
        void operator()(ZipIter part_begin, std::size_t part_size, std::size_t)
        {
            auto iters = part_begin.get_iterator_tuple();
            replace_with_part(hpx::get<0>(iters), part_size,
                [this, dest = hpx::get<1>(iters)](auto begin, auto end) {
                    sequential_replace_copy_if<ExPolicy>(
                        begin, end, dest, f_, new_value_.get(), proj_);
                });
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The size of an element in the parallel replace and replace_copy: that
    // of its comparison with the old value. Tag is the dispatch point the parts
    // call (see parts_iteration_cost). hpx::replace and hpx::replace_copy with
    // an execution policy run as hpx::replace_if and hpx::replace_copy_if and
    // take the costs of those.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Tag,
        typename InIter, typename Proj, typename T>
    [[nodiscard]] hpx::threads::task_size_and_time replace_task_size(
        InIter const& first) noexcept
    {
        return task_size_of_iteration<ExPolicy,
            task_size_argument_t<InIter, Proj>, T const&>(
            parts_iteration_cost_v<Tag, InIter, T, Proj>,
            hpx::parallel::detail::equal_to{}, first);
    }

    // The cost of the loop that the parts of replace_if and replace_copy_if run,
    // Iteration their loop body.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Iteration>
    inline constexpr iteration_factors::iteration_cost replace_if_cost_v =
        parts_iteration_cost_v<
            std::conditional_t<Iteration::in_place,
                sequential_replace_if_t<policy_kind_t<ExPolicy>>,
                sequential_replace_copy_if_t<policy_kind_t<ExPolicy>>>,
            InIter, typename Iteration::predicate_type,
            typename Iteration::projection_type>;

    // The size of an element in the parallel replace_if and replace_copy_if
    // with ExPolicy on a range of Iter (the input iterator, or a zip_iterator
    // of the input and the output iterator), Iteration their loop body: that of
    // the predicate called with it; a builtin comparison (for instance bound
    // to a value) costs as much as the comparison of replace with the old
    // value. The datapar kernels specialize this (see datapar/replace.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Iteration, typename Enable = void>
    struct replace_if_task_size
    {
        template <typename InIter>
        [[nodiscard]] static hpx::threads::task_size_and_time call(
            Iteration const& f, InIter const& first) noexcept
        {
            return task_size_of_iteration<ExPolicy,
                task_size_argument_t<InIter,
                    typename Iteration::projection_type>>(
                replace_if_cost_v<ExPolicy, InIter, Iteration>, f.f_, first);
        }
    };
}    // namespace hpx::parallel::detail
