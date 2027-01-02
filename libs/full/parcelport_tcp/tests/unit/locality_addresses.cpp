//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The address of a TCP locality may be a list of addresses (a locality that is
// reachable on several networks). This tests how such a locality is built
// from the configuration, compared (it is the key of the connection cache),
// serialized and printed. A single address must behave as it always did.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parcelport_tcp/locality.hpp>

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

using hpx::parcelset::policies::tcp::locality;

namespace {

    std::string to_string(locality const& loc)
    {
        std::ostringstream os;
        os << loc;
        return os.str();
    }

    // (this is how parcelset::locality serializes the locality it holds)
    locality round_trip(locality const& loc)
    {
        std::vector<char> buffer;
        {
            hpx::serialization::output_archive oarchive(buffer);
            loc.save(oarchive);
        }

        locality result;
        {
            hpx::serialization::input_archive iarchive(buffer);
            result.load(iarchive);
        }
        return result;
    }
}    // namespace

void test_single_address()
{
    locality const loc("127.0.0.1", 7910);
    HPX_TEST(static_cast<bool>(loc));
    HPX_TEST(!loc.has_multiple_addresses());
    HPX_TEST_EQ(loc.address(), std::string("127.0.0.1"));
    HPX_TEST_EQ(loc.addresses().size(), std::size_t(1));
    HPX_TEST_EQ(loc.address_list(), std::string("127.0.0.1"));
    HPX_TEST_EQ(loc.port(), 7910);

    // printed as it always was
    HPX_TEST_EQ(to_string(loc), std::string("127.0.0.1:7910"));

    HPX_TEST(round_trip(loc) == loc);

    HPX_TEST(loc.has_address("127.0.0.1"));
    HPX_TEST(!loc.has_address("127.0.0.2"));

    // a default constructed locality is invalid and has no address
    locality const invalid;
    HPX_TEST(!static_cast<bool>(invalid));
    HPX_TEST(invalid.address().empty());
    HPX_TEST(invalid.addresses().empty());
}

void test_multiple_addresses()
{
    // as given in the configuration
    locality const loc("192.0.2.1, 127.0.0.1,::1", 7911);
    HPX_TEST(loc.has_multiple_addresses());
    HPX_TEST_EQ(loc.addresses().size(), std::size_t(3));
    HPX_TEST_EQ(loc.address(), std::string("192.0.2.1"));    // the first one
    HPX_TEST_EQ(loc.address_list(), std::string("192.0.2.1,127.0.0.1,::1"));
    HPX_TEST_EQ(to_string(loc), std::string("192.0.2.1,127.0.0.1,::1:7911"));

    // the same as one built from the list of addresses
    locality const from_list(
        std::vector<std::string>{"192.0.2.1", "127.0.0.1", "::1"}, 7911);
    HPX_TEST(from_list == loc);
    HPX_TEST(!(from_list < loc) && !(loc < from_list));

    // all addresses survive serialization
    locality const copy = round_trip(loc);
    HPX_TEST(copy == loc);
    HPX_TEST_EQ(copy.address_list(), loc.address_list());
    HPX_TEST_EQ(copy.port(), loc.port());

    // any of the addresses is one of the locality, IPv6 addresses compare in
    // their canonical form
    HPX_TEST(loc.has_address("192.0.2.1"));
    HPX_TEST(loc.has_address("127.0.0.1"));
    HPX_TEST(loc.has_address("0:0::1"));
    HPX_TEST(!loc.has_address("192.0.2.2"));
}

void test_ordering()
{
    // localities are the keys of the connection cache: different address
    // lists, a different order of the same addresses, or a different port make
    // different localities, and the ordering is strict
    std::vector<locality> const localities = {
        locality("127.0.0.1", 7910),
        locality("127.0.0.1", 7911),
        locality("127.0.0.1,192.0.2.1", 7910),
        locality("192.0.2.1,127.0.0.1", 7910),
        locality("192.0.2.1", 7910),
    };

    for (std::size_t i = 0; i != localities.size(); ++i)
    {
        for (std::size_t j = 0; j != localities.size(); ++j)
        {
            bool const equal = localities[i] == localities[j];
            HPX_TEST_EQ(equal, i == j);

            // exactly one of <, >, == holds
            int const relations = int(localities[i] < localities[j]) +
                int(localities[j] < localities[i]) + int(equal);
            HPX_TEST_EQ(relations, 1);
        }
    }

    // a single address still orders as the address string did
    HPX_TEST(locality("10.0.0.1", 9999) < locality("10.0.0.2", 1));
}

// Every port number is a port a locality may have: 0 (the operating system
// picks one when binding) as well as 65535, which the operating system may
// hand out as an ephemeral port (macOS does). Neither must make the locality
// invalid, before or after serialization. Only a locality without an address
// is invalid.
void test_any_port_is_valid()
{
    for (std::uint16_t const port : {std::uint16_t(0), std::uint16_t(1),
             std::uint16_t(65534), std::uint16_t(65535)})
    {
        locality const loc("127.0.0.1", port);
        HPX_TEST(static_cast<bool>(loc));
        HPX_TEST_EQ(loc.port(), port);

        locality const copy = round_trip(loc);
        HPX_TEST(static_cast<bool>(copy));
        HPX_TEST(copy == loc);

        locality const from_list(std::vector<std::string>{"127.0.0.1"}, port);
        HPX_TEST(static_cast<bool>(from_list));
    }

    // an empty address stands for this host, the locality is valid
    HPX_TEST(static_cast<bool>(locality("", 65535)));

    // a list without any entry stands for this host, like an empty address
    locality const no_entries(",", 7910);
    HPX_TEST(static_cast<bool>(no_entries));
    HPX_TEST_EQ(no_entries.addresses().size(), std::size_t(1));
    HPX_TEST_EQ(no_entries.address(), std::string());
    HPX_TEST(no_entries == locality("", 7910));

    // the invalid locality stays invalid when serialized
    HPX_TEST(!static_cast<bool>(round_trip(locality())));
}

int main()
{
    test_single_address();
    test_multiple_addresses();
    test_ordering();
    test_any_port_is_valid();

    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
