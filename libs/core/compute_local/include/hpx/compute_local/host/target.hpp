///////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>
#include <hpx/compute_local/host/get_targets.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::compute::host {

    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT target
    {
        struct native_handle_type
        {
            native_handle_type()
              : mask_(
                    hpx::threads::create_topology().get_machine_affinity_mask())
            {
            }

            explicit native_handle_type(hpx::threads::mask_type mask)
              : mask_(mask)
            {
            }

            hpx::threads::mask_type& get_device() noexcept
            {
                return mask_;
            }
            hpx::threads::mask_type const& get_device() const noexcept
            {
                return mask_;
            }

        private:
            friend struct target;

            hpx::threads::mask_type mask_;
        };

        // Constructs default target
        target() = default;

        // Constructs target from a given mask of processing units
        explicit target(hpx::threads::mask_type mask)
          : handle_(mask)
        {
        }

        native_handle_type& native_handle() noexcept
        {
            return handle_;
        }
        native_handle_type const& native_handle() const noexcept
        {
            return handle_;
        }

        std::pair<std::size_t, std::size_t> num_pus() const;

        static constexpr void synchronize() noexcept
        {
            // nothing to do here...
        }

        static hpx::future<void> get_future()
        {
            return hpx::make_ready_future();
        }

        static std::vector<target> get_local_targets()
        {
            return host::get_local_targets();
        }

        friend bool operator==(target const& lhs, target const& rhs)
        {
            return lhs.handle_.get_device() == rhs.handle_.get_device();
        }
        friend bool operator!=(target const& lhs, target const& rhs)
        {
            return !(lhs == rhs);
        }

    private:
        friend class hpx::serialization::access;

        void serialize(serialization::input_archive& ar, unsigned int);
        void serialize(serialization::output_archive& ar, unsigned int) const;

        native_handle_type handle_;
    };
}    // namespace hpx::compute::host

namespace hpx::traits {

    // the mask of the target's PUs
    template <>
    struct needs_preprocessing<hpx::compute::host::target> : std::false_type
    {
    };

    // target is complete here, unlike the elements the vector's own answer
    // has to allow for (get_targets returns such a vector, and the target
    // distribution policy sends one)
    template <typename Allocator>
    struct needs_preprocessing<
        std::vector<hpx::compute::host::target, Allocator>> : std::false_type
    {
    };
}    // namespace hpx::traits

#include <hpx/config/warnings_suffix.hpp>
