//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar backend of an execution policy (policy_datapar_backend_t): the
// tag given with .with() (alone, joined with other parameters, or rebound onto
// the policy's parameters), else the backend the policy's executor declares,
// else the configured backend. Every mapping of a policy keeps it, the kind
// of a policy (policy_kind_t) carries it, and the decision whether the
// policies other than the vectorpack ones take a vector kernel asks it.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>

namespace ex = hpx::execution;
namespace traits = hpx::parallel::traits;
namespace detail = hpx::parallel::detail;

using default_backend = traits::default_datapar_backend_t;

///////////////////////////////////////////////////////////////////////////////
// a backend from outside HPX: a tag with its traits
struct test_backend
{
};

template <>
struct hpx::parallel::traits::is_datapar_backend<test_backend> : std::true_type
{
};

template <>
struct hpx::parallel::traits::datapar_backend_traits<test_backend>
{
    static constexpr bool has_fast_pack_operations = false;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;

    template <typename T>
    static constexpr bool has_packs_of = false;

    template <typename T>
    static constexpr bool loads_value_type = false;

    template <typename T>
    static constexpr bool stores_value_type = false;
};

// an executor whose work runs on the test backend
struct test_backend_executor : ex::parallel_executor
{
    using datapar_backend = test_backend;
};

template <>
struct hpx::execution::experimental::is_bulk_one_way_executor<
    test_backend_executor> : std::true_type
{
};

template <>
struct hpx::execution::experimental::is_bulk_two_way_executor<
    test_backend_executor> : std::true_type
{
};

template <typename ExPolicy>
using backend_of = traits::policy_datapar_backend_t<ExPolicy>;

template <typename ExPolicy>
using kind_backend_of = detail::policy_kind_t<ExPolicy>::datapar_backend;

///////////////////////////////////////////////////////////////////////////////
// the tags are executor parameters
static_assert(traits::is_datapar_backend_v<default_backend>);
static_assert(traits::is_datapar_backend_v<test_backend>);
static_assert(!traits::is_datapar_backend_v<int>);
static_assert(hpx::traits::is_executor_parameters_v<default_backend>);
static_assert(hpx::traits::is_executor_parameters_v<test_backend>);
static_assert(!hpx::traits::is_executor_parameters_v<int>);
static_assert(hpx::traits::is_executor_parameters_v<default_backend const&>);
static_assert(hpx::traits::is_executor_parameters_v<test_backend&>);

// without a tag: the configured backend
static_assert(std::is_same_v<backend_of<decltype(ex::seq)>, default_backend>);
static_assert(std::is_same_v<backend_of<decltype(ex::par)>, default_backend>);
static_assert(
    std::is_same_v<backend_of<decltype(ex::par_unseq)>, default_backend>);
static_assert(std::is_same_v<backend_of<decltype(ex::simd)>, default_backend>);
static_assert(std::is_same_v<backend_of<decltype(ex::par_simd(ex::task))>,
    default_backend>);
static_assert(std::is_same_v<backend_of<decltype(ex::fixed_size_simd<4>)>,
    default_backend>);
static_assert(std::is_same_v<
    backend_of<decltype(ex::par.with(ex::experimental::num_cores(2)))>,
    default_backend>);

// the configured backend's tag
using par_default_t = decltype(ex::par.with(default_backend{}));
static_assert(
    std::is_same_v<par_default_t::executor_parameters_type, default_backend>);
static_assert(std::is_same_v<backend_of<par_default_t>, default_backend>);

// a backend from outside HPX, alone
using par_test_t = decltype(ex::par.with(test_backend{}));
using par_simd_test_t = decltype(ex::par_simd.with(test_backend{}));
static_assert(std::is_same_v<backend_of<par_test_t>, test_backend>);
static_assert(std::is_same_v<backend_of<par_simd_test_t>, test_backend>);

// joined with other parameters
using par_test_cores_t =
    decltype(ex::par.with(test_backend{}, ex::experimental::num_cores(2)));
static_assert(std::is_same_v<backend_of<par_test_cores_t>, test_backend>);

// rebound onto the policy's parameters, which it keeps
inline auto const par_cores = ex::par.with(ex::experimental::num_cores(2));
using par_cores_test_t =
    decltype(par_cores.with(ex::experimental::rebind_executor_parameters(
        par_cores.parameters(), test_backend{})));
static_assert(std::is_same_v<backend_of<par_cores_test_t>, test_backend>);

// by reference
using par_test_ref_t =
    decltype(ex::par.with(std::ref(std::declval<test_backend&>())));
static_assert(std::is_same_v<backend_of<par_test_ref_t>, test_backend>);

// from the executor, unless the parameters name one
using par_exec_t = decltype(ex::par.on(test_backend_executor{}));
static_assert(
    std::is_same_v<traits::executor_datapar_backend_t<test_backend_executor>,
        test_backend>);
static_assert(
    std::is_same_v<traits::executor_datapar_backend_t<ex::parallel_executor>,
        void>);
