//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_DEBUG)

#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/parcelset/detail/startup_failure_injection.hpp>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <string>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace hpx::parcelset::detail {
    namespace {
        void marker(char const* text) noexcept
        {
            std::fputs(text, stderr);
            std::fputc('\n', stderr);
            std::fflush(stderr);
        }

        // Not inlined, and with a fence: a task that was suspended can
        // continue on another worker, and has to use that one's (see #6540)
        HPX_NOINLINE bool& thread_local_in_flight() noexcept
        {
            HPX_COMPILER_FENCE;
            static thread_local bool in_flight = false;
            return in_flight;
        }

        std::atomic<int> g_mode{-1};    // -1 unknown, 0 off, 1 on
        std::atomic<bool> g_fired{false};
        std::atomic<bool> g_injection_has_fired{false};
    }    // namespace

    void reset_startup_failure_injection() noexcept
    {
        g_mode.store(-1, std::memory_order_relaxed);
        g_fired.store(false, std::memory_order_relaxed);
        g_injection_has_fired.store(false, std::memory_order_relaxed);
    }

    bool inject_decode_error_should_fire(
        std::size_t const parcel_count) noexcept
    {
        try
        {
            hpx::runtime* rt = hpx::get_runtime_ptr();
            if (rt == nullptr)
            {
                // never cache "off" before the runtime exists
                return false;
            }

            int m = g_mode.load(std::memory_order_relaxed);
            if (m < 0)
            {
                std::string const v = hpx::get_config_entry(
                    "hpx.startup.inject_decode_error", "0");
                m = (v == "1") ? 1 : 0;
                g_mode.store(m, std::memory_order_relaxed);
            }
            if (m == 0)
            {
                return false;
            }

            if (rt->get_state() >= hpx::state::running)
            {
                return false;
            }

            // Same value agas uses for bootstrap vs hosted (may throw).
            if (rt->get_config().get_agas_service_mode() !=
                hpx::agas::service_mode::bootstrap)
            {
                return false;
            }

            bool expected = false;
            if (!g_fired.compare_exchange_strong(expected, true))
            {
                return false;
            }

            g_injection_has_fired.store(true, std::memory_order_relaxed);
            marker("HPX_INJECT: armed");

            bool const stopping = hpx::is_stopped_or_shutting_down();
            int pid = 0;
#if defined(__unix__) || defined(__APPLE__)
            pid = static_cast<int>(::getpid());
#endif
            char buf[256];
            std::snprintf(buf, sizeof(buf),
                "HPX_INJECT: fired thread=io pid=%d state=%d stopping=%d "
                "parcel_count=%zu",
                pid, static_cast<int>(rt->get_state()), stopping ? 1 : 0,
                parcel_count);
            marker(buf);

            thread_local_in_flight() = true;
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    void injection_report_returned() noexcept
    {
        if (thread_local_in_flight())
        {
            thread_local_in_flight() = false;
            marker("HPX_INJECT: report_error returned");
        }
    }

    bool injection_has_fired() noexcept
    {
        return g_injection_has_fired.load(std::memory_order_relaxed);
    }
}    // namespace hpx::parcelset::detail

#endif    // HPX_DEBUG
