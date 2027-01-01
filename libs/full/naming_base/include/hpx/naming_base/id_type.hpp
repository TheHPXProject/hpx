//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file id_type.hpp
/// \page hpx::id_type
/// \headerfile hpx/modules/naming_base.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/memory.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/naming_base/gid_type.hpp>
#include <hpx/naming_base/naming_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iosfwd>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx {

    namespace naming::detail {

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_EXPORT HPX_EXPORT void intrusive_ptr_add_ref(
            id_type_impl* p) noexcept;
        HPX_CXX_EXPORT HPX_EXPORT void intrusive_ptr_release(
            id_type_impl* p) noexcept;

        HPX_CXX_EXPORT extern HPX_EXPORT void (*gid_managed_deleter)(
            id_type_impl const* p) noexcept;
        HPX_CXX_EXPORT extern HPX_EXPORT void (*gid_unmanaged_deleter)(
            id_type_impl const* p) noexcept;
    }    // namespace naming::detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT HPX_EXPORT std::ostream& operator<<(
        std::ostream& os, id_type const& id);

    ///////////////////////////////////////////////////////////////////////////
    /// Represents the globally unique identifier of an HPX component.
    HPX_CXX_EXPORT struct id_type
    {
    private:
        friend struct naming::detail::id_type_impl;

    public:
        /// Describes how the identifier's lifetime is managed.
        enum class management_type
        {
            unknown_deleter = -1,
            unmanaged = 0,             ///< unmanaged GID
            managed = 1,               ///< managed GID
            managed_move_credit = 2    ///< managed GID that will give up all
                                       ///< credits when sent
        };

        /// Orders management types by their underlying values.
        friend constexpr bool operator<(
            management_type lhs, management_type rhs) noexcept
        {
            return static_cast<int>(lhs) < static_cast<int>(rhs);
        }
        /// Compares management types by their underlying values.
        friend constexpr bool operator>(
            management_type lhs, management_type rhs) noexcept
        {
            return static_cast<int>(lhs) > static_cast<int>(rhs);
        }

        constexpr id_type() noexcept = default;

        /// Constructs an identifier from its least significant bits.
        id_type(std::uint64_t lsb_id, management_type t);
        /// Constructs an identifier from a global identifier.
        id_type(naming::gid_type const& gid, management_type t);
        /// Constructs an identifier from its most and least significant bits.
        id_type(std::uint64_t msb_id, std::uint64_t lsb_id, management_type t);

        /// Copies an identifier.
        id_type(id_type const& o) = default;
        /// Moves an identifier.
        id_type(id_type&& o) noexcept = default;

        /// Assigns a copy of an identifier.
        id_type& operator=(id_type const& o) = default;
        /// Assigns an identifier by moving it.
        id_type& operator=(id_type&& o) noexcept = default;

        // constexpr is spelled out for nvcc, which doesn't treat a destructor
        // declared as defaulted as constexpr. Without it, the predefined
        // distribution policies that hold an id_type can't be constexpr
        // variables there.
        constexpr ~id_type() = default;

        /// Returns the underlying global identifier.
        naming::gid_type& get_gid();
        /// Returns the underlying global identifier.
        naming::gid_type& get_gid() const;

        // This function is used in AGAS unit tests and application code, do not
        // remove.
        /// Returns the identifier's management type.
        management_type get_management_type() const noexcept;

        /// Increments the identifier and returns the updated value.
        id_type& operator++();
        /// Increments the underlying identifier and returns its previous value
        /// as an unmanaged identifier.
        id_type operator++(int) const;

        /// Returns whether the identifier is valid.
        explicit operator bool() const noexcept;

        // comparison is required as well
        /// Compares two identifiers for equality.
        friend HPX_EXPORT bool operator==(
            id_type const& lhs, id_type const& rhs) noexcept;
        /// Compares two identifiers for inequality.
        friend bool operator!=(id_type const& lhs, id_type const& rhs) noexcept;

        /// Orders two identifiers.
        friend HPX_EXPORT bool operator<(
            id_type const& lhs, id_type const& rhs) noexcept;
        friend bool operator<=(id_type const& lhs, id_type const& rhs) noexcept;
        friend bool operator>(id_type const& lhs, id_type const& rhs) noexcept;
        friend bool operator>=(id_type const& lhs, id_type const& rhs) noexcept;

        // access the internal parts of the gid
        /// Returns the most significant identifier bits.
        std::uint64_t get_msb() const;
        /// Sets the most significant identifier bits.
        void set_msb(std::uint64_t msb) const;

        /// Returns the least significant identifier bits.
        std::uint64_t get_lsb() const;
        /// Sets the least significant identifier bits.
        void set_lsb(std::uint64_t lsb) const;
        /// Sets the least significant identifier bits from an address.
        void set_lsb(void* lsb) const;

        // Convert this id into an unmanaged one (in-place) - Use with maximum
        // care, or better, don't use this at all.
        /// Changes this identifier to unmanaged ownership in place.
        void make_unmanaged();
        /// Returns an unmanaged identifier for the same global identifier.
        hpx::id_type make_unmanaged() const;

        /// Returns the underlying implementation pointer.
        hpx::intrusive_ptr<naming::detail::id_type_impl>& impl() noexcept
        {
            return gid_;
        }
        /// Returns the underlying implementation pointer.
        constexpr hpx::intrusive_ptr<naming::detail::id_type_impl> const& impl()
            const noexcept
        {
            return gid_;
        }

    private:
        friend HPX_EXPORT std::ostream& operator<<(
            std::ostream& os, id_type const& id);

        hpx::intrusive_ptr<naming::detail::id_type_impl> gid_;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT inline id_type const invalid_id = id_type();

    namespace lcos::detail {

        // The definition lives in the components module. Declare it before
        // future<id_type> can instantiate the primary shared-state template.
        // Exported by its definition. On Windows the declaration names the
        // import as well; elsewhere an attribute on the declaration of an
        // explicit specialization is ignored (and gcc warns about it).
        template <>
#if defined(HPX_WINDOWS)
        struct HPX_EXPORT future_data<hpx::id_type>;
#else
        struct future_data<hpx::id_type>;
#endif
    }    // namespace lcos::detail

    namespace naming {

        ///////////////////////////////////////////////////////////////////////////
        /// Returns the name of an identifier management type.
        HPX_CXX_EXPORT HPX_EXPORT char const* get_management_type_name(
            id_type::management_type m) noexcept;

        ///////////////////////////////////////////////////////////////////////
        // Handle conversion to/from locality_id
        // FIXME: these names are confusing, 'id' appears in identifiers far too
        // frequently.
        /// Returns the identifier representing the given locality number.
        HPX_CXX_EXPORT inline id_type get_id_from_locality_id(
            std::uint32_t locality_id) noexcept
        {
            return {(static_cast<std::uint64_t>(locality_id) + 1)
                    << naming::gid_type::locality_id_shift,
                0, id_type::management_type::unmanaged};
        }

        /// Extracts the locality number from an identifier.
        HPX_CXX_EXPORT inline std::uint32_t get_locality_id_from_id(
            id_type const& id) noexcept
        {
            return static_cast<std::uint32_t>(
                       id.get_msb() >> naming::gid_type::locality_id_shift) -
                1;
        }

        /// Returns the locality identifier associated with an identifier.
        HPX_CXX_EXPORT inline id_type get_locality_from_id(
            id_type const& id) noexcept
        {
            return get_id_from_locality_id(get_locality_id_from_id(id));
        }

        HPX_CXX_EXPORT inline bool is_locality(id_type const& id) noexcept
        {
            return id && is_locality(id.get_gid());
        }
    }    // namespace naming

    ///////////////////////////////////////////////////////////////////////////
    namespace naming::detail {

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_EXPORT inline void set_dont_store_in_cache(
            id_type const& id) noexcept
        {
            id.set_msb(id.get_msb() | gid_type::dont_cache_mask);
        }

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_EXPORT struct id_type_impl : gid_type
        {
        public:
            id_type_impl(id_type_impl const&) = delete;
            id_type_impl(id_type_impl&&) = delete;
            id_type_impl& operator=(id_type_impl const&) = delete;
            id_type_impl& operator=(id_type_impl&&) = delete;

        private:
            using deleter_type = void (*)(detail::id_type_impl const*) noexcept;
            static deleter_type get_deleter(
                id_type::management_type t) noexcept;

        public:
            // This is a tag type used to convey the information that the caller is
            // _not_ going to addref the future_data instance
            struct init_no_addref
            {
            };

            // called by serialization, needs to start off with a reference
            // count of zero
            id_type_impl() noexcept
              : count_(0)
            {
            }

            id_type_impl(init_no_addref, std::uint64_t lsb_id,
                id_type::management_type t) noexcept
              : gid_type(0, lsb_id)
              , count_(1)
              , type_(t)
            {
            }

            explicit id_type_impl(init_no_addref, std::uint64_t msb_id,
                std::uint64_t lsb_id, id_type::management_type t) noexcept
              : gid_type(msb_id, lsb_id)
              , count_(1)
              , type_(t)
            {
            }

            explicit id_type_impl(init_no_addref, gid_type const& gid,
                id_type::management_type t) noexcept
              : gid_type(gid)
              , count_(1)
              , type_(t)
            {
            }

            ~id_type_impl() = default;

            constexpr id_type::management_type get_management_type()
                const noexcept
            {
                return type_;
            }
            constexpr void set_management_type(
                id_type::management_type type) noexcept
            {
                type_ = type;
            }

            // custom allocator support
            static void* operator new(std::size_t size)
            {
                if (size != sizeof(id_type_impl))
                {
                    return ::operator new(size);
                }
                return alloc_.allocate(1);
            }

            static void operator delete(void* p, std::size_t size) noexcept
            {
                if (p == nullptr)
                {
                    return;
                }

                if (size != sizeof(id_type_impl))
                {
                    return ::operator delete(p);
                }

                return alloc_.deallocate(static_cast<id_type_impl*>(p), 1);
            }

        private:
            // reference counting
            friend HPX_EXPORT void intrusive_ptr_add_ref(
                id_type_impl* p) noexcept;
            friend HPX_EXPORT void intrusive_ptr_release(
                id_type_impl* p) noexcept;

            util::atomic_count count_;
            id_type::management_type type_ =
                id_type::management_type::unknown_deleter;

            static util::internal_allocator<id_type_impl> alloc_;
        };
    }    // namespace naming::detail

    ///////////////////////////////////////////////////////////////////////////
    // the local gid is actually just a wrapper around the real thing
    inline id_type::id_type(std::uint64_t lsb_id, management_type t)
      : gid_(new naming::detail::id_type_impl(
                 naming::detail::id_type_impl::init_no_addref{}, 0, lsb_id, t),
            false)
    {
    }

    inline id_type::id_type(naming::gid_type const& gid, management_type t)
      : gid_(new naming::detail::id_type_impl(
                 naming::detail::id_type_impl::init_no_addref{}, gid, t),
            false)
    {
        if (t == management_type::unmanaged)
        {
            naming::detail::strip_internal_bits_except_dont_cache_from_gid(
                *gid_);
        }
    }

    inline id_type::id_type(
        std::uint64_t msb_id, std::uint64_t lsb_id, management_type t)
      : gid_(new naming::detail::id_type_impl(
                 naming::detail::id_type_impl::init_no_addref{}, msb_id, lsb_id,
                 t),
            false)
    {
        if (t == management_type::unmanaged)
        {
            naming::detail::strip_internal_bits_except_dont_cache_from_gid(
                *gid_);
        }
    }

    inline naming::gid_type& id_type::get_gid()
    {
        return *gid_;
    }
    inline naming::gid_type& id_type::get_gid() const
    {
        return *gid_;
    }

    // This function is used in AGAS unit tests and application code, do not
    // remove.
    inline id_type::management_type id_type::get_management_type()
        const noexcept
    {
        return gid_ ? gid_->get_management_type() :
                      management_type::unknown_deleter;
    }

    inline id_type::operator bool() const noexcept
    {
        return gid_ && *gid_;
    }

    // comparison is required as well
    /// Compares two identifiers for inequality.
    HPX_CXX_EXPORT inline bool operator!=(
        id_type const& lhs, id_type const& rhs) noexcept
    {
        return !(lhs == rhs);
    }

    /// Compares two identifiers using their ordering.
    HPX_CXX_EXPORT inline bool operator<=(
        id_type const& lhs, id_type const& rhs) noexcept
    {
        // Deduced from <.
        return !(rhs < lhs);
    }

    /// Compares two identifiers using their ordering.
    HPX_CXX_EXPORT inline bool operator>(
        id_type const& lhs, id_type const& rhs) noexcept
    {
        // Deduced from <.
        return rhs < lhs;
    }

    HPX_CXX_EXPORT inline bool operator>=(
        id_type const& lhs, id_type const& rhs) noexcept
    {
        // Deduced from <.
        return !(lhs < rhs);
    }

    // access the internal parts of the gid
    inline std::uint64_t id_type::get_msb() const
    {
        return gid_->get_msb();
    }
    inline void id_type::set_msb(std::uint64_t msb) const
    {
        gid_->set_msb(msb);
    }

    inline std::uint64_t id_type::get_lsb() const
    {
        return gid_->get_lsb();
    }
    inline void id_type::set_lsb(std::uint64_t lsb) const
    {
        gid_->set_lsb(lsb);
    }
    inline void id_type::set_lsb(void* lsb) const
    {
        gid_->set_lsb(lsb);
    }

    inline void id_type::make_unmanaged()
    {
        gid_->set_management_type(management_type::unmanaged);
    }

    inline hpx::id_type id_type::make_unmanaged() const
    {
        return {*impl(), management_type::unmanaged};
    }
}    // namespace hpx