static_assert(std::is_same_v<backend_of<par_exec_t>, test_backend>);
static_assert(
    std::is_same_v<backend_of<decltype(ex::par.on(test_backend_executor{})
                           .with(default_backend{}))>,
        default_backend>);

// every mapping keeps the backend
using ex::experimental::to_non_simd;
using ex::experimental::to_simd;
static_assert(
    std::is_same_v<backend_of<decltype(to_simd(std::declval<par_test_t>()))>,
        test_backend>);
static_assert(std::is_same_v<
    backend_of<decltype(to_non_simd(std::declval<par_simd_test_t>()))>,
    test_backend>);
static_assert(std::is_same_v<
    backend_of<decltype(to_simd(to_non_simd(std::declval<par_simd_test_t>())))>,
    test_backend>);
static_assert(
    std::is_same_v<backend_of<decltype(std::declval<par_test_t>()(ex::task))>,
        test_backend>);
static_assert(
    std::is_same_v<backend_of<decltype(to_simd(std::declval<par_exec_t>()))>,
        test_backend>);

// the kind of a policy carries its backend, and its mappings keep it
static_assert(
    std::is_same_v<kind_backend_of<decltype(ex::par)>, default_backend>);
static_assert(std::is_same_v<kind_backend_of<par_test_t>, test_backend>);
static_assert(std::is_same_v<kind_backend_of<par_exec_t>, test_backend>);
static_assert(std::is_same_v<backend_of<detail::policy_kind_t<par_test_t>>,
    test_backend>);
static_assert(std::is_same_v<
    backend_of<decltype(to_simd(detail::policy_kind_t<par_test_t>{}))>,
    test_backend>);
static_assert(std::is_same_v<
    backend_of<decltype(to_non_simd(detail::policy_kind_t<par_simd_test_t>{}))>,
    test_backend>);
static_assert(!std::is_same_v<detail::policy_kind_t<par_test_t>,
    detail::policy_kind_t<decltype(ex::par)>>);
static_assert(std::is_same_v<detail::policy_kind_t<par_default_t>,
    detail::policy_kind_t<decltype(ex::par)>>);
static_assert(std::is_same_v<detail::policy_kind_no_unseq_t<par_test_t>,
    detail::policy_kind_t<par_test_t>>);

// whether the policies other than the vectorpack ones take a vector kernel
// is the backend's has_fast_pack_operations
static_assert(detail::datapar_policy_takes_kernel_v<decltype(ex::par)> ==
    traits::datapar_backend_traits<default_backend>::has_fast_pack_operations);
static_assert(!detail::datapar_policy_takes_kernel_v<par_test_t>);
static_assert(!detail::datapar_policy_takes_kernel_v<par_exec_t>);
static_assert(
    !detail::datapar_policy_takes_kernel_v<detail::policy_kind_t<par_test_t>>);
static_assert(detail::datapar_policy_takes_kernel_v<par_simd_test_t>);

///////////////////////////////////////////////////////////////////////////////
// the policies carrying a backend run the algorithms
template <typename ExPolicy>
void test_algorithms(ExPolicy&& policy)
{
    std::vector<int> c(10007);
    std::iota(c.begin(), c.end(), 0);
    std::int64_t const expected =
        std::accumulate(c.begin(), c.end(), std::int64_t(0));

    HPX_TEST_EQ(
        hpx::reduce(policy, c.begin(), c.end(), std::int64_t(0)), expected);
    HPX_TEST_EQ(hpx::count(policy, c.begin(), c.end(), 42),
        static_cast<std::ptrdiff_t>(1));

    std::vector<int> d(c.size());
    hpx::transform(
        policy, c.begin(), c.end(), d.begin(), [](auto x) { return x + 1; });
    HPX_TEST(hpx::equal(policy, c.begin(), c.end(), d.begin(),
        [](auto x, auto y) { return x + 1 == y; }));
}

// SVE has no packs of long long (where that isn't std::int64_t): the ordinary
// policies reduce to it with the scalar loop
void test_reduce_long_long()
{
    std::vector<int> c(10007);
    std::iota(c.begin(), c.end(), 0);
    HPX_TEST_EQ(hpx::reduce(ex::par, c.begin(), c.end(), 0LL),
        std::accumulate(c.begin(), c.end(), 0LL));
}

int hpx_main()
{
    test_reduce_long_long();

    test_algorithms(ex::par.with(default_backend{}));
    test_algorithms(ex::par_simd.with(default_backend{}));
    test_algorithms(
        ex::par_simd.with(default_backend{}, ex::experimental::num_cores(2)));
    test_algorithms(ex::seq.with(default_backend{}));
    test_algorithms(ex::simd.with(default_backend{}));
    test_algorithms(ex::par.with(test_backend{}));
    test_algorithms(par_cores.with(ex::experimental::rebind_executor_parameters(
        par_cores.parameters(), default_backend{})));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
