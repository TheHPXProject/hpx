//  Copyright (c) 2022 Gregor Daiss
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
//  Note: This file is basically the same as
//  libs/core/async_cuda/include/hpx/async_cuda/cuda_polling_helper.hpp
//  only using the SYCL register/unregister functions
//
//  TODO Maybe it's worthwhile to create a common class for this in the future,
//  however, I feel at this point it's not yet necessary
//
// hpxinspect:noascii

#pragma once

#include <hpx/config.hpp>
#include <hpx/async_sycl/detail/sycl_event_callback.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/threading_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

namespace hpx { namespace sycl { namespace experimental {

    /// \brief Selects the thread pool that polls for the completion of the
    ///        work HPX waits for through SYCL events.
    ///
    /// HPX turns the completion of a SYCL event (for instance one waited for
    /// through hpx::sycl::experimental::get_future) into a ready future by
    /// polling for it. The polling is enabled automatically the first time it
    /// is needed and stays enabled until the runtime stops. By default, the
    /// pool named by the configuration entry hpx.sycl.polling_pool polls, or
    /// the first pool if that entry is not given. The events of all threads
    /// go to the same queue, which this one pool polls.
    ///
    /// The selection holds while the runtime runs: a runtime started later
    /// on polls on its default pool again. A selection made while no runtime
    /// exists is used by the next runtime.
    ///
    /// \param pool_name The name of the pool to poll on from now on, an
    ///                  empty name for the default one.
    HPX_CORE_EXPORT void set_polling_pool(std::string const& pool_name);

    /// \brief Not needed any more, polling is enabled automatically (see
    ///        set_polling_pool).
    ///
    /// Kept for existing code. Constructed without a pool name it does
    /// nothing. Constructed with a pool name it selects that pool for the
    /// polling, as set_polling_pool does, for the lifetime of the runtime.
    struct [[nodiscard]] enable_user_polling
    {
        explicit enable_user_polling(std::string const& pool_name = {})
        {
            if (!pool_name.empty())
            {
                set_polling_pool(pool_name);
            }
        }
    };
}}}    // namespace hpx::sycl::experimental
