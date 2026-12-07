//  Copyright (c) 2007-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/threading_base/thread_description.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

#ifdef HPX_HAVE_APEX
#include <hpx/assert.hpp>
#include <hpx/modules/functional.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT using enable_parent_task_handler_type =
        hpx::function<bool()>;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_enable_parent_task_handler(
        enable_parent_task_handler_type f);

    namespace external_timer {

        // HPX provides a smart pointer to a data object that maintains
        // information about an hpx_thread. Any library (i.e. APEX) that wants
        // to use this callback API needs to extend this class.
        HPX_CXX_CORE_EXPORT struct task_wrapper
        {
        };

        // Enumeration of function type flags
        HPX_CXX_CORE_EXPORT enum functions_t {
            init_flag = 0,
            finalize_flag,
            register_thread_flag,
            new_task_string_flag,
            new_task_address_flag,
            update_task_string_flag,
            update_task_address_flag,
            sample_value_flag,
            send_flag,
            recv_flag,
            start_flag,
            stop_flag,
            yield_flag
        };

        // Typedefs of function pointers
        HPX_CXX_CORE_EXPORT using init_t =
            std::uint64_t(char const*, uint64_t const, uint64_t const);
        HPX_CXX_CORE_EXPORT using finalize_t = void(void);
        HPX_CXX_CORE_EXPORT using register_thread_t = void(std::string const&);
        HPX_CXX_CORE_EXPORT using new_task_string_t =
            std::shared_ptr<task_wrapper>(std::string const&, uint64_t const,
                std::shared_ptr<task_wrapper> const);
        HPX_CXX_CORE_EXPORT using new_task_address_t =
            std::shared_ptr<task_wrapper>(
                uintptr_t, uint64_t const, std::shared_ptr<task_wrapper> const);
        HPX_CXX_CORE_EXPORT using sample_value_t =
            void(std::string const&, double);
        HPX_CXX_CORE_EXPORT using send_t = void(uint64_t, uint64_t, uint64_t);
        HPX_CXX_CORE_EXPORT using recv_t =
            void(uint64_t, uint64_t, uint64_t, uint64_t);
        HPX_CXX_CORE_EXPORT using update_task_string_t =
            std::shared_ptr<task_wrapper>(
                std::shared_ptr<task_wrapper>, std::string const&);
        HPX_CXX_CORE_EXPORT using update_task_address_t =
            std::shared_ptr<task_wrapper>(
                std::shared_ptr<task_wrapper>, uintptr_t);
        HPX_CXX_CORE_EXPORT using start_t = void(std::shared_ptr<task_wrapper>);
        HPX_CXX_CORE_EXPORT using stop_t = void(std::shared_ptr<task_wrapper>);
        HPX_CXX_CORE_EXPORT using yield_t = void(std::shared_ptr<task_wrapper>);

        // Structure for compiler type-checking of function pointer assignment
        HPX_CXX_CORE_EXPORT struct registration
        {
            functions_t type;
            union
            {
                init_t* init;
                finalize_t* finalize;
                register_thread_t* register_thread;
                new_task_string_t* new_task_string;
                new_task_address_t* new_task_address;
                update_task_string_t* update_task_string;
                update_task_address_t* update_task_address;
                sample_value_t* sample_value;
                send_t* send;
                recv_t* recv;
                start_t* start;
                stop_t* stop;
                yield_t* yield;
            } record;
        };
        HPX_CXX_CORE_EXPORT using registration_t = registration;

        // The actual function pointers. Some of them need to be exported,
        // because through the miracle of chained headers they get referenced
        // outside of the HPX library.
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern init_t* init_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern finalize_t*
            finalize_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern register_thread_t*
            register_thread_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern new_task_string_t*
            new_task_string_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern new_task_address_t*
            new_task_address_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern sample_value_t*
            sample_value_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern send_t* send_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern recv_t* recv_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern update_task_string_t*
            update_task_string_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern update_task_address_t*
            update_task_address_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern start_t* start_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern stop_t* stop_function;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern yield_t* yield_function;

        // The function registration interface
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void register_external_timer(
            registration& registration_record);

        // The actual API. For all cases, check if the function pointer is null,
        // and if not null call the registered function.
        HPX_CXX_CORE_EXPORT inline std::uint64_t init(char const* thread_name,
            std::uint64_t const comm_rank, uint64_t const comm_size)
        {
            return (init_function == nullptr) ?
                0ULL :
                init_function(thread_name, comm_rank, comm_size);
        }
        HPX_CXX_CORE_EXPORT inline void finalize(void)
        {
            if (finalize_function != nullptr)
            {
                finalize_function();
            }
        }
        HPX_CXX_CORE_EXPORT inline void register_thread(std::string const& name)
        {
            if (register_thread_function != nullptr)
            {
                register_thread_function(name);
            }
        }
        HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> new_task(
            std::string const& name, uint64_t const task_id,
            std::shared_ptr<task_wrapper> const parent_task)
        {
            return (new_task_string_function == nullptr) ?
                0ULL :
                new_task_string_function(name, task_id, parent_task);
        }
        HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> new_task(
            uintptr_t address, uint64_t const task_id,
            std::shared_ptr<task_wrapper> const parent_task)
        {
            return (new_task_address_function == nullptr) ?
                0ULL :
                new_task_address_function(address, task_id, parent_task);
        }
        HPX_CXX_CORE_EXPORT inline void send(
            uint64_t tag, uint64_t size, uint64_t target)
        {
            if (send_function != nullptr)
            {
                send_function(tag, size, target);
            }
        }
        HPX_CXX_CORE_EXPORT inline void recv(uint64_t tag, uint64_t size,
            uint64_t source_rank, uint64_t source_thread)
        {
            if (recv_function != nullptr)
            {
                recv_function(tag, size, source_rank, source_thread);
            }
        }
        HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> update_task(
            std::shared_ptr<task_wrapper> wrapper, std::string const& name)
        {
            return (update_task_string_function == nullptr) ?
                0ULL :
                update_task_string_function(wrapper, name);
        }
        HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> update_task(
            std::shared_ptr<task_wrapper> wrapper, uintptr_t address)
        {
            return (update_task_address_function == nullptr) ?
                0ULL :
                update_task_address_function(wrapper, address);
        }
        HPX_CXX_CORE_EXPORT inline void start(
            std::shared_ptr<task_wrapper> task_wrapper_ptr)
        {
            if (start_function != nullptr)
            {
                start_function(task_wrapper_ptr);
            }
        }
        HPX_CXX_CORE_EXPORT inline void stop(
            std::shared_ptr<task_wrapper> task_wrapper_ptr)
        {
            if (stop_function != nullptr)
            {
                stop_function(task_wrapper_ptr);
            }
        }
        static inline void yield(std::shared_ptr<task_wrapper> task_wrapper_ptr)
        {
            if (yield_function != nullptr)
            {
                yield_function(task_wrapper_ptr);
            }
        }

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::shared_ptr<task_wrapper>
        new_task(threads::thread_description const& description,
            std::uint32_t parent_locality_id,
            threads::thread_id_type parent_task);

        HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> update_task(
            std::shared_ptr<task_wrapper> wrapper,
            threads::thread_description const& description)
        {
            if (wrapper == nullptr)
            {
                threads::thread_id_type parent_task;
                // doesn't matter which locality we use, the parent is null
                return new_task(description, 0, parent_task);
            }
            else if (description.kind() ==
                threads::thread_description::data_type::description)
            {
                // Disambiguate the call by making a temporary string object
                return update_task(
                    wrapper, std::string(description.get_description()));
            }
            else
            {
                HPX_ASSERT(description.kind() ==
                    threads::thread_description::data_type::address);
                return update_task(wrapper, description.get_address());
            }
        }

        // This is a scoped object around task scheduling to measure the time
        // spent executing hpx threads
        HPX_CXX_CORE_EXPORT struct scoped_timer
        {
            explicit scoped_timer(std::shared_ptr<task_wrapper> data_ptr)
              : stopped(false)
              , data_(data_ptr)
            {
                // APEX internal actions are not timed. Otherwise, we would end
                // up with recursive timers. So it's possible to have a null
                // task wrapper pointer here.
                if (data_ptr != nullptr)
                {
                    hpx::util::external_timer::start(data_);
                }
            }

            ~scoped_timer()
            {
                stop();
            }

            void stop()
            {
                if (!stopped)
                {
                    stopped = true;

                    // APEX internal actions are not timed. Otherwise, we would
                    // end up with recursive timers. So it's possible to have a
                    // null task wrapper pointer here.
                    if (data_ != nullptr)
                    {
                        hpx::util::external_timer::stop(data_);
                    }
                }
            }

            void yield()
            {
                if (!stopped)
                {
                    stopped = true;

                    // APEX internal actions are not timed. Otherwise, we would
                    // end up with recursive timers. So it's possible to have a
                    // null task wrapper pointer here.
                    if (data_ != nullptr)
                    {
                        hpx::util::external_timer::yield(data_);
                    }
                }
            }

            bool stopped;
            std::shared_ptr<task_wrapper> data_;
        };
    }    // namespace external_timer
}    // namespace hpx::util

#else

namespace hpx::util::external_timer {

    HPX_CXX_CORE_EXPORT struct task_wrapper
    {
    };

    HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> new_task(
        threads::thread_description const&, std::uint32_t,
        threads::thread_id_type) noexcept
    {
        return {};
    }

    HPX_CXX_CORE_EXPORT inline std::shared_ptr<task_wrapper> update_task(
        std::shared_ptr<task_wrapper>,
        threads::thread_description const&) noexcept
    {
        return {};
    }

    HPX_CXX_CORE_EXPORT struct scoped_timer
    {
        explicit scoped_timer(std::shared_ptr<task_wrapper>) noexcept {}

        ~scoped_timer() = default;

        static constexpr void stop() noexcept {}
        static constexpr void yield() noexcept {}
    };
}    // namespace hpx::util::external_timer

#endif