///////////////////////////////////////////////////////////////////////////////
namespace hpx::traits {

    template <>
    struct get_remote_result<hpx::id_type, naming::gid_type>
    {
        HPX_EXPORT static hpx::id_type call(naming::gid_type const& rhs);
    };

    template <>
    struct promise_local_result<naming::gid_type>
    {
        using type = hpx::id_type;
    };

    // we need to specialize this template to allow for automatic conversion of
    // the vector<naming::gid_type> to a vector<hpx::id_type>
    template <>
    struct get_remote_result<std::vector<hpx::id_type>,
        std::vector<naming::gid_type>>
    {
        HPX_EXPORT static std::vector<hpx::id_type> call(
            std::vector<naming::gid_type> const& rhs);
    };

    template <>
    struct promise_local_result<std::vector<naming::gid_type>>
    {
        using type = std::vector<hpx::id_type>;
    };

    // hpx::async<&f>(id, ...) runs f on id, as an action, and not locally
    template <>
    struct is_remote_target<hpx::id_type> : std::true_type
    {
    };
}    // namespace hpx::traits

///////////////////////////////////////////////////////////////////////////////
namespace hpx::traits {

    // An id_type may need the preprocessing pass (a managed one splits its
    // credit there, one that moves its credit can't be saved in a single
    // pass), an unmanaged one never does: it is saved as it is.
    template <>
    struct needs_preprocessing<hpx::id_type> : std::true_type
    {
        static bool call(hpx::id_type const& id) noexcept
        {
            return id &&
                id.get_management_type() !=
                hpx::id_type::management_type::unmanaged;
        }
    };
}    // namespace hpx::traits

///////////////////////////////////////////////////////////////////////////////
namespace std {

    // specialize std::hash for hpx::id_type
    template <>
    struct hash<::hpx::id_type>
    {
        std::size_t operator()(::hpx::id_type const& id) const noexcept
        {
            return id ? hash<::hpx::naming::gid_type>()(id.get_gid()) : 0;
        }
    };
}    // namespace std

#include <hpx/config/warnings_suffix.hpp>
