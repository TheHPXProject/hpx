//  Copyright (c) 2027 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Objects without a default constructor are created by load_construct_data in
// memory provided by the archive. Each of them has to be destroyed exactly once,
// also if the message is too short, and has to keep the memory it was loaded
// into, as the data of zero-copy chunks is received there later.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstring>
#include <list>
#include <memory>
#include <utility>
#include <vector>

// larger arrays are zero-copy chunks, independent of the build configuration
constexpr std::size_t zero_copy_threshold = 1024;

int alive = 0;

struct item
{
    explicit item(int id)
      : id(id)
    {
        ++alive;
    }
    item(item const& rhs)
      : id(rhs.id)
      , data(rhs.data)
    {
        ++alive;
    }
    item(item&& rhs) noexcept
      : id(rhs.id)
      , data(std::move(rhs.data))
    {
        ++alive;
    }
    item& operator=(item const&) = delete;
    item& operator=(item&&) = delete;
    ~item()
    {
        --alive;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & data;
    }

    template <typename Archive>
    friend void save_construct_data(Archive& ar, item const* p, unsigned)
    {
        ar << p->id;
    }

    template <typename Archive>
    friend void load_construct_data(Archive& ar, item* p, unsigned)
    {
        int id = 0;
        ar >> id;
        ::new (p) item(id);
    }

    int id;
    std::vector<double> data;
};

item make_item(int id, std::size_t size)
{
    item result(id);
    for (std::size_t i = 0; i != size; ++i)
    {
        result.data.push_back(id + static_cast<double>(i));
    }
    return result;
}

template <typename Container>
Container make_items(std::size_t size)
{
    Container result;
    for (int id = 1; id != 4; ++id)
    {
        result.push_back(make_item(id, size));
    }
    return result;
}

template <typename Container>
void test_items(Container const& items, std::size_t size)
{
    HPX_TEST_EQ(items.size(), std::size_t(3));
    int id = 1;
    for (item const& i : items)
    {
        HPX_TEST_EQ(i.id, id);
        HPX_TEST(i.data == make_item(id, size).data);
        ++id;
    }
}

template <typename Container>
void test_container()
{
    int const before = alive;
    {
        std::vector<char> buffer;
        {
            hpx::serialization::output_archive oarchive(buffer);
            oarchive << make_items<Container>(10);
        }

        Container items;
        hpx::serialization::input_archive iarchive(buffer, buffer.size());
        iarchive >> items;
        test_items(items, 10);
    }
    HPX_TEST_EQ(alive, before);
}

// The data of the chunks arrives after the message was loaded, as with the
// parcelports that support it.
template <typename Container>
void test_zero_copy_receive()
{
    using hpx::serialization::chunk_type;
    using hpx::serialization::serialization_chunk;

    constexpr std::size_t size = 1000;
    int const before = alive;
    {
        Container const sent_items = make_items<Container>(size);

        std::vector<char> buffer;
        std::vector<serialization_chunk> sent;
        std::size_t bytes = 0;
        {
            hpx::serialization::output_archive oarchive(
                buffer, 0, &sent, nullptr, zero_copy_threshold);
            oarchive << sent_items;
            bytes = oarchive.bytes_written();
        }

        std::vector<serialization_chunk> received = sent;
        for (serialization_chunk& chunk : received)
        {
            if (chunk.type_ != chunk_type::chunk_type_index)
            {
                chunk = hpx::serialization::create_pointer_chunk(
                    nullptr, chunk.size_);
            }
        }

        Container items;
        {
            hpx::serialization::input_archive iarchive(
                buffer, bytes, &received);
            iarchive.get_extra_data<
                hpx::serialization::detail::allow_zero_copy_receive>();
            iarchive >> items;
        }

        int chunks = 0;
        for (std::size_t i = 0; i != sent.size(); ++i)
        {
            if (sent[i].type_ != chunk_type::chunk_type_index)
            {
                std::memcpy(received[i].data_.pos_,
                    std::as_const(sent[i]).data(), sent[i].size_);
                ++chunks;
            }
        }
        HPX_TEST_EQ(chunks, 3);
        test_items(items, size);
    }
    HPX_TEST_EQ(alive, before);
}

// A message may end before an object was created, or before its data was read.
template <typename T>
void test_short_message(T const& data)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive oarchive(buffer);
        oarchive << data;
    }

    int const before = alive;
    for (std::size_t size = 0; size != buffer.size(); ++size)
    {
        std::vector<char> message(buffer.data(), buffer.data() + size);
        bool caught = false;
        try
        {
            hpx::serialization::input_archive iarchive(message, size);
            T t;
            iarchive >> t;
        }
        catch (hpx::exception const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
        HPX_TEST_EQ(alive, before);
    }
}

int main()
{
    test_container<std::vector<item>>();
    test_container<std::list<item>>();

    test_zero_copy_receive<std::vector<item>>();
    test_zero_copy_receive<std::list<item>>();

    test_short_message(make_items<std::vector<item>>(10));
    test_short_message(std::make_shared<item>(make_item(1, 10)));
    test_short_message(std::make_unique<item>(make_item(1, 10)));

    HPX_TEST_EQ(alive, 0);
    return hpx::util::report_errors();
}
