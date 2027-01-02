//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpxinspect:nodeprecatedinclude:boost/system/error_code.hpp
// hpxinspect:nodeprecatedname:boost::system::error_code
// hpxinspect:nodeprecatedinclude:boost/system/system_error.hpp
// hpxinspect:nodeprecatedname:boost::system::system_error

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>

#include <hpx/asio/asio_util.hpp>
#include <hpx/asio/tcp_util.hpp>

#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/address_v6.hpp>
#include <asio/ip/host_name.hpp>
#include <asio/ip/tcp.hpp>

#if defined(HPX_WINDOWS)
#include <mstcpip.h>
// mstcpip.h defines ASSERT if it is not defined, but fails to undefine it
// again (it checks MSTCPIPDEF_ASSERT_UNDEFINED instead of
// MSTCPIP_ASSERT_UNDEFINED)
#if defined(MSTCPIP_ASSERT_UNDEFINED)
#undef ASSERT
#undef MSTCPIP_ASSERT_UNDEFINED
#endif
#else
#include <fcntl.h>
#endif

#include <cstdint>
#include <exception>
#include <string>
#include <system_error>
#include <vector>

#if defined(HPX_WINDOWS) && !defined(HPX_HAVE_STATIC_LINKING)
// Prevent asio from initializing Winsock, the object must be constructed
// before any Asio's own global objects. With MSVC, this may be accomplished
// by adding the following code to the DLL:

