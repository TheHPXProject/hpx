//  Copyright (c) 2016-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/threading_base/threading_base_fwd.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iosfwd>
#include <string>
#include <type_traits>
#include <utility>
#endif

namespace hpx::detail {

    HPX_CORE_EXPORT char const* store_function_annotation(std::string name);
}    // namespace hpx::detail

namespace hpx::threads {

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    namespace detail {

        HPX_CXX_CORE_EXPORT class atomic_thread_description;
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct thread_description
    {
    public:
        enum class data_type : std::uint8_t
        {
            description = 0,
            address = 1
        };

    private:
        struct data
        {
            union
            {
                char const* desc_;    //-V117
                std::size_t addr_;    //-V117
            };
            data_type type_;

            constexpr data() noexcept
              : desc_(nullptr)
              , type_(data_type::description)
            {
            }
            explicit constexpr data(char const* str) noexcept
              : desc_(str)
              , type_(data_type::description)
            {
            }
        };

        data data_;
        hpx::tracing::annotation_handle desc_tracing_{};

        friend class detail::atomic_thread_description;

        void init_from_alternative_name(char const* altname);

    public:
        constexpr thread_description() noexcept
          : data_("<unknown>")
        {
        }

        constexpr thread_description(char const* desc) noexcept
          : data_(desc ? desc : "<unknown>")
        {
        }

        explicit thread_description(std::string desc)
          : data_(hpx::detail::store_function_annotation(HPX_MOVE(desc)))
        {
        }

        thread_description(
            char const* desc, hpx::tracing::annotation_handle sh) noexcept
          : data_(desc ? desc : "<unknown>")
          , desc_tracing_(HPX_MOVE(sh))
        {
        }

        thread_description(std::string desc, hpx::tracing::annotation_handle sh)
          : data_(hpx::detail::store_function_annotation(HPX_MOVE(desc)))
          , desc_tracing_(HPX_MOVE(sh))
        {
        }

        // The priority of description is name, altname, address
        template <typename F,
            typename =
                std::enable_if_t<!std::is_same_v<F, thread_description> &&
                    !traits::is_action_v<F>>>
        explicit thread_description(
            F const& f, char const* altname = nullptr) noexcept
        {
            bool has_tracing_name = false;
            // If a name exists, use it, not the altname.
            if (char const* name = traits::get_function_annotation<F>::call(f);
                name != nullptr)    // -V547
            {
                altname = name;
                desc_tracing_ =
                    traits::get_function_annotation_tracing<F>::call(f);
                has_tracing_name = true;
            }

#if defined(HPX_HAVE_THREAD_DESCRIPTION_FULL)
            if (altname != nullptr)
            {
                data_.desc_ = altname;
            }
            else
            {
                data_.type_ = data_type::address;
                data_.addr_ = traits::get_function_address<F>::call(f);
            }
#else
            init_from_alternative_name(altname);
#endif

            if (data_.type_ == data_type::description && !has_tracing_name)
            {
                desc_tracing_ =
                    hpx::tracing::create_annotation_handle(get_description());
            }
        }

        template <typename Action,
            typename = std::enable_if_t<traits::is_action_v<Action>>>
        explicit thread_description(
            Action, char const* /* altname */ = nullptr) noexcept
          : data_(hpx::actions::detail::get_action_name<Action>())
          , desc_tracing_(
                hpx::actions::detail::get_action_name_tracing<Action>())
        {
        }

        [[nodiscard]] constexpr data_type kind() const noexcept
        {
            return data_.type_;
        }

        [[nodiscard]] constexpr char const* get_description() const noexcept
        {
            HPX_ASSERT(data_.type_ == data_type::description);
            return data_.desc_;
        }

        [[nodiscard]] hpx::tracing::annotation_handle get_description_tracing()
            const noexcept
        {
            HPX_ASSERT(data_.type_ == data_type::description);
            return desc_tracing_;
        }

        [[nodiscard]] constexpr std::size_t get_address() const noexcept
        {
            HPX_ASSERT(data_.type_ == data_type::address);
            return data_.addr_;
        }

        [[nodiscard]] explicit constexpr operator bool() const noexcept
        {
            return valid();
        }

        [[nodiscard]] constexpr bool valid() const noexcept
        {
            if (data_.type_ == data_type::description)
                return nullptr != data_.desc_;

            HPX_ASSERT(data_.type_ == data_type::address);
            return 0 != data_.addr_;
        }
    };
#else
    ///////////////////////////////////////////////////////////////////////////
    /// Placeholder thread description used when descriptions are disabled.
    HPX_CXX_CORE_EXPORT struct thread_description
    {
    public:
        /// Identifies whether a description contains text or an address.
        enum class data_type : std::uint8_t
        {
            description = 0,
            address = 1
        };

    private:
        // expose for ABI compatibility reasons
        void init_from_alternative_name(char const* altname);

    public:
        thread_description() noexcept = default;

        /// Constructs a placeholder, ignoring the supplied description.
        constexpr thread_description(char const* /*desc*/) noexcept {}
        /// Constructs a placeholder, ignoring the supplied description.
        constexpr explicit thread_description(
            std::string const& /*desc*/) noexcept
        {
        }

        /// Constructs a placeholder, ignoring the callable and alternate name.
        template <typename F,
            typename =
                std::enable_if_t<!std::is_same_v<F, thread_description> &&
                    !traits::is_action_v<F>>>
        explicit constexpr thread_description(
            F const& /*f*/, char const* /*altname*/ = nullptr) noexcept
        {
        }

        /// Constructs a placeholder, ignoring the action and alternative name.
        template <typename Action,
            typename = std::enable_if_t<traits::is_action_v<Action>>>
        explicit constexpr thread_description(
            Action, char const* /*altname*/ = nullptr) noexcept
        {
        }

        /// Returns the placeholder's description kind.
        [[nodiscard]] static constexpr data_type kind() noexcept
        {
            return data_type::description;
        }

        /// Returns the placeholder description, "\<unknown\>".
        [[nodiscard]] static constexpr char const* get_description() noexcept
        {
            return "<unknown>";
        }

        /// Returns zero because this placeholder stores no address.
        [[nodiscard]] static constexpr std::size_t get_address() noexcept
        {
            return 0;
        }

        /// Returns whether this placeholder is valid, which is always true.
        [[nodiscard]] explicit constexpr operator bool() const noexcept
        {
            return valid();
        }

        /// Returns true for the placeholder description.
        [[nodiscard]] static constexpr bool valid() noexcept
        {
            return true;
        }
    };
#endif

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::ostream& operator<<(
        std::ostream&, thread_description const&);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string as_string(
        thread_description const& desc);

    namespace detail {

        // With HPX_HAVE_THREAD_DESCRIPTION_FULL an unnamed task is described
        // by its function's address, which get_description() would return as
        // a string. Code that needs a name gets fallback instead.
        HPX_CXX_CORE_EXPORT constexpr char const* get_description_or(
            thread_description const& desc,
            [[maybe_unused]] char const* fallback) noexcept
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION_FULL)
            if (desc.kind() == thread_description::data_type::address)
                return fallback;
#endif
            return desc.get_description();
        }
    }    // namespace detail
}    // namespace hpx::threads

