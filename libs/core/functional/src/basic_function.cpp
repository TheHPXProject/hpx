//  Copyright (c) 2011 Thomas Heller
//  Copyright (c) 2013-2026 Hartmut Kaiser
//  Copyright (c) 2014-2019 Agustin Berge
//  Copyright (c) 2017 Google
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/assert.hpp>
#include <hpx/functional/detail/basic_function.hpp>
#include <hpx/functional/detail/empty_function.hpp>
#include <hpx/functional/detail/vtable/function_vtable.hpp>
#include <hpx/functional/detail/vtable/vtable.hpp>
#include <hpx/functional/traits/get_function_address.hpp>
#include <hpx/functional/traits/get_function_annotation.hpp>
#include <hpx/modules/tracing.hpp>

#include <cstddef>
#include <cstring>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

namespace hpx::util::detail {

    namespace {

        // Moves the target in the small buffer src to the small buffer dst
        // and destroys it in src.
        void relocate(
            function_base_vtable const* vptr, void* dst, void* src) noexcept
        {
            if (vptr->relocate != nullptr)
            {
                vptr->relocate(dst, src);
            }
            else
            {
                // the target is trivially relocatable
                std::memcpy(dst, src, function_storage_size);
            }
        }
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    function_base::function_base(
        function_base const& other, vtable const* /* empty_vtable */)
      : vptr(other.vptr)
      , object(other.object)
      , storage_init()
    {
        if (other.object != nullptr)
        {
            object = vptr->copy(storage, detail::function_storage_size,
                other.object, /*destroy*/ false);
        }
    }

    function_base::function_base(
        function_base&& other, vtable const* empty_vptr) noexcept
      : vptr(other.vptr)
      , object(other.object)
      , storage_init()
    {
        if (object == &other.storage)
        {
            detail::relocate(vptr, storage, other.storage);
            object = &storage;
        }

        other.vptr = empty_vptr;
        other.object = nullptr;
    }

    function_base::~function_base()
    {
        destroy();
    }

    void function_base::op_assign(
        function_base const& other, vtable const* empty_vtable)
    {
        if (vptr == other.vptr)
        {
            if (this != &other && object)
            {
                HPX_ASSERT(other.object != nullptr);

                // reuse object storage
                object = vptr->copy(object, static_cast<std::size_t>(-1),
                    other.object, /*destroy*/ true);
            }
        }
        else
        {
            // the function stays empty if the allocation or the copy
            // constructor throws
            reset(empty_vtable);
            if (other.object != nullptr)
            {
                object = other.vptr->copy(storage,
                    detail::function_storage_size, other.object,
                    /*destroy*/ false);
                vptr = other.vptr;
            }
        }
    }

    void function_base::op_assign(
        function_base&& other, vtable const* empty_vtable) noexcept
    {
        if (this != &other)
        {
            swap(other);
            other.reset(empty_vtable);
        }
    }

    void function_base::destroy() const noexcept
    {
        if (object != nullptr)
        {
            vptr->deallocate(object, function_storage_size, /*destroy*/ true);
        }
    }

    void function_base::reset(vtable const* empty_vptr) noexcept
    {
        destroy();
        vptr = empty_vptr;
        object = nullptr;
    }

    void function_base::swap(function_base& f) noexcept
    {
        if (this == &f)
            return;

        bool const is_local = object == &storage;
        bool const f_is_local = f.object == &f.storage;
        if (is_local && f_is_local)
        {
            // both targets are in the small buffers, exchange them through a
            // temporary buffer
            alignas(void*) unsigned char tmp[function_storage_size];
            detail::relocate(vptr, tmp, storage);
            detail::relocate(f.vptr, storage, f.storage);
            detail::relocate(vptr, f.storage, tmp);
        }
        else if (is_local)
        {
            detail::relocate(vptr, f.storage, storage);
            object = f.object;
            f.object = &f.storage;
        }
        else if (f_is_local)
        {
            detail::relocate(f.vptr, storage, f.storage);
            f.object = object;
            object = &storage;
        }
        else
        {
            std::swap(object, f.object);
        }
        std::swap(vptr, f.vptr);
    }

    std::size_t function_base::get_function_address() const
    {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        return vptr->get_function_address(object);
#else
        return 0;
#endif
    }

    hpx::tracing::annotation_handle
    function_base::get_function_annotation_tracing() const
    {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        return vptr->get_function_annotation_tracing(object);
#else
        static auto sh = hpx::tracing::create_annotation_handle("function");
        return sh;
#endif
    }

    threads::task_size function_base::get_task_size() const noexcept
    {
        // an empty function has no size
        if (empty())
            return threads::task_size::unknown;
        return vptr->get_task_size(object);
    }

    threads::thread_stacksize function_base::get_stack_size() const noexcept
    {
        // an empty function has no stack size
        if (empty())
            return threads::thread_stacksize::unknown;
        return vptr->get_stack_size(object);
    }
}    // namespace hpx::util::detail
