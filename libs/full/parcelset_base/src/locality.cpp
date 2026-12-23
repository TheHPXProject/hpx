//  Copyright (c)      2014 Thomas Heller
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/parcelset_base/locality.hpp>
#include <hpx/parcelset_base/locality_interface.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#if defined(HPX_WINDOWS)
#include <windows.h>
#else
#include <unistd.h>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parcelset {

    namespace {

        // FNV-1a: the same value in every process, unlike std::hash
        std::uint64_t fnv1a(std::uint64_t h, std::string_view const text)
        {
            for (char const c : text)
            {
                h ^= static_cast<unsigned char>(c);
                h *= 0x100000001b3ULL;
            }
            return h;
        }

        std::string host_name()
        {
#if defined(HPX_WINDOWS)
            char name[MAX_COMPUTERNAME_LENGTH + 1] = {};
            DWORD size = sizeof(name);
            if (GetComputerNameA(name, &size))
                return std::string(name, size);
            return {};
#else
            char name[256] = {};
            if (gethostname(name, sizeof(name) - 1) == 0)
                return name;
            return {};
#endif
        }

        // the kernel's boot id tells virtual machines with the same host
        // name apart; all processes on one kernel share it, also those in
        // different containers (which then count as one node if they have
        // the same host name, as they can share memory)
        std::string boot_id()
        {
#if defined(HPX_WINDOWS)
            return {};
#else
            std::ifstream in("/proc/sys/kernel/random/boot_id");
            std::string id;
            std::getline(in, id);
            return id;
#endif
        }
    }    // namespace

    std::uint64_t this_node_identity()
    {
        static std::uint64_t const identity = [] {
            std::uint64_t h = fnv1a(0xcbf29ce484222325ULL, host_name());
            h = fnv1a(h, "/");
            h = fnv1a(h, boot_id());
            return h == 0 ? 1 : h;
        }();
        return identity;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The endpoint of a parcelport that is not active in this process, received
    // from a locality where it is. This process can't send to it, but has to
    // keep it and to pass it on unchanged: the localities ask AGAS for the
    // endpoints of each other, and those may well have this parcelport.
    class locality::inactive_impl final : public locality::impl_base
    {
    public:
        inactive_impl(std::string type, std::vector<char> data) noexcept
          : type_(HPX_MOVE(type))
          , data_(HPX_MOVE(data))
        {
        }

        bool equal(impl_base const& rhs) const override
        {
            auto const* other = dynamic_cast<inactive_impl const*>(&rhs);
            return other != nullptr && type_ == other->type_ &&
                data_ == other->data_;
        }

        // Ordered as impl<Impl>::less_than() orders: by the names of the
        // types, then the endpoint of an active parcelport before an inactive
        // one of the same name, then by the data.
        bool less_than(impl_base const& rhs) const override
        {
            auto const* other = dynamic_cast<inactive_impl const*>(&rhs);
            if (other == nullptr)
            {
                // the names, not their addresses (see impl_base::same_type())
                return std::strcmp(type(), rhs.type()) < 0;
            }
            return std::tie(type_, data_) <
                std::tie(other->type_, other->data_);
        }

        bool valid() const override
        {
            return true;
        }

        bool inactive() const noexcept override
        {
            return true;
        }

        char const* type() const override
        {
            return type_.c_str();
        }

        std::ostream& print(std::ostream& os) const override
        {
            return os << "<inactive>";
        }

        void save(serialization::output_archive&) const override
        {
            HPX_ASSERT_MSG(false, "the data is written by locality::save");
        }

        void load(serialization::input_archive&) override
        {
            HPX_ASSERT_MSG(false, "the data is read by locality::load");
        }

        impl_base* clone() const override
        {
            return new inactive_impl(*this);
        }

        impl_base* move() override
        {
            return new inactive_impl(HPX_MOVE(*this));
        }

        std::vector<char> const& data() const noexcept
        {
            return data_;
        }

    private:
        std::string type_;
        std::vector<char> data_;
    };

    ///////////////////////////////////////////////////////////////////////////
    locality::locality(locality const& other)
      : impl_(other.impl_ ? other.impl_->clone() : nullptr)
      , capabilities_(other.capabilities_)
    {
    }

    locality::locality(locality&& other) noexcept
      : impl_(other.impl_ ? other.impl_->move() : nullptr)
      , capabilities_(HPX_MOVE(other.capabilities_))
    {
    }

    locality& locality::operator=(locality const& other)
    {
        if (this != &other)
        {
            if (other.impl_)
            {
                impl_.reset(other.impl_->clone());
            }
            else
            {
                impl_.reset();
            }
            capabilities_ = other.capabilities_;
        }
        return *this;
    }

    locality& locality::operator=(locality&& other) noexcept
    {
        if (this != &other)
        {
            if (other.impl_)
            {
                impl_.reset(other.impl_->move());
            }
            else
            {
                impl_.reset();
            }
            capabilities_ = HPX_MOVE(other.capabilities_);
        }
        return *this;
    }

    ///////////////////////////////////////////////////////////////////////////
    bool operator==(locality const& lhs, locality const& rhs)
    {
        if (lhs.impl_ == rhs.impl_)
            return true;
        if (!lhs.impl_ || !rhs.impl_)
            return false;
        return lhs.impl_->equal(*rhs.impl_);
    }

    bool operator!=(locality const& lhs, locality const& rhs)
    {
        return !(lhs == rhs);
    }

    bool operator<(locality const& lhs, locality const& rhs)
    {
        if (lhs.impl_ == rhs.impl_)
            return false;
        if (!lhs.impl_ || !rhs.impl_)
            return false;
        return lhs.impl_->less_than(*rhs.impl_);
    }

    bool operator>(locality const& lhs, locality const& rhs)
    {
        if (lhs.impl_ == rhs.impl_)
            return false;
        if (!lhs.impl_ || !rhs.impl_)
            return false;
        return !(lhs < rhs) && lhs != rhs;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::ostream& operator<<(std::ostream& os, locality const& l)
    {
        if (!l.impl_)
            return os;
        return l.impl_->print(os);
    }

#if defined(HPX_HAVE_NETWORKING)
    namespace {

        // The bytes of an endpoint are always copied into the archive: those
        // written by locality::save don't live long enough to be referred to
        // by a zero-copy chunk.
        void save_endpoint(
            serialization::output_archive& ar, std::vector<char> const& data)
        {
            ar << static_cast<std::uint64_t>(data.size());
            ar.save_binary(serialization::detail::fundamental_types::none,
                data.data(), data.size());
        }

        std::vector<char> load_endpoint(serialization::input_archive& ar)
        {
            std::uint64_t size = 0;
            ar >> size;

            std::vector<char> data(static_cast<std::size_t>(size));
            ar.load_binary(serialization::detail::fundamental_types::none,
                data.data(), data.size());
            return data;
        }

        // the endpoint is written with the byte order of the archive it is
        // embedded in
        std::uint32_t endian_flags(
            serialization::output_archive const& ar) noexcept
        {
            std::uint32_t flags = 0;
            if (ar.endian_big())
                flags = flags | serialization::archive_flags::endian_big;
            if (ar.endian_little())
                flags = flags | serialization::archive_flags::endian_little;
            return flags;
        }
    }    // namespace
#endif

    ///////////////////////////////////////////////////////////////////////////
    void locality::save(
        [[maybe_unused]] serialization::output_archive& ar, unsigned int) const
    {
#if defined(HPX_HAVE_NETWORKING)
        std::string const t = type();
        ar << t;
        if (t.empty())
        {
            return;
        }

        // The endpoint travels as a block of bytes of known size: a receiver
        // where this parcelport is not active can't interpret it.
        if (auto const* inactive =
                dynamic_cast<inactive_impl const*>(impl_.get()))
        {
            save_endpoint(ar, inactive->data());
        }
        else
        {
            std::vector<char> data;
            {
                serialization::output_archive endpoint(data, endian_flags(ar));
                impl_->save(endpoint);
            }
            save_endpoint(ar, data);
        }
        ar << capabilities_;
#else
        HPX_THROW_EXCEPTION(hpx::error::invalid_status, "locality::save",
            "this shouldn't be called if networking is disabled");
#endif
    }

    void locality::load(
        [[maybe_unused]] serialization::input_archive& ar, unsigned int)
    {
#if defined(HPX_HAVE_NETWORKING)
        std::string t;
        ar >> t;
        if (t.empty())
        {
            return;
        }

        std::vector<char> data = load_endpoint(ar);

        impl_ = HPX_MOVE(create_locality(t).impl_);
        if (impl_)
        {
            serialization::input_archive endpoint(data, data.size());
            impl_->load(endpoint);
            HPX_ASSERT(impl_->valid());
        }
        else
        {
            impl_ =
                std::make_unique<inactive_impl>(HPX_MOVE(t), HPX_MOVE(data));
        }
        ar >> capabilities_;
#else
        HPX_THROW_EXCEPTION(hpx::error::invalid_status, "locality::load",
            "this shouldn't be called if networking is disabled");
#endif
    }

    std::ostream& operator<<(std::ostream& os, endpoints_type const& endpoints)
    {
        hpx::util::ios_flags_saver ifs(os);
        os << "[ ";
        for (endpoints_type::value_type const& loc : endpoints)
        {
            os << "(" << loc.first << ":" << loc.second << ") ";
        }
        os << "]";

        return os;
    }
}    // namespace hpx::parcelset
