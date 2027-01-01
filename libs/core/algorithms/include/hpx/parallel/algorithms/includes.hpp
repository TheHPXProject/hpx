//  Copyright (c) 2007-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/algorithms/includes.hpp
/// \page hpx::includes
/// \headerfile hpx/algorithm.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)
namespace hpx {
    // clang-format off

    /// Returns true if every element from the sorted range [\a first2, \a last2) is
    /// found within the sorted range [\a first1, \a last1). Also returns true if
    /// [\a first2, \a last2) is empty. The version expects both ranges to be sorted
    /// with the user supplied binary predicate \a f. Executed according to the
    /// policy.
    ///
    /// \note   At most 2*(N1+N2-1) comparisons, where
    ///         N1 = std::distance(first1, last1) and
    ///         N2 = std::distance(first2, last2).
    ///
    /// \tparam ExPolicy    The type of the execution policy to use (deduced).
    ///                     It describes the manner in which the execution
    ///                     of the algorithm may be parallelized and the manner
    ///                     in which it executes the assignments.
    /// \tparam FwdIter1    The type of the source iterators used for the
    ///                     first range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the source iterators used for the
    ///                     second range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of an optional function/function object to use.
    ///                     Unlike its sequential form, the parallel
    ///                     overload of \a includes requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::less<>
    ///
    /// \param policy       The execution policy to use for the scheduling of
    ///                     the iterations.
    /// \param first1       Refers to the beginning of the sequence of elements
    ///                     of the first range the algorithm will be applied to.
    /// \param last1        Refers to the end of the sequence of elements of
    ///                     the first range the algorithm will be applied to.
    /// \param first2       Refers to the beginning of the sequence of elements
    ///                     of the second range the algorithm will be applied to.
    /// \param last2        Refers to the end of the sequence of elements of
    ///                     the second range the algorithm will be applied to.
    /// \param op           The binary predicate which returns true if the
    ///                     elements should be treated as includes. The signature
    ///                     of the predicate function should be equivalent to
    ///                     the following:
    ///                     \code
    ///                     bool pred(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const &, but
    ///                     the function must not modify the objects passed to
    ///                     it. The types \a Type1 and \a Type2 must be such
    ///                     that objects of types \a FwdIter1 and \a FwdIter2 can
    ///                     be dereferenced and then implicitly converted to
    ///                     \a Type1 and \a Type2 respectively
    ///
    /// The comparison operations in the parallel \a includes algorithm invoked
    /// with an execution policy object of type \a sequenced_policy
    /// execute in sequential order in the calling thread.
    ///
    /// The comparison operations in the parallel \a includes algorithm invoked
    /// with an execution policy object of type \a parallel_policy
    /// or \a parallel_task_policy are permitted to execute in an unordered
    /// fashion in unspecified threads, and indeterminately sequenced
    /// within each thread.
    ///
    /// \returns  The \a includes algorithm returns a \a hpx::future<bool> if the
    ///           execution policy is of type
    ///           \a sequenced_task_policy or
    ///           \a parallel_task_policy and
    ///           returns \a bool otherwise.
    ///           The \a includes algorithm returns true every element from the
    ///           sorted range [\a first2, \a last2) is found within the sorted range
    ///           [\a first1, \a last1).
    ///           Also returns true if [\a first2, \a last2) is empty.
    ///
    template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
        typename Pred = hpx::parallel::detail::less>
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, bool>::type>
    includes(ExPolicy&& policy, FwdIter1 first1, FwdIter1 last1,
            FwdIter2 first2, FwdIter2 last2, Pred&& op = Pred());

