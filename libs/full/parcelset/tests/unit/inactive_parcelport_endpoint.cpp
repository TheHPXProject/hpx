//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality may receive the endpoint of a parcelport that it doesn't have
// itself. It has to keep that endpoint and to pass it on unchanged.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

// the address used by a parcelport no locality has
struct test_address
{
    test_address() = default;
    test_address(std::string name, std::uint32_t const rank)
      : name_(std::move(name))
      , rank_(rank)
    {
    }

    static constexpr char const* type() noexcept
    {
        return "no_such_parcelport";
    }

    explicit operator bool() const noexcept
    {
        return !name_.empty();
    }

    void save(hpx::serialization::output_archive& ar) const
    {
        saved_big_endian = ar.endian_big();
        ar << name_ << rank_;
    }

    void load(hpx::serialization::input_archive& ar)
    {
        ar >> name_ >> rank_;
    }

    friend bool operator==(
        test_address const& lhs, test_address const& rhs) noexcept
    {
        return lhs.name_ == rhs.name_ && lhs.rank_ == rhs.rank_;
    }

    friend bool operator<(
        test_address const& lhs, test_address const& rhs) noexcept
    {
        return lhs.rank_ < rhs.rank_;
    }

    friend std::ostream& operator<<(std::ostream& os, test_address const& a)
    {
        return os << a.name_ << ":" << a.rank_;
    }

    std::string name_;
    std::uint32_t rank_ = 0;

    // the byte order of the archive used by the last call to save()
    static inline bool saved_big_endian = false;
};

using endpoints_type = hpx::parcelset::endpoints_type;

std::vector<char> save(endpoints_type const& endpoints)
{
    std::vector<char> buffer;
    hpx::serialization::output_archive ar(buffer);
    ar << endpoints;
    return buffer;
}

endpoints_type load(std::vector<char> const& buffer)
{
    endpoints_type endpoints;
    hpx::serialization::input_archive ar(buffer, buffer.size());
    ar >> endpoints;
    return endpoints;
}

// The bytes of an endpoint may be freed before the archive is sent: they must
// not be referred to by a zero-copy chunk, however small the threshold is.
void test_no_zero_copy_chunks(endpoints_type const& endpoints)
{
    std::vector<char> buffer;
    std::vector<hpx::serialization::serialization_chunk> chunks;
    {
        hpx::serialization::output_archive ar(buffer, 0U, &chunks, nullptr, 1);
        ar << endpoints;
        ar.flush();
    }

    for (auto const& chunk : chunks)
    {
        HPX_TEST(
            chunk.type_ == hpx::serialization::chunk_type::chunk_type_index);
    }
}

// The endpoint is written with the byte order of the archive that holds it.
void test_byte_order(endpoints_type const& endpoints)
{
    using hpx::serialization::archive_flags;

    for (bool const big : {true, false})
    {
        test_address::saved_big_endian = !big;

        std::vector<char> buffer;
        hpx::serialization::output_archive ar(buffer,
            big ? archive_flags::endian_big : archive_flags::endian_little);
        ar << endpoints;

        HPX_TEST_EQ(test_address::saved_big_endian, big);
    }
}

endpoints_type make_endpoints(std::uint32_t const rank)
{
    hpx::parcelset::locality loc(test_address("some name", rank));

    hpx::parcelset::locality_capabilities caps;
    caps.flags = hpx::parcelset::locality_capabilities::zero_copy_receive;
    caps.conduit = "conduit";
    caps.node = 42;
    loc.set_capabilities(caps);

    // the second one makes sure that the end of the first one is found
    endpoints_type endpoints;
    endpoints["no_such_parcelport"] = loc;
    endpoints["one_more"] = loc;
    return endpoints;
}

int main()
{
    std::vector<char> const sent = save(make_endpoints(1));
    endpoints_type const received = load(sent);

    HPX_TEST_EQ(received.size(), static_cast<std::size_t>(2));
    for (auto const& [name, loc] : received)
    {
        HPX_TEST(static_cast<bool>(loc));
        HPX_TEST_EQ(std::string(loc.type()), std::string(test_address::type()));
        HPX_TEST(loc.capabilities().has(
            hpx::parcelset::locality_capabilities::zero_copy_receive));
        HPX_TEST_EQ(loc.capabilities().conduit, std::string("conduit"));
        HPX_TEST_EQ(loc.capabilities().node, static_cast<std::uint64_t>(42));
    }

    // passed on unchanged, also by copies
    endpoints_type copy = received;
    HPX_TEST(save(copy) == sent);
    endpoints_type const moved = std::move(copy);
    HPX_TEST(save(moved) == sent);

    test_no_zero_copy_chunks(make_endpoints(1));
    test_no_zero_copy_chunks(received);

    test_byte_order(make_endpoints(1));

    // comparisons
    auto const& first = received.at("no_such_parcelport");
    endpoints_type const others = load(save(make_endpoints(2)));
    auto const& second = others.at("no_such_parcelport");
    HPX_TEST(first == moved.at("no_such_parcelport"));
    HPX_TEST(!(first < moved.at("no_such_parcelport")));
    HPX_TEST(first != second);
    HPX_TEST((first < second) != (second < first));

    // The endpoint of the parcelport (typed) and the inactive one received
    // for it have the same type name, but are different: never equal, and
    // ordered the same way from both sides (the typed one first). Comparing
    // them must not take the inactive one for a typed one.
    endpoints_type const made = make_endpoints(1);
    auto const& typed = made.at("no_such_parcelport");
    HPX_TEST_EQ(std::string(typed.type()), std::string(first.type()));
    HPX_TEST(typed != first);
    HPX_TEST(first != typed);
    HPX_TEST(typed < first);
    HPX_TEST(!(first < typed));

    return hpx::util::report_errors();
}
#endif
