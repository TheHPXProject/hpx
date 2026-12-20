//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2011 Bryce Lelbach
//  Copyright (c) 2011 Katelyn Kufahl
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/assert.hpp>
#include <hpx/modules/serialization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iosfwd>
#include <string>
#include <vector>
#endif

namespace hpx::parcelset::policies::tcp {

    // The address of a locality as seen by the TCP parcelport: one or more
    // network addresses (IP addresses or host names) and one port.
    //
    // A locality has more than one address if its host is attached to several
    // networks and other localities may be started on any of them (say, a
    // LAN and a separate network to accelerator nodes). It then listens on
    // all interfaces and advertises all of its addresses; a locality that
    // connects to it tries them all and uses whichever answers first (see
    // connection_handler::create_connection).
    //
    // The order of the addresses is the one they were configured in. It is
    // significant: two localities are equal only if they have the same
    // addresses in the same order (and the same port).
    //
    // A default constructed locality is invalid: it has no address. Every
    // locality that is constructed from an address (or a list of them) has
    // one and is valid, whatever its port. All 65536 port numbers are
    // legitimate: 0 asks the operating system to pick one when binding, and
    // 65535 is an ephemeral port the operating system may hand out (it is the
    // top of the default ephemeral range on macOS and BSD, for instance).
    class locality
    {
    public:
        locality() noexcept = default;

        // 'addr' is a single address or a comma separated list of addresses
        // (see hpx::util::split_address_list). The locality is valid also if
        // 'addr' is empty, which stands for this host.
        HPX_EXPORT locality(std::string const& addr, std::uint16_t port);

        // 'addrs' must not be empty (a locality without an address is the
        // invalid one, see above)
        locality(std::vector<std::string> addrs, std::uint16_t port) noexcept
          : addresses_(HPX_MOVE(addrs))
          , port_(port)
        {
            HPX_ASSERT(!addresses_.empty());
        }

        // The first (preferred) address. This is the only address of a
        // locality that was given a single one.
        HPX_EXPORT std::string const& address() const noexcept;

        // All addresses of this locality, in the order they were configured.
        std::vector<std::string> const& addresses() const noexcept
        {
            return addresses_;
        }

        // Whether this locality has more than one address.
        bool has_multiple_addresses() const noexcept
        {
            return addresses_.size() > 1;
        }

        // The addresses as a comma separated list, the format of the
        // configuration entries hpx.parcel.address and hpx.agas.address.
        HPX_EXPORT std::string address_list() const;

        // Whether the given IP address is one of the addresses of this
        // locality. Entries that are not IP addresses (host names) are
        // compared as given.
        HPX_EXPORT bool has_address(std::string const& ip_address) const;

        std::uint16_t port() const noexcept
        {
            return port_;
        }

        static constexpr char const* type() noexcept
        {
            return "tcp";
        }

        // Whether this locality can be connected to: whether it has an
        // address. The port doesn't tell, any port number may be in use.
        explicit operator bool() const noexcept
        {
            return !addresses_.empty();
        }

        // The serialized form is the list of addresses followed by the port.
        // (Before localities could have more than one address, it was a single
        // string: localities built with different versions of HPX can't talk
        // to each other.)
        HPX_EXPORT void save(serialization::output_archive& ar) const;
        HPX_EXPORT void load(serialization::input_archive& ar);

    private:
        friend bool operator==(
            locality const& lhs, locality const& rhs) noexcept
        {
            return lhs.port_ == rhs.port_ && lhs.addresses_ == rhs.addresses_;
        }

        // This is the key of the connection cache and of the other maps
        // indexed by destination. A single address compares as a single
        // string did before (the vectors compare lexicographically).
        friend bool operator<(locality const& lhs, locality const& rhs) noexcept
        {
            return lhs.addresses_ < rhs.addresses_ ||
                (lhs.addresses_ == rhs.addresses_ && lhs.port_ < rhs.port_);
        }

        // prints "address:port", or "address1,address2:port" for a locality
        // with several addresses
        friend HPX_EXPORT std::ostream& operator<<(
            std::ostream& os, locality const& loc) noexcept;

        std::vector<std::string> addresses_;
        std::uint16_t port_ = 0;
    };
}    // namespace hpx::parcelset::policies::tcp

#endif