    /// Returns true if every element from the sorted range [\a first2, \a last2) is
    /// found within the sorted range [\a first1, \a last1). Also returns true if
    /// [\a first2, \a last2) is empty. The version expects both ranges to be sorted
    /// with the user supplied binary predicate \a f.
    ///
    /// \note   At most 2*(N1+N2-1) comparisons, where
    ///         N1 = std::distance(first1, last1) and
    ///         N2 = std::distance(first2, last2).
    ///
    /// \tparam FwdIter1    The type of the source iterators used for the
    ///                     first range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam FwdIter2    The type of the source iterators used for the
    ///                     second range (deduced).
    ///                     This iterator type must meet the requirements of an
    ///                     forward iterator.
    /// \tparam Pred        The type of an optional function/function object to use.
    ///                     Unlike its sequential form, the parallel
    ///                     overload of \a includes requires \a Pred to meet the
    ///                     requirements of \a CopyConstructible. This defaults
    ///                     to std::less<>
    ///
    /// \param first1       Refers to the beginning of the sequence of elements
    ///                     of the first range the algorithm will be applied to.
    /// \param last1        Refers to the end of the sequence of elements of
    ///                     the first range the algorithm will be applied to.
    /// \param first2       Refers to the beginning of the sequence of elements
    ///                     of the second range the algorithm will be applied to.
    /// \param last2        Refers to the end of the sequence of elements of
    ///                     the second range the algorithm will be applied to.
    /// \param op           The binary predicate which returns true if the
    ///                     elements should be treated as includes. The signature
    ///                     of the predicate function should be equivalent to
    ///                     the following:
    ///                     \code
    ///                     bool pred(const Type1 &a, const Type2 &b);
    ///                     \endcode \n
    ///                     The signature does not need to have const &, but
    ///                     the function must not modify the objects passed to
    ///                     it. The types \a Type1 and \a Type2 must be such
    ///                     that objects of types \a FwdIter1 and \a FwdIter2 can
    ///                     be dereferenced and then implicitly converted to
    ///                     \a Type1 and \a Type2 respectively
    ///
    /// \returns  The \a includes algorithm returns a \a bool.
    ///           The \a includes algorithm returns true every element from the
    ///           sorted range [\a first2, \a last2) is found within the sorted range
    ///           [\a first1, \a last1).
    ///           Also returns true if [\a first2, \a last2) is empty.
    ///
    template <typename FwdIter1, typename FwdIter2,
        typename Pred = hpx::parallel::detail::less>
    bool includes(FwdIter1 first1, FwdIter1 last1,
            FwdIter2 first2, FwdIter2 last2, Pred&& op = Pred());

    // clang-format on
}    // namespace hpx

