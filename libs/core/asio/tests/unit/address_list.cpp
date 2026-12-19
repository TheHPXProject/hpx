//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that is reachable on several networks is given a comma separated
// list of addresses (hpx.parcel.address, --hpx:hpx, hpx.agas.address,
// --hpx:agas). This tests the helpers that parse and map those lists: a
// single address must be handled exactly as before.

#include <hpx/asio/map_hostnames.hpp>
#include <hpx/asio/tcp_util.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_WINDOWS)
#include <asio/detail/winsock_init.hpp>
#endif

#include <cstdint>
#include <string>
#include <vector>

#if defined(HPX_WINDOWS)
// The HPX core library tells Asio that it manages Winsock itself (see
// asio_util.cpp): Winsock is started only by the HPX runtime. This test calls
// the address helpers without a runtime, so it has to start Winsock on its
// own. Without that, converting an address (make_address_v4) and resolving a
// name fail with WSANOTINITIALISED and map_hostnames::map throws.
static ::asio::detail::winsock_init<> const winsock_initializer;
#endif

void test_split_address_list()
{
    using hpx::util::split_address_list;
    using list = std::vector<std::string>;

    // a single address is a list with one entry, also if it is empty (an
    // empty address stands for the name of this host)
    HPX_TEST(split_address_list("127.0.0.1") == list{"127.0.0.1"});
    HPX_TEST(split_address_list("").empty());

    // entries are separated by commas, blanks around them are removed, empty
    // entries are skipped
    HPX_TEST((split_address_list("192.0.2.1,127.0.0.1") ==
        list{"192.0.2.1", "127.0.0.1"}));
    HPX_TEST((
        split_address_list(" host-a , host-b ,,") == list{"host-a", "host-b"}));
    HPX_TEST((split_address_list("::1,fe80::1") == list{"::1", "fe80::1"}));

    // and back
    HPX_TEST_EQ(hpx::util::join_address_list({"192.0.2.1", "127.0.0.1"}),
        std::string("192.0.2.1,127.0.0.1"));
    HPX_TEST_EQ(
        hpx::util::join_address_list({"127.0.0.1"}), std::string("127.0.0.1"));
    HPX_TEST_EQ(hpx::util::join_address_list({}), std::string());
}

void test_split_ip_address()
{
    using hpx::util::split_ip_address;

    // a single address, unchanged behavior
    {
        std::string host = "unchanged";
        std::uint16_t port = 1;
        HPX_TEST(split_ip_address("127.0.0.1:7911", host, port));
        HPX_TEST_EQ(host, std::string("127.0.0.1"));
        HPX_TEST_EQ(port, 7911);

        HPX_TEST(split_ip_address("127.0.0.2", host, port));
        HPX_TEST_EQ(host, std::string("127.0.0.2"));
        HPX_TEST_EQ(port, 7911);    // not given, not changed

        HPX_TEST(split_ip_address("[::1]:7912", host, port));
        HPX_TEST_EQ(host, std::string("::1"));
        HPX_TEST_EQ(port, 7912);

        HPX_TEST(!split_ip_address("127.0.0.1:no-port", host, port));
    }

    // a list, the port given once at its end applies to all addresses
    {
        std::string host;
        std::uint16_t port = 7910;
        HPX_TEST(split_ip_address("192.0.2.1,127.0.0.1:7920", host, port));
        HPX_TEST_EQ(host, std::string("192.0.2.1,127.0.0.1"));
        HPX_TEST_EQ(port, 7920);
    }

    // a list without a port keeps the one given before
    {
        std::string host;
        std::uint16_t port = 7910;
        HPX_TEST(split_ip_address("host-a, host-b", host, port));
        HPX_TEST_EQ(host, std::string("host-a,host-b"));
        HPX_TEST_EQ(port, 7910);
    }

    // the port may be repeated with each entry, but it must be the same
    {
        std::string host;
        std::uint16_t port = 7910;
        HPX_TEST(split_ip_address(
            "192.0.2.1:7921,[::1]:7921,127.0.0.1", host, port));
        HPX_TEST_EQ(host, std::string("192.0.2.1,::1,127.0.0.1"));
        HPX_TEST_EQ(port, 7921);

        // all addresses of a locality share one port
        std::string unchanged_host = "unchanged";
        std::uint16_t unchanged_port = 1;
        HPX_TEST(!split_ip_address(
            "192.0.2.1:7921,127.0.0.1:7922", unchanged_host, unchanged_port));
        HPX_TEST_EQ(unchanged_host, std::string("unchanged"));
        HPX_TEST_EQ(unchanged_port, 1);
    }
}

void test_map_hostnames()
{
    // IP addresses are mapped to themselves, a list entry by entry
    hpx::util::map_hostnames const mapnames;
    HPX_TEST_EQ(mapnames.map("192.0.2.1", 7910), std::string("192.0.2.1"));
    HPX_TEST_EQ(mapnames.map("192.0.2.1,127.0.0.1", 7910),
        std::string("192.0.2.1,127.0.0.1"));

    // 'localhost' is mapped to the IPv4 loopback address, also in a list
    HPX_TEST_EQ(mapnames.map("localhost", 7910), std::string("127.0.0.1"));
    HPX_TEST_EQ(mapnames.map("192.0.2.1, localhost", 7910),
        std::string("192.0.2.1,127.0.0.1"));
}

int main()
{
    test_split_address_list();
    test_split_ip_address();
    test_map_hostnames();

    return hpx::util::report_errors();
}
