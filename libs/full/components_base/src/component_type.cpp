//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/components_base/agas_interface.hpp>
#include <hpx/components_base/component_type.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/static_reinit.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::components {

    namespace detail {

        struct component_database
        {
            struct component_entry
            {
                component_entry() noexcept
                  : enabled_(false)
                  , instance_count_(0)
                  , deleter_(nullptr)
                  , saver_(nullptr)
                  , loader_(nullptr)
                {
                }

                // note, this is done to be able to put the entry into the map.
                // a component_entry should not be moved otherwise, but this
                // saves us a dynamic allocation
                component_entry(component_entry&&) noexcept
                  : enabled_(false)
                  , instance_count_(0)
                  , deleter_(nullptr)
                  , saver_(nullptr)
                  , loader_(nullptr)
                {
                }

                component_entry& operator=(component_entry&&) noexcept = delete;

                bool enabled_;
                util::atomic_count instance_count_;
                component_pinner_type pinner_ = nullptr;
                component_deleter_type deleter_;
                component_saver_type saver_;
                component_loader_type loader_;
            };

        private:
            using mutex_type = hpx::spinlock;
            using map_type = std::map<component_type, component_entry>;

            static mutex_type& mtx()
            {
                static mutex_type mtx_;
                return mtx_;
            }

            static map_type& data()
            {
                static map_type map;
                return map;
            }

        public:
            static component_entry& get_entry(component_type type)
            {
                std::lock_guard l(mtx());
                auto& d = data();

                auto it = d.find(type);
                if (it == d.end())
                {
                    it = d.emplace(type, component_entry()).first;
                }

                return it->second;
            }

            static bool enumerate_instance_counts(
                hpx::move_only_function<bool(component_type)> const& f)
            {
                std::vector<component_type> types;

                {
                    std::lock_guard l(mtx());
                    types.reserve(data().size());

                    for (auto const& e : data())
                    {
                        types.push_back(e.first);
                    }
                }

                for (component_type t : types)
                {
                    if (!f(t))
                        return false;
                }

                return true;
            }
        };
    }    // namespace detail

    bool& enabled(component_type type)
    {
        return detail::component_database::get_entry(type).enabled_;
    }

    util::atomic_count& instance_count(component_type type)
    {
        return detail::component_database::get_entry(type).instance_count_;
    }

    component_pinner_type& pinner(component_type type)
    {
        return detail::component_database::get_entry(type).pinner_;
    }

    component_deleter_type& deleter(component_type type)
    {
        return detail::component_database::get_entry(type).deleter_;
    }

    component_saver_type& saver(component_type type)
    {
        return detail::component_database::get_entry(type).saver_;
    }

    component_loader_type& loader(component_type type)
    {
        return detail::component_database::get_entry(type).loader_;
    }

    bool enumerate_instance_counts(
        hpx::move_only_function<bool(component_type)> const& f)
    {
        return detail::component_database::enumerate_instance_counts(f);
    }

    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        // the entries in this array need to be in exactly the same sequence
        // as the values defined in the component_type enumerator
        char const* const names[] = {
            "component_runtime_support",               /*  0 */
            "component_plain_function",                /*  1 */
            "component_base_lco",                      /*  2 */
            "component_base_lco_with_value_unmanaged", /*  3 */
            "component_base_lco_with_value",           /*  4 */
            "component_latch",                         /*  5 (0x50005) */
            "component_barrier",                       /*  6 (0x60006) */
            "component_promise",                       /*  7 (0x70004) */

            "component_agas_locality_namespace",  /*  8 */
            "component_agas_primary_namespace",   /*  9 */
            "component_agas_component_namespace", /* 10 */
            "component_agas_symbol_namespace",    /* 11 */
            "component_supervision_manager",      /* 12 */
            "component_host",                     /* 13 */
        };
    }    // namespace detail

    std::string detail::encode_component_name(char const* type_name)
    {
        constexpr char hex_digits[] = "0123456789abcdef";

        std::string result;
        for (unsigned char const c : std::string_view(type_name))
        {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            {
                result += static_cast<char>(c);
            }
            else
            {
                result += '_';
                result += hex_digits[c >> 4];
                result += hex_digits[c & 0xf];
            }
        }
        return result;
    }

    // Return the string representation for a given component type id
    std::string get_component_type_name(std::int32_t type)
    {
        std::string result;

        auto const base_type = get_base_type(type);
        auto const derived_type = get_derived_type(type);

        if (type == to_int(hpx::components::component_enum_type::invalid))
        {
            result = "component_invalid";
        }
        else if (type >= 0 &&
            (type < to_int(hpx::components::component_enum_type::last)) &&
            (derived_type == 0))
        {
            result = components::detail::names[type];
        }
        else if (derived_type >= 0 &&
            derived_type < to_int(hpx::components::component_enum_type::last) &&
            (derived_type != 0))
        {
            result = components::detail::names[derived_type];
        }
        else
        {
            result = "component";
        }

#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wrestrict"
#endif
        if (type == base_type ||
            to_int(hpx::components::component_enum_type::invalid) == type)
        {
            result += "[" + std::to_string(type) + "]";
        }
        else
        {
            result += "[" + std::to_string(static_cast<int>(derived_type)) +
                "(" + std::to_string(static_cast<int>(base_type)) + ")]";
        }
#if defined(HPX_GCC_VERSION) && HPX_GCC_VERSION >= 110000
#pragma GCC diagnostic pop
#endif
        return result;
    }

    namespace detail {

        component_type get_agas_component_type(char const* name,
            char const* base_name, component_type base_type, bool enabled)
        {
            component_type type =
                to_int(hpx::components::component_enum_type::invalid);
            if (enabled)
            {
                type = agas::register_factory(agas::get_locality_id(), name);
                if (to_int(hpx::components::component_enum_type::invalid) ==
                    type)
                {
                    HPX_THROW_EXCEPTION(hpx::error::duplicate_component_id,
                        "get_agas_component_type",
                        "the component name {} is already in use", name);
                }
            }
            else
            {
                type = agas::get_component_id(name);
            }

            if (base_name)
            {
                // NOTE: This assumes that the derived component is loaded.
                if (base_type ==
                    to_int(hpx::components::component_enum_type::invalid))
                {
                    base_type = agas::get_component_id(base_name);
                }
                type = derived_component_type(type, base_type);
            }

            return type;
        }
    }    // namespace detail
}    // namespace hpx::components
