//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/algorithms/traits/projected.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::traits::detail {

    // This is being instantiated if a vector pack execution policy is used
    // with a zip_iterator. In this case the function object is invoked
    // with a tuple<datapar<T>...> instead of just a tuple<T...>, the packs
    // being those of the policy's backend
    HPX_CXX_CORE_EXPORT template <typename Proj, typename ValueType,
        typename Backend, typename Enable = void>
    struct projected_result_of_vector_pack_
      : hpx::util::invoke_result<Proj,
            typename hpx::parallel::traits::vector_pack_load<
                typename hpx::parallel::traits::vector_pack_type<ValueType, 0,
                    void, Backend>::type,
                ValueType>::value_type&>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Projected, typename Backend,
        typename Enable = void>
    struct projected_result_of_vector_pack;

    template <typename Projected, typename Backend>
    struct projected_result_of_vector_pack<Projected, Backend,
        std::void_t<typename Projected::iterator_type>>
      : projected_result_of_vector_pack_<typename Projected::projector_type,
            hpx::traits::iter_value_t<typename Projected::iterator_type>,
            Backend>
    {
    };

    // Vector pack execution policies used with zip-iterators require
    // special handling because zip_iterator<>::reference is not a real
    // reference type.
    template <typename ExPolicy, typename F, typename... Projected>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            hpx::util::all_of_v<is_projected_zip_iterator<Projected>...>)
    struct is_projected_callable<ExPolicy, F, Projected...>
      : is_indirect_callable_impl<F,
            typename projected_result_of_vector_pack<Projected,
                policy_datapar_backend_t<ExPolicy>>::type...>
    {
    };
}    // namespace hpx::parallel::traits::detail

#endif
