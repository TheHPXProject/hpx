//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The sequential dispatch points of the algorithms are instantiated with the
// kind of the execution policy (policy_kind_t) instead of the policy. The
// kind must answer the policy traits that select the datapar overloads and
// the loops below them (is_vectorpack, is_unsequenced, num_lanes) and the
// mappings to_simd and to_non_simd as the policy does, or a policy would run
// other code than before (for instance par_unseq without its unseq loops).

#include <hpx/execution.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <type_traits>
#include <utility>

namespace detail = hpx::parallel::detail;

template <typename ExPolicy>
constexpr bool kind_answers_like_policy()
{
    using policy = std::decay_t<ExPolicy>;
    using kind = detail::policy_kind_t<policy>;
    using policy_traits = hpx::execution::policy_traits<policy>;
    using kind_traits = hpx::execution::policy_traits<kind>;

    static_assert(hpx::is_execution_policy_v<policy>);
    static_assert(!hpx::is_execution_policy_v<kind>);
    static_assert(std::is_same_v<detail::policy_kind_t<kind>, kind>);

    static_assert(kind_traits::is_vectorpack == policy_traits::is_vectorpack);
    static_assert(kind_traits::is_unsequenced == policy_traits::is_unsequenced);
    static_assert(hpx::is_vectorpack_execution_policy_v<kind> ==
        hpx::is_vectorpack_execution_policy_v<policy>);
    static_assert(hpx::is_unsequenced_execution_policy_v<kind> ==
        hpx::is_unsequenced_execution_policy_v<policy>);

#if defined(HPX_HAVE_DATAPAR)
    static_assert(kind_traits::num_lanes == policy_traits::num_lanes);

    // the kind of the mapped policy is the mapped kind
    using hpx::execution::experimental::to_non_simd;
    using hpx::execution::experimental::to_simd;
    static_assert(std::is_same_v<
        detail::policy_kind_t<decltype(to_non_simd(std::declval<policy>()))>,
        std::decay_t<decltype(to_non_simd(std::declval<kind>()))>>);
    if constexpr (requires { to_simd(std::declval<policy>()); })
    {
        static_assert(std::is_same_v<
            detail::policy_kind_t<decltype(to_simd(std::declval<policy>()))>,
            std::decay_t<decltype(to_simd(std::declval<kind>()))>>);
    }
#endif
    return true;
}

namespace ex = hpx::execution;

static_assert(kind_answers_like_policy<decltype(ex::seq)>());
static_assert(kind_answers_like_policy<decltype(ex::par)>());
static_assert(kind_answers_like_policy<decltype(ex::unseq)>());
static_assert(kind_answers_like_policy<decltype(ex::par_unseq)>());
static_assert(kind_answers_like_policy<decltype(ex::seq(ex::task))>());
static_assert(kind_answers_like_policy<decltype(ex::par(ex::task))>());
static_assert(kind_answers_like_policy<decltype(ex::unseq(ex::task))>());
static_assert(kind_answers_like_policy<decltype(ex::par_unseq(ex::task))>());
static_assert(
    kind_answers_like_policy<decltype(ex::par.on(ex::sequenced_executor{}))>());

// one kind for all sequenced and parallel policies, one for the unsequenced
static_assert(std::is_same_v<detail::policy_kind_t<decltype(ex::seq)>,
    detail::policy_kind_t<decltype(ex::par(ex::task))>>);
static_assert(std::is_same_v<detail::policy_kind_t<decltype(ex::seq)>,
    detail::policy_kind_t<decltype(ex::par.on(ex::sequenced_executor{}))>>);
static_assert(std::is_same_v<detail::policy_kind_t<decltype(ex::unseq)>,
    detail::policy_kind_t<decltype(ex::par_unseq(ex::task))>>);
static_assert(!std::is_same_v<detail::policy_kind_t<decltype(ex::seq)>,
    detail::policy_kind_t<decltype(ex::unseq)>>);

// without an unsequenced implementation, the unsequenced policies take the
// kind of the sequenced and parallel ones
static_assert(std::is_same_v<detail::policy_kind_no_unseq_t<decltype(ex::seq)>,
    detail::policy_kind_t<decltype(ex::seq)>>);
static_assert(
    std::is_same_v<detail::policy_kind_no_unseq_t<decltype(ex::par_unseq)>,
        detail::policy_kind_t<decltype(ex::par)>>);
static_assert(std::is_same_v<
    detail::policy_kind_no_unseq_t<decltype(ex::unseq(ex::task))>,
    detail::policy_kind_t<decltype(ex::seq)>>);
static_assert(std::is_same_v<
    detail::policy_kind_no_unseq_t<detail::policy_kind_t<decltype(ex::unseq)>>,
    detail::policy_kind_t<decltype(ex::seq)>>);

#if defined(HPX_HAVE_DATAPAR)
static_assert(kind_answers_like_policy<decltype(ex::simd)>());
static_assert(kind_answers_like_policy<decltype(ex::par_simd)>());
static_assert(kind_answers_like_policy<decltype(ex::simd(ex::task))>());
static_assert(kind_answers_like_policy<decltype(ex::par_simd(ex::task))>());
static_assert(kind_answers_like_policy<decltype(ex::fixed_size_simd<4>)>());
static_assert(kind_answers_like_policy<decltype(ex::par_fixed_size_simd<8>)>());

// one kind per lane count
static_assert(std::is_same_v<detail::policy_kind_t<decltype(ex::simd)>,
    detail::policy_kind_t<decltype(ex::par_simd(ex::task))>>);
static_assert(!std::is_same_v<detail::policy_kind_t<decltype(ex::simd)>,
    detail::policy_kind_t<decltype(ex::fixed_size_simd<4>)>>);

// the vectorpack policies keep their kind
static_assert(
    std::is_same_v<detail::policy_kind_no_unseq_t<decltype(ex::par_simd)>,
        detail::policy_kind_t<decltype(ex::par_simd)>>);
static_assert(std::is_same_v<
    detail::policy_kind_no_unseq_t<decltype(ex::fixed_size_simd<4>)>,
    detail::policy_kind_t<decltype(ex::fixed_size_simd<4>)>>);
#endif

int main()
{
    // all checks are done at compile time
    HPX_TEST(true);
    return hpx::util::report_errors();
}
