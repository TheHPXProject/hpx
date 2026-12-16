/*=============================================================================
    Copyright (c) 2013 Shuangyang Yang

//  SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
==============================================================================*/

#include <hpx/init.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdio>    // remove
#include <fstream>
#include <stdexcept>
#include <typeinfo>
#include <vector>

#include "small_big_object.hpp"

using hpx::program_options::options_description;
using hpx::program_options::variables_map;

using hpx::util::basic_any;

// note: version can be assigned only to objects whose implementation
// level is object_class_info.  So, doing the following will result in
// a static assertion
// BOOST_CLASS_VERSION(A, 2);

template <typename A>
void out(std::vector<char>& out_buffer, A& a)
{
    hpx::serialization::output_archive archive(out_buffer);
    archive << a;
}

template <typename A>
void in(std::vector<char>& in_buffer, A& a)
{
    hpx::serialization::input_archive archive(in_buffer, in_buffer.size());
    archive >> a;
}

// An object that counts how many instances of it are alive. N = 1 fits into
// the storage of an any, N = 2 is stored on the heap.
template <std::size_t N>
struct counted_object
{
    static inline int live = 0;
    static inline bool throw_on_construct = false;

    std::uint64_t data[N] = {};

    counted_object()
    {
        if (throw_on_construct)
            throw std::runtime_error("Construction failed");
        ++live;
    }

    explicit counted_object(std::uint64_t value)
    {
        data[0] = value;
        ++live;
    }

    counted_object(counted_object const& rhs)
    {
        data[0] = rhs.data[0];
        ++live;
    }

    counted_object& operator=(counted_object const&) = default;

    ~counted_object()
    {
        --live;
    }

    bool operator==(counted_object const& rhs) const
    {
        return data[0] == rhs.data[0];
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned const)
    {
        ar& data[0];
    }

    friend std::istream& operator>>(std::istream& in, counted_object& obj)
    {
        return in >> obj.data[0];
    }

    friend std::ostream& operator<<(
        std::ostream& out, counted_object const& obj)
    {
        return out << obj.data[0];
    }
};

// Loading into an any that already holds a value has to destroy that value.
template <std::size_t N>
void test_load_into_non_empty_any()
{
    using object_type = counted_object<N>;
    using any_type = basic_any<hpx::serialization::input_archive,
        hpx::serialization::output_archive>;

    std::vector<char> buffer;
    {
        any_type source(object_type(5));
        out(buffer, source);
    }
    HPX_TEST_EQ(object_type::live, 0);

    {
        any_type target(object_type(1));
        HPX_TEST_EQ(object_type::live, 1);

        in(buffer, target);

        HPX_TEST_EQ(hpx::any_cast<object_type>(target), object_type(5));

        // the object that was in the any before has been destroyed
        HPX_TEST_EQ(object_type::live, 1);
    }

    // nothing is left over
    HPX_TEST_EQ(object_type::live, 0);
}

template <std::size_t N>
void test_load_throwing_construction()
{
    using object_type = counted_object<N>;
    using any_type = basic_any<hpx::serialization::input_archive,
        hpx::serialization::output_archive>;

    std::vector<char> buffer;
    {
        any_type source(object_type(5));
        out(buffer, source);
    }

    // the target holds an object, then the load fails while constructing
    {
        any_type target(object_type(1));

        object_type::throw_on_construct = true;
        bool caught = false;
        try
        {
            in(buffer, target);
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }
        object_type::throw_on_construct = false;

        HPX_TEST(caught);
        // the any is empty, not claiming a value that is not there
        HPX_TEST(!target.has_value());
        HPX_TEST_EQ(object_type::live, 0);
    }
    HPX_TEST_EQ(object_type::live, 0);
}

int hpx_main()
{
    typedef basic_any<hpx::serialization::input_archive,
        hpx::serialization::output_archive>
        any_type;

    {
        std::vector<char> buffer;

        small_object const f(17);
        HPX_TEST_LTE(sizeof(small_object), sizeof(void*));

        any_type any(f);

        out(buffer, any);
        any_type any_in;
        in(buffer, any_in);
        HPX_TEST(any_in.has_value());
        HPX_TEST(any.type() == any_in.type());
        HPX_TEST_EQ(hpx::any_cast<small_object>(any),
            hpx::any_cast<small_object>(any_in));
    }

    {
        std::vector<char> buffer;

        big_object const f(5, 12);
        HPX_TEST_LT(sizeof(void*), sizeof(big_object));

        any_type any(f);

        out(buffer, any);
        any_type any_in;
        in(buffer, any_in);
        HPX_TEST(any.type() == any_in.type());
        HPX_TEST_EQ(
            hpx::any_cast<big_object>(any), hpx::any_cast<big_object>(any_in));
    }

    test_load_into_non_empty_any<1>();
    test_load_into_non_empty_any<2>();
    test_load_throwing_construction<1>();
    test_load_throwing_construction<2>();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // Configure application-specific options
    options_description cmdline("Usage: " HPX_APPLICATION_STRING " [options]");

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = cmdline;

    hpx::local::init(hpx_main, argc, argv, init_args);

    return hpx::util::report_errors();
}
// EOF