#else    // DOXYGEN

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/dispatch.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/detail/upper_lower_bound.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/detail/clear_container.hpp>
#include <hpx/parallel/util/detail/sender_util.hpp>
#include <hpx/parallel/util/partitioner.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <concepts>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel {

    ///////////////////////////////////////////////////////////////////////////
    // includes
    namespace detail {

        HPX_CXX_CORE_EXPORT template <typename Iter1, typename Sent1,
            typename Iter2, typename Sent2, typename F, typename Proj1,
            typename Proj2, typename CancelToken>
        constexpr bool sequential_includes(Iter1 first1, Sent1 last1,
            Iter2 first2, Sent2 last2, F&& f, Proj1&& proj1, Proj2&& proj2,
            CancelToken& tok)
        {
            while (first2 != last2)
            {
                if (tok.was_cancelled())
                {
                    return false;
                }

                if (first1 == last1)
                {
                    return false;
                }

                // keep the elements alive, the projections may return references
                // to them even if the iterators return temporaries
                auto&& element1 = *first1;
                auto&& element2 = *first2;
                auto&& value1 = hpx::invoke(
                    proj1, HPX_FORWARD(decltype(element1), element1));
                auto&& value2 = hpx::invoke(
                    proj2, HPX_FORWARD(decltype(element2), element2));

                if (HPX_INVOKE(f, value2, value1))
                {
                    return false;
                }

                if (!HPX_INVOKE(f, value1, value2))
                {
                    ++first2;
                }

                ++first1;
            }
            return true;
        }

        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2, typename F, typename Proj1, typename Proj2>
        constexpr bool includes_can_skip() noexcept
        {
            if constexpr (std::random_access_iterator<Iter1> &&
                std::random_access_iterator<Iter2> &&
                std::sized_sentinel_for<Sent1, Iter1> &&
                std::sized_sentinel_for<Sent2, Iter2>)
            {
                using value_type = std::iter_value_t<Iter1>;
                using pred = std::remove_cvref_t<F>;
                return std::integral<value_type> &&
                    !std::same_as<value_type, bool> &&
                    std::same_as<value_type, std::iter_value_t<Iter2>> &&
                    (std::same_as<std::iter_reference_t<Iter1>, value_type&> ||
                        std::same_as<std::iter_reference_t<Iter1>,
                            value_type const&>) &&
                    (std::same_as<std::iter_reference_t<Iter2>, value_type&> ||
                        std::same_as<std::iter_reference_t<Iter2>,
                            value_type const&>) &&
                    (std::same_as<pred, detail::less> ||
                        std::same_as<pred, std::less<>> ||
                        std::same_as<pred, std::less<value_type>> ||
                        std::same_as<pred, std::ranges::less>) &&
                    (std::same_as<std::remove_cvref_t<Proj1>, hpx::identity> ||
                        std::same_as<std::remove_cvref_t<Proj1>,
                            std::identity>) &&
                    (std::same_as<std::remove_cvref_t<Proj2>, hpx::identity> ||
                        std::same_as<std::remove_cvref_t<Proj2>,
                            std::identity>);
            }
            return false;
        }

        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2>
        HPX_NOINLINE constexpr bool includes_skip_prefixes(
            Iter1 first1, Sent1 last1, Iter2 first2, Sent2 last2)
        {
            constexpr std::iter_difference_t<Iter1> block = 8;
            for (; first2 != last2; ++first2, ++first1)
            {
                auto const key = *first2;
                // Sortedness proves every key in the block is strictly
                // smaller. Leave equal keys for pairwise consumption.
                while (last1 - first1 >= block && first1[block - 1] < key)
                    first1 += block;
                while (first1 != last1 && *first1 < key)
                    ++first1;
                if (first1 == last1 || key < *first1)
                    return false;
            }
            return true;
        }

        HPX_CXX_CORE_EXPORT template <typename Iter1, typename Sent1,
            typename Iter2, typename Sent2, typename F, typename Proj1,
            typename Proj2>
        constexpr bool sequential_includes(Iter1 first1, Sent1 last1,
            Iter2 first2, Sent2 last2, F&& f, Proj1&& proj1, Proj2&& proj2)
        {
            if constexpr (includes_can_skip<Iter1, Sent1, Iter2, Sent2, F,
                              Proj1, Proj2>())
            {
                // Select once per scan, including for parallel chunks.
                if (first1 != last1 && first2 != last2 &&
                    (last1 - first1) / 16 >= last2 - first2)
                {
                    return includes_skip_prefixes(first1, last1, first2, last2);
                }
            }

            while (first2 != last2)
            {
                if (first1 == last1)
                {
                    return false;
                }

                // keep the elements alive, the projections may return references
                // to them even if the iterators return temporaries
                auto&& element1 = *first1;
                auto&& element2 = *first2;
                auto&& value1 = hpx::invoke(
                    proj1, HPX_FORWARD(decltype(element1), element1));
                auto&& value2 = hpx::invoke(
                    proj2, HPX_FORWARD(decltype(element2), element2));

                if (HPX_INVOKE(f, value2, value1))
                {
                    return false;
                }

                if (!HPX_INVOKE(f, value1, value2))
                {
                    ++first2;
                }

                ++first1;
            }
            return true;
        }

        // The chunk function of hpx::includes, cancels the token if an element
        // of the second range is missing in the first one. An iteration is
        // either an element of the first range, which is compared with those of
        // the second one that belong there, or an element of a much shorter
        // second range, which is searched for. A named type, so that executors
        // can recognize the chunks.
        HPX_CXX_CORE_EXPORT template <typename Iter1, typename Iter2,
            typename F, typename Proj1, typename Proj2>
        struct includes_iteration
        {
            util::cancellation_token<> tok;
            Iter1 first1;
            Iter1 last1;
            Iter2 first2;
            Iter2 last2;
            bool search;
            bool check_elements;
            HPX_NO_UNIQUE_ADDRESS F f;
            HPX_NO_UNIQUE_ADDRESS Proj1 proj1;
            HPX_NO_UNIQUE_ADDRESS Proj2 proj2;

            // Where a chunk starting at the given element of the first range
            // begins in the two ranges: at the first element of the second
            // range that isn't less than the given one, and at the elements
            // of the first range that may be equal to that. Equal elements are
            // never split, they all belong to the same chunk. Doesn't compare
            // elements of the first range with each other, the predicate may
            // not support that.
            std::pair<Iter1, Iter2> split(Iter1 it)
            {
                if (it == first1)
                {
                    return {first1, first2};
                }
                if (it == last1)
                {
                    return {last1, last2};
                }

                // keep the elements alive, the projections may return references
                // to them even if the iterators return temporaries
                auto&& element1 = *it;
                auto&& value1 = hpx::invoke(
                    proj1, HPX_FORWARD(decltype(element1), element1));
                Iter2 const pos2 =
                    detail::lower_bound(first2, last2, value1, f, proj2);
                if (pos2 == last2)
                {
                    return {last1, last2};
                }

                auto&& element2 = *pos2;
                auto&& value2 = hpx::invoke(
                    proj2, HPX_FORWARD(decltype(element2), element2));
                return {
                    detail::lower_bound(first1, last1, value2, f, proj1), pos2};
            }

            // Whether the first range has an element for the given one of the
            // second range: as many elements that are equal to it as there are
            // up to there in the second range.
            bool has_element(Iter2 it)
            {
                auto&& element = *it;
                auto&& value =
                    hpx::invoke(proj2, HPX_FORWARD(decltype(element), element));
                auto const equal_before =
                    static_cast<std::size_t>(detail::distance(
                        detail::lower_bound(first2, it, value, f, proj2), it));

                Iter1 const pos =
                    detail::lower_bound(first1, last1, value, f, proj1);
                if (static_cast<std::size_t>(detail::distance(pos, last1)) <=
                    equal_before)
                {
                    return false;
                }
                return !HPX_INVOKE(f, value,
                    HPX_INVOKE(proj1, *detail::next(pos, equal_before)));
            }

            void operator()(hpx::util::counting_iterator<std::size_t> const it,
                std::size_t const part_count)
            {
                if (tok.was_cancelled())
                {
                    return;
                }

                bool included = false;
                if (search)
                {
                    included = std::all_of(it, detail::next(it, part_count),
                        [&](std::size_t const i) {
                            return !tok.was_cancelled() &&
                                has_element(detail::next(first2, i));
                        });
                }
                else
                {
                    Iter1 const part_begin = detail::next(first1, *it);
                    auto const [begin1, begin2] = split(part_begin);
                    auto const [end1, end2] =
                        split(detail::next(part_begin, part_count));
                    included = check_elements ?
                        sequential_includes(
                            begin1, end1, begin2, end2, f, proj1, proj2, tok) :
                        sequential_includes(
                            begin1, end1, begin2, end2, f, proj1, proj2);
                }

                if (!included)
                {
                    tok.cancel();
                }
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT struct includes : public algorithm<includes, bool>
        {
            constexpr includes() noexcept
              : algorithm("includes")
            {
            }

            template <typename ExPolicy, typename Iter1, typename Sent1,
                typename Iter2, typename Sent2, typename F, typename Proj1,
                typename Proj2>
            static constexpr bool sequential(ExPolicy, Iter1 first1,
                Sent1 last1, Iter2 first2, Sent2 last2, F&& f, Proj1&& proj1,
                Proj2&& proj2)
            {
                return sequential_includes(first1, last1, first2, last2,
                    HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                    HPX_FORWARD(Proj2, proj2));
            }

            template <typename ExPolicy, typename Iter1, typename Sent1,
                typename Iter2, typename Sent2, typename F, typename Proj1,
                typename Proj2>
            static decltype(auto) parallel(ExPolicy&& policy, Iter1 first1,
                Sent1 last1, Iter2 first2, Sent2 last2, F&& f, Proj1&& proj1,
                Proj2&& proj2)
            {
                auto const len1 =
                    static_cast<std::size_t>(detail::distance(first1, last1));
                auto const len2 =
                    static_cast<std::size_t>(detail::distance(first2, last2));

                // the second range can't be included if it is the longer one
                util::cancellation_token<> tok;
                if (len2 > len1)
                {
                    tok.cancel();
                }

                if constexpr (!hpx::execution_policy_has_scheduler_executor_v<
                                  ExPolicy>)
                {
                    if (len2 > len1 || len2 == 0)
                    {
                        return util::detail::algorithm_result<ExPolicy,
                            bool>::get(len2 == 0);
                    }
                }

                // Searching for the elements of the second range is faster than
                // looking at all of those of the first one if there are only a
                // few: a comparison of a search takes about four times as long,
                // as it mostly mispredicts. Without random access a search
                // has to pass all elements, too.
                auto const comparisons =
                    static_cast<std::size_t>(std::bit_width(len1));
                bool const search = std::random_access_iterator<Iter1> &&
                    std::random_access_iterator<Iter2> &&
                    4 * comparisons * len2 < len1;

                // an iteration has the size of the comparison of an element of
                // the first range with one of the second range, or of a search
                auto size = task_size_of_iteration<ExPolicy,
                    task_size_argument_t<Iter1, Proj1>,
                    task_size_argument_t<Iter2, Proj2>>(
                    iteration_factors::includes, f, first1, first2);
                if (search)
                {
                    size = task_size_of_iterations(size, 4 * comparisons);
                }

                // Short comparisons don't look at the token, only the chunks do:
                // the cores would keep taking its cache line from each other.
                // Even a store that cancels the token and is executed only
                // speculatively is enough for that. Other comparisons do, as
                // the rest of a chunk may take long.
                bool const check_elements = size.time.count() <= 0 ||
                    size.time >= hpx::chrono::picoseconds(100'000);

                auto f1 = includes_iteration<Iter1, Iter2, std::decay_t<F>,
                    std::decay_t<Proj1>, std::decay_t<Proj2>>{tok, first1,
                    detail::advance_to_sentinel(first1, last1), first2,
                    detail::advance_to_sentinel(first2, last2), search,
                    check_elements, HPX_FORWARD(F, f),
                    HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2)};

                auto f2 = [tok](auto&&... data) -> bool {
                    static_assert(sizeof...(data) < 2);

                    // make sure iterators embedded in function object that is
                    // attached to futures are invalidated
                    util::detail::clear_container(data...);

                    return !tok.was_cancelled();
                };

                return util::partitioner<ExPolicy, bool, void>::call(
                    HPX_FORWARD(ExPolicy, policy),
                    hpx::util::counting_iterator<std::size_t>(std::size_t(0)),
                    search ? len2 : len1,
                    hpx::threads::detail::with_task_size(HPX_MOVE(f1), size),
                    HPX_MOVE(f2));
            }
        };
    }    // namespace detail
}    // namespace hpx::parallel

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    // CPO for hpx::includes
    HPX_CXX_CORE_EXPORT inline constexpr struct includes_t final
      : hpx::detail::tag_dispatch<includes_t,
            hpx::detail::tag_parallel_algorithm<includes_t>>
    {
        template <typename ExPolicy, typename FwdIter1, typename FwdIter2,
            typename Pred = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::is_execution_policy_v<ExPolicy> &&
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<FwdIter1>::value_type,
                    typename std::iterator_traits<FwdIter2>::value_type
                >
            )
        // clang-format on
        static decltype(auto) invoke_default(ExPolicy&& policy, FwdIter1 first1,
            FwdIter1 last1, FwdIter2 first2, FwdIter2 last2, Pred op = Pred())
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::includes().call(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
                HPX_MOVE(op), hpx::identity_v, hpx::identity_v);
        }

        template <typename FwdIter1, typename FwdIter2,
            typename Pred = hpx::parallel::detail::less>
        // clang-format off
            requires (
                hpx::traits::is_iterator_v<FwdIter1> &&
                hpx::traits::is_iterator_v<FwdIter2> &&
                hpx::is_invocable_v<Pred,
                    typename std::iterator_traits<FwdIter1>::value_type,
                    typename std::iterator_traits<FwdIter2>::value_type
                >
            )
        // clang-format on
        static bool invoke_default(FwdIter1 first1, FwdIter1 last1,
            FwdIter2 first2, FwdIter2 last2, Pred op = Pred())
        {
            static_assert(std::forward_iterator<FwdIter1>,
                "Requires at least forward iterator.");
            static_assert(std::forward_iterator<FwdIter2>,
                "Requires at least forward iterator.");

            return hpx::parallel::detail::includes().call(hpx::execution::seq,
                first1, last1, first2, last2, HPX_MOVE(op), hpx::identity_v,
                hpx::identity_v);
        }
    } includes{};
}    // namespace hpx

#endif    // DOXYGEN
