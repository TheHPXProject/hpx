//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The answers of hpx::traits::needs_preprocessing for HPX's own argument
// types that never defer to the preprocessing pass (found by a survey of the
// MPI distributed tests: their actions answered true but always went through
// in one pass), and for those that still have to answer true.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/compute_local.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

using hpx::traits::needs_preprocessing_v;

// the exception handler the runtime installs saves no ids
static_assert(!needs_preprocessing_v<std::exception_ptr>);

// ids without credits, and containers of them (the containers' own answer
// allows for incomplete element types, these elements are complete)
static_assert(!needs_preprocessing_v<std::vector<hpx::naming::gid_type>>);
static_assert(!needs_preprocessing_v<std::vector<hpx::tuple<std::int64_t,
        hpx::naming::gid_type, hpx::naming::gid_type>>>);
static_assert(needs_preprocessing_v<hpx::id_type>);
static_assert(needs_preprocessing_v<std::vector<hpx::id_type>>);

// localities and their endpoints
static_assert(!needs_preprocessing_v<hpx::parcelset::locality>);
static_assert(!needs_preprocessing_v<hpx::parcelset::locality_capabilities>);
static_assert(!needs_preprocessing_v<hpx::parcelset::endpoints_type>);

// the messages of the console logging
static_assert(!needs_preprocessing_v<hpx::components::messages_type>);

// host targets, also in a vector
static_assert(!needs_preprocessing_v<hpx::compute::host::target>);
static_assert(!needs_preprocessing_v<std::vector<hpx::compute::host::target>>);

// launch policies, executors and execution policies
static_assert(!needs_preprocessing_v<hpx::launch>);
static_assert(!needs_preprocessing_v<hpx::launch::async_policy>);
static_assert(!needs_preprocessing_v<hpx::launch::sync_policy>);
static_assert(!needs_preprocessing_v<hpx::execution::sequenced_executor>);
static_assert(!needs_preprocessing_v<hpx::execution::parallel_executor>);
static_assert(!needs_preprocessing_v<hpx::execution::sequenced_policy>);
static_assert(
    !needs_preprocessing_v<hpx::execution::experimental::default_parameters>);
static_assert(
    !needs_preprocessing_v<hpx::execution::detail::parallel_policy_shim<
        hpx::execution::parallel_executor,
        hpx::execution::experimental::default_parameters>>);
static_assert(
    !needs_preprocessing_v<hpx::execution::detail::parallel_task_policy_shim<
        hpx::execution::parallel_executor,
        hpx::execution::experimental::default_parameters>>);

// the rows of the collectives and the results of the segmented algorithms
// answer as their elements do
static_assert(
    !needs_preprocessing_v<hpx::collectives::detail::uniform_rows<double>>);
static_assert(!needs_preprocessing_v<
    hpx::collectives::detail::uniform_rows<std::vector<double>>>);
static_assert(
    !needs_preprocessing_v<hpx::collectives::detail::ragged_rows<std::string>>);
static_assert(needs_preprocessing_v<
    hpx::collectives::detail::uniform_rows<hpx::id_type>>);
static_assert(!needs_preprocessing_v<
    hpx::parallel::detail::collected_partition_values<std::vector<int>>>);
static_assert(needs_preprocessing_v<
    hpx::parallel::detail::collected_partition_values<hpx::id_type>>);
static_assert(!needs_preprocessing_v<
    std::vector<hpx::parallel::detail::projected_value_result<std::string>>>);
static_assert(
    !needs_preprocessing_v<hpx::parallel::detail::fill_function<double>>);

int main()
{
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
