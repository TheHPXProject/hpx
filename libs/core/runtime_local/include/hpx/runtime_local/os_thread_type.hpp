//  Copyright (c) 2020-2024 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <thread>
#endif

namespace hpx::runtime_local {

    ///////////////////////////////////////////////////////////////////////////
    /// Types of kernel threads registered with the runtime
    HPX_CXX_CORE_EXPORT enum class os_thread_type : std::uint8_t {
        unknown = static_cast<std::uint8_t>(-1),
        main_thread = 0,      ///< kernel thread represents main thread
        worker_thread = 1,    ///< kernel thread is used to schedule HPX threads
        io_thread = 2,        ///< kernel thread can be used for IO operations
        timer_thread = 3,     ///< kernel is used by timer operations
        parcel_thread = 4,    ///< kernel is used by networking operations
        custom_thread = 5     ///< kernel is registered by the application
    };

    /// Return a human-readable name representing one of the kernel thread types
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string get_os_thread_type_name(
        os_thread_type type);

    ///////////////////////////////////////////////////////////////////////////
    /// Registration data for kernel threads that is maintained by the runtime
    /// internally
    HPX_CXX_CORE_EXPORT struct os_thread_data
    {
        std::string label_;     ///< name used for thread registration
        std::thread::id id_;    ///< thread id of corresponding kernel thread
        std::uint64_t native_handle_;    ///< the threads native handle
        os_thread_type type_;            ///< HPX thread type
    };
}    // namespace hpx::runtime_local

///////////////////////////////////////////////////////////////////////////////
// These functions are officially part of the API
namespace hpx {

    HPX_CXX_CORE_EXPORT using runtime_local::os_thread_data;
    HPX_CXX_CORE_EXPORT using runtime_local::os_thread_type;

    HPX_CXX_CORE_EXPORT using runtime_local::get_os_thread_type_name;
}    // namespace hpx
