//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2013-2014 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/modules/asio.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/util.hpp>

#include <hpx/asio/asio_util.hpp>
#include <hpx/asio/tcp_util.hpp>
#include <hpx/parcelport_tcp/locality.hpp>

#include <asio/ip/tcp.hpp>

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

namespace hpx::parcelset::policies::tcp {

    locality::locality(std::string const& addr, std::uint16_t port)
      : port_(port)
    {
        // A single address is kept as given (also if it is empty, which
        // stands for this host, see hpx::util::connect_begin). A list is split
        // into its entries.
        if (addr.find(',') == std::string::npos)
        {
            addresses_.push_back(addr);
        }
        else
        {
            addresses_ = hpx::util::split_address_list(addr);

            // A list without any entry (just commas and blanks) names no
            // host, like an empty address: it stands for this host, as a
            // single empty address (see hpx::util::connect_begin). The
            // literal string would not resolve to anything. A locality
            // constructed from an address always has one, see operator bool.
            if (addresses_.empty())
            {
                addresses_.emplace_back();
            }
        }
    }

    std::string const& locality::address() const noexcept
    {
        // a default constructed (invalid) locality has no address at all
        static std::string const no_address;
        return addresses_.empty() ? no_address : addresses_.front();
    }

    std::string locality::address_list() const
    {
        return hpx::util::join_address_list(addresses_);
    }

    bool locality::has_address(std::string const& ip_address) const
    {
        // Compare IP addresses in their canonical form ("::1" and "0::1" are
        // the same). cleanup_ip_address throws for anything that is not an IP
        // address, so it is used only for entries that are one.
        ::asio::ip::tcp::endpoint ep;
        bool const is_ip = hpx::util::get_endpoint(ip_address, 0, ep);
        std::string const cleaned =
            is_ip ? hpx::util::cleanup_ip_address(ip_address) : ip_address;

        for (std::string const& address : addresses_)
        {
            if (is_ip && hpx::util::get_endpoint(address, 0, ep))
            {
                if (hpx::util::cleanup_ip_address(address) == cleaned)
                    return true;
            }
            else if (address == ip_address)
            {
                return true;
            }
        }
        return false;
    }

    void locality::save(serialization::output_archive& ar) const
    {
        ar << addresses_;
        ar << port_;
    }

    void locality::load(serialization::input_archive& ar)
    {
        ar >> addresses_;
        ar >> port_;
    }

    std::ostream& operator<<(std::ostream& os, locality const& loc) noexcept
    {
        hpx::util::ios_flags_saver ifs(os);
        os << loc.address_list() << ":" << loc.port_;
        return os;
    }
}    // namespace hpx::parcelset::policies::tcp

#endif