#if defined(HPX_MSVC_WARNING_PRAGMA)
#pragma warning(push)
#pragma warning(disable : 4073)
#endif
#pragma init_seg(lib)
::asio::detail::winsock_init<>::manual manual_winsock_init;
#if defined(HPX_MSVC_WARNING_PRAGMA)
#pragma warning(pop)
#endif
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    bool get_endpoint(std::string const& addr, std::uint16_t port,
        ::asio::ip::tcp::endpoint& ep, bool force_ipv4)
    {
        using namespace ::asio::ip;
        std::error_code ec;
#if ASIO_VERSION >= 103400
        address_v4 const addr4 =    //-V821
            make_address_v4(addr.c_str(), ec);
#else
        address_v4 const addr4 =    //-V821
            address_v4::from_string(addr.c_str(), ec);
#endif
        if (!ec)
        {    // it's an IPV4 address
            ep = tcp::endpoint(address(addr4), port);
            return true;
        }

        if (!force_ipv4)
        {
#if ASIO_VERSION >= 103400
            address_v6 const addr6 =    //-V821
                make_address_v6(addr.c_str(), ec);
#else
            address_v6 const addr6 =    //-V821
                address_v6::from_string(addr.c_str(), ec);
#endif
            if (!ec)
            {    // it's an IPV6 address
                ep = tcp::endpoint(address(addr6), port);
                return true;
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::string get_endpoint_name(::asio::ip::tcp::endpoint const& ep)
    {
        return ep.address().to_string();
    }

    ///////////////////////////////////////////////////////////////////////////
    // properly resolve a give host name to the corresponding IP address
    ::asio::ip::tcp::endpoint resolve_hostname(std::string const& hostname,
        std::uint16_t port, ::asio::io_context& io_service, bool force_ipv4)
    {
        using ::asio::ip::tcp;

        // collect errors here
        exception_list errors;

        // try to directly create an endpoint from the address
        try
        {
            tcp::endpoint ep;
            if (util::get_endpoint(hostname, port, ep))
                return ep;
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // it's not an address, try to treat it as a host name
        try
        {
            // resolve the given address
            tcp::resolver resolver(io_service);

#if ASIO_VERSION >= 103400
            auto const resolver_results = resolver.resolve(hostname,
                std::to_string(port), tcp::resolver::address_configured);

            auto it = resolver_results.begin();
            auto const end = resolver_results.end();

            // skip ipv6 results, if required
            if (force_ipv4)
            {
                while (it != end && !it->endpoint().address().is_v4())
                {
                    ++it;
                }
            }

            HPX_ASSERT(it != end);
            return *it;
#else
            tcp::resolver::query query(hostname, std::to_string(port));
            ::asio::ip::tcp::resolver::iterator it = resolver.resolve(query);

            // skip ipv6 results, if required
            if (force_ipv4)
            {
                while (it != tcp::resolver::iterator() &&
                    !it->endpoint().address().is_v4())
                {
                    ++it;
                }
            }
            HPX_ASSERT(it != ::asio::ip::tcp::resolver::iterator());
            return *it;
#endif
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // report errors
        HPX_THROW_EXCEPTION(hpx::error::network_error, "util::resolve_hostname",
            "{} (while trying to resolve: {}:{})", errors.get_message(),
            hostname, port);
    }

    ///////////////////////////////////////////////////////////////////////////
    // return the public IP address of the local node
    std::string resolve_public_ip_address()
    {
        using ::asio::ip::tcp;

        // collect errors here
        exception_list errors;

        try
        {
            ::asio::io_context io_service;
            tcp::resolver resolver(io_service);

#if ASIO_VERSION >= 103400
            auto const resolver_results = resolver.resolve(
                ::asio::ip::host_name(), "", tcp::resolver::address_configured);
            auto it = resolver_results.begin();
#else
            tcp::resolver::query query(::asio::ip::host_name(), "");
            tcp::resolver::iterator it = resolver.resolve(query);
#endif
            tcp::endpoint endpoint = *it;
            return endpoint.address().to_string();
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // report errors
        HPX_THROW_EXCEPTION(hpx::error::network_error,
            "util::resolve_public_ip_address",
            "{} (while trying to resolve public ip address)",
            errors.get_message());
    }

    ///////////////////////////////////////////////////////////////////////
    // Take an ip v4 or v6 address and "standardize" it for comparison checks
    // note that this code doesn't work as expected if we use the boost
    // inet_pton functions on linux. see issue #2177 for further info
    std::string cleanup_ip_address(std::string const& addr)
    {
        char buf[sizeof(struct in6_addr)];
        int i = 0, domain[2] = {AF_INET, AF_INET6};
        char str[INET6_ADDRSTRLEN];

#if defined(HPX_WINDOWS)
        unsigned long scope_id = 0;
        std::error_code ec;
#endif

        for (/**/; i < 2; ++i)
        {
#if defined(HPX_WINDOWS)
            int const s = ::asio::detail::socket_ops::inet_pton(
                domain[i], addr.data(), buf, &scope_id, ec);
            if (s > 0 && !ec)
                break;
#else
            int const s = inet_pton(domain[i], addr.data(), buf);
            if (s > 0)
                break;
#endif
        }
        if (i == 2)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "cleanup_ip_address",
                "Invalid IP address string");
        }

#if defined(HPX_WINDOWS)
        if (::asio::detail::socket_ops::inet_ntop(
                domain[i], buf, str, INET6_ADDRSTRLEN, scope_id, ec) == nullptr)
        {
#else
        if (inet_ntop(domain[i], buf, str, INET6_ADDRSTRLEN) == nullptr)
        {
#endif
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "cleanup_ip_address",
                "inet_ntop failure");
        }
        return {str};
    }

    detail::endpoint_iterator_type connect_begin(std::string const& address,
        std::uint16_t port, ::asio::io_context& io_service)
    {
        using ::asio::ip::tcp;

        // collect errors here
        exception_list errors;

        std::string port_str(std::to_string(port));

        // try to directly create an endpoint from the address
        try
        {
            tcp::endpoint ep;
            if (util::get_endpoint(address, port, ep))
            {
#if ASIO_VERSION >= 103400
                auto resolver_results =
                    tcp::resolver::results_type::create(ep, address, port_str);
                return resolver_results.begin();
#else
                return {
                    tcp::resolver::results_type::create(ep, address, port_str)};
#endif
            }
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // it's not an address, try to treat it as a host name
        try
        {
            // resolve the given address
            tcp::resolver resolver(io_service);

#if ASIO_VERSION >= 103400
            return resolver
                .resolve(!address.empty() ? address : ::asio::ip::host_name(),
                    port_str, tcp::resolver::address_configured)
                .begin();
#else
            tcp::resolver::query query(
                !address.empty() ? address : ::asio::ip::host_name(), port_str);
            return {resolver.resolve(query)};
#endif
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // report errors
        HPX_THROW_EXCEPTION(hpx::error::network_error, "connect_begin",
            "{} (while trying to connect to: {}:{})", errors.get_message(),
            address, port);
    }

    void set_close_on_exec(
        ::asio::ip::tcp::socket::native_handle_type const s) noexcept
    {
        // Ignore failures: the socket works without this as well
#if defined(HPX_WINDOWS)
        // (asio's handle is a class here, which converts to a SOCKET)
        SOCKET const handle = s;
        SetHandleInformation(
            reinterpret_cast<HANDLE>(handle), HANDLE_FLAG_INHERIT, 0);
#else
        if (int const flags = ::fcntl(s, F_GETFD); flags != -1)
        {
            ::fcntl(s, F_SETFD, flags | FD_CLOEXEC);
        }
#endif
    }

    void open_socket_for_connect(::asio::ip::tcp::socket& s,
        ::asio::ip::tcp::endpoint const& ep, std::error_code& ec)
    {
        // NOLINTNEXTLINE(bugprone-unused-return-value)
        s.open(ep.protocol(), ec);
        if (!ec)
        {
            set_close_on_exec(s.native_handle());
        }
#if defined(HPX_WINDOWS)
        if (!ec)
        {
            // Disable the retransmission of the SYN of a connection attempt.
            // SIO_TCP_INITIAL_RTO is supported by WSAIoctl only (asio's
            // io_control uses ioctlsocket). This is an optimization only,
            // ignore failures.
            TCP_INITIAL_RTO_PARAMETERS params = {
                TCP_INITIAL_RTO_UNSPECIFIED_RTT,
                TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS};
            DWORD bytes = 0;
            WSAIoctl(s.native_handle(), SIO_TCP_INITIAL_RTO, &params,
                sizeof(params), nullptr, 0, &bytes, nullptr, nullptr);
        }
#endif
    }

    detail::endpoint_iterator_type accept_begin(std::string const& address,
        std::uint16_t port, ::asio::io_context& io_service)
    {
        using ::asio::ip::tcp;

        // collect errors here
        exception_list errors;

        std::string port_str(std::to_string(port));

        // try to directly create an endpoint from the address
        try
        {
            tcp::endpoint ep;
            if (util::get_endpoint(address, port, ep))
            {
#if ASIO_VERSION >= 103400
                auto resolver_results =
                    tcp::resolver::results_type::create(ep, address, port_str);
                return resolver_results.begin();
#else
                return {
                    tcp::resolver::results_type::create(ep, address, port_str)};
#endif
            }
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // it's not an address, try to treat it as a host name
        try
        {
            // resolve the given address
            tcp::resolver resolver(io_service);
#if ASIO_VERSION >= 103400
            return resolver
                .resolve(address, port_str, tcp::resolver::address_configured)
                .begin();
#else
            tcp::resolver::query query(address, port_str);
            return {resolver.resolve(query)};
#endif
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // it's not a host name either, create a custom iterator allowing to
        // filter the returned endpoints, for this we use "localhost" as the
        // address to enumerate endpoints
        try
        {
            // resolve the given address
            tcp::resolver resolver(io_service);

#if ASIO_VERSION >= 103400
            return resolver
                .resolve(::asio::ip::host_name(), port_str,
                    tcp::resolver::address_configured)
                .begin();
#else
            tcp::resolver::query query(::asio::ip::host_name(), port_str);
            return {resolver.resolve(query)};
#endif
        }
        catch (std::system_error const&)
        {
            errors.add(std::current_exception());
        }

        // report errors
        HPX_THROW_EXCEPTION(hpx::error::network_error, "accept_begin",
            "{} (while trying to resolve: {}:{}))", errors.get_message(),
            address, port);
    }
}    // namespace hpx::util

///////////////////////////////////////////////////////////////////////////////
namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    // Addresses are supposed to have the format <hostname>[:port], this splits
    // a single one of them
    static bool split_one_ip_address(
        std::string const& v, std::string& host, std::uint16_t& port)
    {
        std::string::size_type const p = v.find_last_of(':');

        try
        {
            std::string tmp_host;
            std::uint16_t tmp_port = 0;

            if (p != std::string::npos)
            {
                if (v.find_first_of(':') != p)
                {
                    // IPv6
                    std::string::size_type const begin_of_address =
                        v.find_first_of('[');
                    if (begin_of_address != std::string::npos)
                    {
                        // IPv6 with a port has to be written as: [address]:port
                        std::string::size_type const end_of_address =
                            v.find_last_of(']');
                        if (end_of_address == std::string::npos)
                            return false;

                        tmp_host =
                            v.substr(begin_of_address + 1, end_of_address - 1);
                        if (end_of_address < p)
                        {
                            tmp_port = hpx::util::from_string<std::uint16_t>(
                                v.substr(p + 1));
                        }
                    }
                    else
                    {
                        // IPv6 without a port
                        tmp_host = v;
                    }
                }
                else
                {
                    // IPv4
                    tmp_host = v.substr(0, p);
                    tmp_port =
                        hpx::util::from_string<std::uint16_t>(v.substr(p + 1));
                }
            }
            else
            {
                tmp_host = v;
            }

            if (!tmp_host.empty())
            {
                host = tmp_host;
                if (tmp_port)
                    port = tmp_port;
            }
        }
        catch (hpx::util::bad_lexical_cast const& /*e*/)
        {
            // port number is invalid
            return false;
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Addresses are supposed to have the format <hostname>[:port], or a comma
    // separated list of those if a locality is reachable on several networks
    bool split_ip_address(
        std::string const& v, std::string& host, std::uint16_t& port)
    {
        // a single address is handled exactly as it always was
        if (v.find(',') == std::string::npos)
            return split_one_ip_address(v, host, port);

        // All addresses of a list share one port: it may be given with any
        // of them (typically the last one, "host1,host2:port"), but if it is
        // given more than once, it must be the same each time.
        std::vector<std::string> hosts;
        std::uint16_t list_port = 0;
        for (std::string const& entry : split_address_list(v))
        {
            std::string entry_host;
            std::uint16_t entry_port = 0;
            if (!split_one_ip_address(entry, entry_host, entry_port))
                return false;

            if (entry_port != 0)
            {
                if (list_port != 0 && list_port != entry_port)
                    return false;    // different ports for one locality
                list_port = entry_port;
            }
            if (!entry_host.empty())
                hosts.push_back(HPX_MOVE(entry_host));
        }

        if (!hosts.empty())
        {
            host = join_address_list(hosts);
            if (list_port != 0)
                port = list_port;
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    std::vector<std::string> split_address_list(std::string const& addresses)
    {
        std::vector<std::string> result;

        std::string::size_type begin = 0;
        while (begin <= addresses.size())
        {
            std::string::size_type end = addresses.find(',', begin);
            if (end == std::string::npos)
                end = addresses.size();

            // remove blanks around the entry, skip empty ones
            std::string::size_type first =
                addresses.find_first_not_of(" \t", begin);
            if (first != std::string::npos && first < end)
            {
                std::string::size_type const last =
                    addresses.find_last_not_of(" \t", end - 1);
                result.push_back(addresses.substr(first, last - first + 1));
            }
            begin = end + 1;
        }
        return result;
    }

    std::string join_address_list(std::vector<std::string> const& addresses)
    {
        std::string result;
        for (std::string const& address : addresses)
        {
            if (!result.empty())
                result += ',';
            result += address;
        }
        return result;
    }
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>
