//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The names of hpx::util::qualified_name_of and qualified_name_of_entity for
// the cases whose names don't depend on the compiler: types and template
// arguments that are types, integral values, enumerators and named entities.
// The serialization tests in libs/core/serialization/tests/unit/refl cover
// the type arguments in more detail.

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/type_support.hpp>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <string>

namespace app {

    struct request
    {
    };

    template <typename T>
    struct wrap
    {
    };

    template <unsigned Factor>
    struct times
    {
    };

    template <int Offset>
    struct offset
    {
    };

    template <long long Value>
    struct big
    {
    };

    template <bool Flag>
    struct flag
    {
    };

    template <char C>
    struct letter
    {
    };

    // mixes a type and a value argument, as std::array does
    template <typename T, std::size_t N>
    struct array
    {
    };

    enum class color
    {
        red,
        green
    };

    template <color C>
    struct paint
    {
    };

    enum mask : unsigned
    {
        first = 1,
        second = 2
    };

    template <mask M>
    struct masked
    {
    };

    // a lambda is named through the variable that holds it, the name of its
    // closure type depends on the compiler
    inline constexpr auto twice = [](int x) { return x + x; };

    // refers to a function object by a reference template parameter, which
    // names a lambda through its variable
    template <auto& F>
    struct kernel
    {
    };

    int compute(int x)
    {
        return x;
    }

    namespace nested {

        inline constexpr int answer = 42;
    }    // namespace nested
}    // namespace app

int main()
{
    using hpx::util::qualified_name_of;
    using hpx::util::qualified_name_of_entity;

    // types, and templates with type arguments only (unchanged)
    {
        HPX_TEST_EQ(std::string(qualified_name_of<app::request>::get()),
            std::string("app::request"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<app::request>>::get()),
            std::string("app::wrap<app::request>"));
    }

    // integral and bool template arguments
    {
        HPX_TEST_EQ(std::string(qualified_name_of<app::times<2>>::get()),
            std::string("app::times<2>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::times<0>>::get()),
            std::string("app::times<0>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::offset<-7>>::get()),
            std::string("app::offset<-7>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::big<LLONG_MIN>>::get()),
            std::string("app::big<-9223372036854775808>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::flag<true>>::get()),
            std::string("app::flag<true>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::flag<false>>::get()),
            std::string("app::flag<false>"));

        // characters are written as numbers, the name never needs escapes
        HPX_TEST_EQ(std::string(qualified_name_of<app::letter<'A'>>::get()),
            std::string("app::letter<65>"));
    }

    // type and value arguments mixed, nested specializations
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::array<app::request, 4>>::get()),
            std::string("app::array<app::request,4>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<app::times<3>>>::get()),
            std::string("app::wrap<app::times<3>>"));
        HPX_TEST_EQ(
            std::string(
                qualified_name_of<app::array<app::array<int, 2>, 3>>::get()),
            std::string("app::array<app::array<int32,2>,3>"));
    }

    // integer types by their signedness and size, the same on every platform
    // (std::uint32_t is 'unsigned int' on x86-64, 'long unsigned int' on
    // 32-bit RISC-V); char is a type of its own
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::uint8_t>>::get()),
            std::string("app::wrap<uint8>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::int16_t>>::get()),
            std::string("app::wrap<int16>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::uint32_t>>::get()),
            std::string("app::wrap<uint32>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::int64_t>>::get()),
            std::string("app::wrap<int64>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::wrap<char>>::get()),
            std::string("app::wrap<char>"));
        HPX_TEST_EQ(
            std::string(
                qualified_name_of<app::wrap<unsigned char const*>>::get()),
            std::string("app::wrap<const uint8*>"));
    }

    // enumerators, and values of an enumeration without an enumerator
    {
        HPX_TEST_EQ(
            std::string(
                qualified_name_of<app::paint<app::color::green>>::get()),
            std::string("app::paint<app::color::green>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::masked<app::first>>::get()),
            std::string("app::masked<app::mask::first>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::masked<app::mask(3)>>::get()),
            std::string("app::masked<(app::mask)3>"));
    }

    // named entities: functions, variables, a lambda through its variable
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::compute>::get()),
            std::string("app::compute"));
        HPX_TEST_EQ(std::string(qualified_name_of_entity<^^app::twice>::get()),
            std::string("app::twice"));
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::nested::answer>::get()),
            std::string("app::nested::answer"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::kernel<app::twice>>::get()),
            std::string("app::kernel<app::twice>"));
    }

    // different arguments give different names
    {
        HPX_TEST_NEQ(std::string(qualified_name_of<app::times<2>>::get()),
            std::string(qualified_name_of<app::times<3>>::get()));
    }

    return hpx::util::report_errors();
}