namespace hpx::threads {
    ///////////////////////////////////////////////////////////////////////////
    /// The function get_thread_description is part of the thread related API
    /// allows to query the description of one of the threads known to the
    /// thread-manager.
    ///
    /// \param id         [in] The thread id of the thread being queried.
    /// \param ec         [in,out] this represents the error status on exit,
    ///                   if this is pre-initialized to \a hpx#throws
    ///                   the function will throw on error instead.
    ///
    /// \returns          This function returns the description of the
    ///                   thread referenced by the \a id parameter. If the
    ///                   thread is not known to the thread-manager the return
    ///                   value will be the string "<unknown>".
    ///
    /// \note             As long as \a ec is not pre-initialized to
    ///                   \a hpx#throws this function doesn't
    ///                   throw but returns the result code using the
    ///                   parameter \a ec. Otherwise it throws an instance
    ///                   of hpx#exception.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT threads::thread_description
    get_thread_description(thread_id_type const& id, error_code& ec = throws);

    /// The functions set_thread_description and set_thread_lco_description
    /// change the description of a thread and return the one it had before.
    ///
    /// \note             The descriptions are read without a lock: only the
    ///                   thread referenced by \a id may change them while it
    ///                   runs (for instance with \a hpx::threads::get_self_id()).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT threads::thread_description
    set_thread_description(thread_id_type const& id,
        threads::thread_description const& desc = threads::thread_description(),
        error_code& ec = throws);

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT threads::thread_description
    get_thread_lco_description(
        thread_id_type const& id, error_code& ec = throws);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT threads::thread_description
    set_thread_lco_description(thread_id_type const& id,
        threads::thread_description const& desc = threads::thread_description(),
        error_code& ec = throws);
}    // namespace hpx::threads

namespace hpx::util {

    using thread_description HPX_DEPRECATED_V(1, 9,
        "hpx::util::thread_description is deprecated, use "
        "hpx::threads::thread_description instead") =
        hpx::threads::thread_description;
}
