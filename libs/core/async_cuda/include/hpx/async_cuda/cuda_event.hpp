//  Copyright (c) 2023 Gregor Daiss
//  Copyright (c) 2020 John Biddiscombe
//  Copyright (c) 2020 Teodor Nikolov
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// hpxinspect:noascii

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/async_cuda/cuda_exception.hpp>
#include <hpx/async_cuda/custom_gpu_api.hpp>
#include <hpx/modules/concurrency.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <deque>
#include <memory>
#include <mutex>
#endif

namespace hpx::cuda::experimental {

    // a pool of cudaEvent_t objects.
    // Since allocation of a cuda event passes into the cuda runtime
    // it might be an expensive operation, so we pre-allocate a pool
    // of them at startup.
    HPX_CXX_CORE_EXPORT struct cuda_event_pool
    {
        static constexpr std::size_t initial_events_in_pool = 128;

        HPX_CORE_EXPORT static cuda_event_pool& get_event_pool();

        // on destruction, all objects in stack will be freed
        ~cuda_event_pool()
        {
            HPX_ASSERT_MSG(free_lists_.size() ==
                    static_cast<std::size_t>(max_number_devices_),
                "Number of CUDA event pools does not match the number of "
                "devices!");

            // this may run during static destruction after the CUDA runtime
            // has been unloaded (e.g. on Windows); a destructor must not
            // throw, and the events go away with the context anyway
            for (int device = 0; device < max_number_devices_; device++)
            {
                // a device whose events were never created has none to
                // destroy, and setting it would create a context on it
                if (!used_[device])
                    continue;

                // don't let an error left from an earlier asynchronous
                // operation stop the cleanup
                [[maybe_unused]] cudaError_t const previous_error =
                    cudaGetLastError();
                if (cudaSetDevice(device) != cudaSuccess)
                    continue;

                cudaEvent_t event;
                while (free_lists_[device].pop(event))
                {
                    [[maybe_unused]] cudaError_t const err =
                        cudaEventDestroy(event);    // ignore error
                }
            }
        }

        // Not inlined: std::call_once uses thread_local variables of the
        // standard library, and a task that was suspended between two calls
        // can continue on another worker (see #6540)
        HPX_NOINLINE bool pop(cudaEvent_t& event, int const device = 0)
        {
            HPX_ASSERT_MSG(device >= 0 && device < max_number_devices_,
                "Accessing CUDA event pool with invalid device ID!");

            // create the device's initial events on its first use
            std::call_once(init_flags_[device], [&] {
                // set first: if creating an event throws, the pool keeps
                // the events created so far, which the destructor frees
                used_[device] = true;
                with_device(device, [&] {
                    for (std::size_t i = 0; i < initial_events_in_pool; ++i)
                    {
                        add_event_to_pool(device);
                    }
                });
            });

            // pop an event off the pool, if that fails, create a new one
            while (!free_lists_[device].pop(event))
            {
                with_device(device, [&] { add_event_to_pool(device); });
            }
            return true;
        }

        inline bool push(cudaEvent_t event, int const device = 0)
        {
            HPX_ASSERT_MSG(device >= 0 && device < max_number_devices_,
                "Accessing CUDA event pool with invalid device ID!");
            return free_lists_[device].push(event);
        }

        // delete copy / move constructors
        cuda_event_pool(cuda_event_pool&&) = delete;
        cuda_event_pool& operator=(cuda_event_pool&&) = delete;
        cuda_event_pool(cuda_event_pool const&) = delete;
        cuda_event_pool& operator=(cuda_event_pool const&) = delete;

    private:
        // Private singleton constructor. A device's initial_events_in_pool
        // events are created on the device's first use (see pop): creating
        // them creates a context on the device, which costs about a tenth
        // of a second and is not needed for a device the application doesn't
        // use.
        cuda_event_pool()
          : max_number_devices_(0)
        {
            check_cuda_error(cudaGetDeviceCount(&max_number_devices_));
            HPX_ASSERT_MSG(max_number_devices_ > 0,
                "CUDA polling enabled and called, yet no CUDA device found!");
            init_flags_ = std::make_unique<std::once_flag[]>(
                static_cast<std::size_t>(max_number_devices_));
            used_ = std::make_unique<bool[]>(
                static_cast<std::size_t>(max_number_devices_));
            for (int device = 0; device < max_number_devices_; device++)
            {
                free_lists_.emplace_back(initial_events_in_pool);
            }
        }

        // Runs f with the given device set, restoring the current device
        // afterwards, also if f throws: avoids confusion about HPX switching
        // devices for the current thread.
        template <typename F>
        static void with_device(int const device, F&& f)
        {
            int original_device = -1;
            check_cuda_error(cudaGetDevice(&original_device));
            if (original_device == device)
            {
                f();
                return;
            }

            check_cuda_error(cudaSetDevice(device));
            try
            {
                f();
            }
            catch (...)
            {
                // an error here must not replace the one f reported
                [[maybe_unused]] cudaError_t const err =
                    cudaSetDevice(original_device);
                throw;
            }
            check_cuda_error(cudaSetDevice(original_device));
        }

        void add_event_to_pool(int const device)
        {
            check_cuda_error(cudaSetDevice(device));
            cudaEvent_t event;
            // Create an cuda_event to query a CUDA/CUBLAS kernel for completion.
            // Timing is disabled for performance. [1]
            //
            // [1]: CUDA Runtime API, section 5.5 cuda_event Management
            check_cuda_error(
                cudaEventCreateWithFlags(&event, cudaEventDisableTiming));
            free_lists_[device].push(event);
        }
        int max_number_devices_;

        // whether a device's initial events have been created, and whether
        // the pool has created events on the device
        std::unique_ptr<std::once_flag[]> init_flags_;
        std::unique_ptr<bool[]> used_;

        // One pool per GPU - each pool is dynamically sized and can grow if needed
        std::deque<hpx::lockfree::stack<cudaEvent_t>> free_lists_;
    };
}    // namespace hpx::cuda::experimental
