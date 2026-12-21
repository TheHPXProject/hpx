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
#include <meta>
#include <ranges>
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

    // an opaque enumeration: its enumerators aren't known
    enum class opaque : unsigned;

    template <opaque O>
    struct hidden
    {
    };

    // an enumeration with bool as its underlying type
    enum class answer : bool
    {
        no,
        yes
    };

    template <answer A>
    struct reply
    {
    };

    // overloads of a function, told apart by their parameter types
    int scale(int x)
    {
        return x;
    }

    double scale(double x)
    {
        return x;
    }

    template <typename Signature, Signature& F>
    struct bound
    {
    };

    // types nested in a class template, named with the arguments of the
    // enclosing specialization
    template <typename T>
    struct outer
    {
        template <typename U>
        struct inner
        {
        };

        struct plain
        {
        };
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

    // specializations of a function template, told apart by their template
    // arguments
    template <int N>
    int pick(int x)
    {
        return x + N;
    }

    // function templates whose specializations differ in their return types
    // only
    template <typename T>
    int choose(T)
    {
        return 1;
    }

    template <typename T>
    double choose(T)
    {
        return 2.0;
    }

    template <auto& F>
    struct function_ref
    {
    };

    // C variadic arguments, and member functions that differ in their
    // qualifiers only
    int print(char const*, ...)
    {
        return 0;
    }

    struct server
    {
        int get() &
        {
            return 1;
        }

        int get() const&&
        {
            return 2;
        }
    };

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
            std::string("app::array<app::array<std::int32_t,2>,3>"));
    }

    // integer types by the fixed width type of their signedness and size, the
    // same on every platform
    // (std::uint32_t is 'unsigned int' on x86-64, 'long unsigned int' on
    // 32-bit RISC-V); char is a type of its own
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::uint8_t>>::get()),
            std::string("app::wrap<std::uint8_t>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::int16_t>>::get()),
            std::string("app::wrap<std::int16_t>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::uint32_t>>::get()),
            std::string("app::wrap<std::uint32_t>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::wrap<std::int64_t>>::get()),
            std::string("app::wrap<std::int64_t>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::wrap<char>>::get()),
            std::string("app::wrap<char>"));
        HPX_TEST_EQ(
            std::string(
                qualified_name_of<app::wrap<unsigned char const*>>::get()),
            std::string("app::wrap<const std::uint8_t*>"));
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

    // an opaque enumeration has no enumerators to name a value with; an
    // underlying type of bool works as well
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::hidden<app::opaque(1)>>::get()),
            std::string("app::hidden<(app::opaque)1>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::reply<app::answer::yes>>::get()),
            std::string("app::reply<app::answer::yes>"));
    }

    // functions given as template arguments carry their parameter types,
    // overloads get different names
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::kernel<app::compute>>::get()),
            std::string("app::kernel<app::compute(std::int32_t)>"));
        HPX_TEST_EQ(
            std::string(
                qualified_name_of<app::bound<int(int), app::scale>>::get()),
            std::string("app::bound<std::int32_t(std::int32_t),"
                        "app::scale(std::int32_t)>"));
        HPX_TEST_EQ(std::string(qualified_name_of<
                        app::bound<double(double), app::scale>>::get()),
            std::string("app::bound<double(double),app::scale(double)>"));
    }

    // members of different specializations of a class template differ
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::outer<int>::inner<char>>::get()),
            std::string("app::outer<std::int32_t>::inner<char>"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::outer<int>::plain>::get()),
            std::string("app::outer<std::int32_t>::plain"));
        HPX_TEST_NEQ(
            std::string(qualified_name_of<app::outer<int>::inner<char>>::get()),
            std::string(
                qualified_name_of<app::outer<double>::inner<char>>::get()));
    }

    // named entities: functions (with their parameter types, as overloads
    // need different names), variables, a lambda through its variable
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::compute>::get()),
            std::string("app::compute(std::int32_t)"));
        HPX_TEST_EQ(std::string(qualified_name_of_entity<^^app::twice>::get()),
            std::string("app::twice"));
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::nested::answer>::get()),
            std::string("app::nested::answer"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<app::kernel<app::twice>>::get()),
            std::string("app::kernel<app::twice>"));
    }

    // a function has one name, as a template argument and as an entity;
    // specializations of a function template keep their template arguments,
    // C variadic arguments and member function qualifiers are named as well
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::pick<1>>::get()),
            std::string("app::pick<1>(std::int32_t)->std::int32_t"));
        HPX_TEST_NEQ(
            std::string(qualified_name_of_entity<^^app::pick<1>>::get()),
            std::string(qualified_name_of_entity<^^app::pick<2>>::get()));
        HPX_TEST_EQ(std::string(qualified_name_of<app::function_ref<
                            static_cast<int (&)(int)>(app::choose)>>::get()),
            std::string("app::function_ref<app::choose<std::int32_t>("
                        "std::int32_t)->std::int32_t>"));
        HPX_TEST_EQ(std::string(qualified_name_of<app::function_ref<
                            static_cast<double (&)(int)>(app::choose)>>::get()),
            std::string("app::function_ref<app::choose<std::int32_t>("
                        "std::int32_t)->double>"));
        HPX_TEST_EQ(std::string(qualified_name_of_entity<^^app::print>::get()),
            std::string("app::print(const char*,...)"));

        constexpr auto gets = std::define_static_array(
            std::meta::members_of(
                ^^app::server, std::meta::access_context::unchecked()) |
            std::views::filter([](std::meta::info m) {
                return std::meta::is_function(m) &&
                    std::meta::has_identifier(m) &&
                    std::meta::identifier_of(m) == "get";
            }));
        static_assert(gets.size() == 2);
        HPX_TEST_EQ(std::string(qualified_name_of_entity<gets[0]>::get()),
            std::string("app::server::get() &"));
        HPX_TEST_EQ(std::string(qualified_name_of_entity<gets[1]>::get()),
            std::string("app::server::get() const &&"));
    }

    // function types are named with their return and parameter types named
    // as other types are
    {
        HPX_TEST_EQ(std::string(qualified_name_of<long long(short)>::get()),
            std::string("std::int64_t(std::int16_t)"));
        HPX_TEST_EQ(
            std::string(qualified_name_of<void(char const*, ...)>::get()),
            std::string("void(const char*,...)"));
        HPX_TEST_EQ(std::string(qualified_name_of<int() noexcept>::get()),
            std::string("std::int32_t() noexcept"));
    }

    // a specialization given as an entity keeps its template arguments, the
    // same name qualified_name_of gives it
    {
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::times<2>>::get()),
            std::string(qualified_name_of<app::times<2>>::get()));
        HPX_TEST_EQ(
            std::string(qualified_name_of_entity<^^app::wrap<int>>::get()),
            std::string("app::wrap<std::int32_t>"));
    }

    // different arguments give different names
    {
        HPX_TEST_NEQ(std::string(qualified_name_of<app::times<2>>::get()),
            std::string(qualified_name_of<app::times<3>>::get()));
    }

    return hpx::util::report_errors();
}
