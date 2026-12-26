//  Copyright (c) 2019 Jan Melech
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined (__GNUC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
// clang-format on

#include <hpx/config.hpp>

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

struct A
{
    std::string str;
    double floating_number;
    int int_number;
};

// With HPX_SERIALIZATION_WITH_ALL_TYPES_ARE_BITWISE_SERIALIZABLE=ON, every type
// without its own serialization functions is copied as raw bytes, which is
// wrong for the structs here that hold a std::string or a std::vector. Mark
// them, so that they are serialized member by member in any configuration.
HPX_IS_NOT_BITWISE_SERIALIZABLE(A)

static_assert(hpx::traits::is_brace_constructible<A, 3>(),
    "hpx::traits::is_brace_constructible<A, 3>()");
static_assert(!hpx::traits::is_brace_constructible<A, 4>(),
    "!hpx::traits::is_brace_constructible<A, 4>()");
static_assert(hpx::traits::is_paren_constructible<A, 3>(),
    "hpx::traits::is_paren_constructible<A, 3>()");
static_assert(hpx::traits::detail::arity<A>().value == 3,
    "hpx::traits::detail::arity<A>() == size<3>{}");
static_assert(hpx::traits::has_struct_serialization<A>::value,
    "has_struct_serialization<A>::value");
static_assert(
    !hpx::traits::has_serialize_adl<A>::value, "!has_serialize_adl<A>::value");

bool operator==(A const& a1, A const& a2)
{
    return std::tie(a1.str, a1.floating_number, a1.int_number) ==
        std::tie(a2.str, a2.floating_number, a2.int_number);
}

struct B
{
    A a;
    char sign;
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(B)

static_assert(hpx::traits::is_brace_constructible<B, 2>(),
    "hpx::traits::is_brace_constructible<B, 2>()");
static_assert(!hpx::traits::is_brace_constructible<B, 3>(),
    "!hpx::traits::is_brace_constructible<B, 3>()");
static_assert(hpx::traits::is_paren_constructible<B, 2>(),
    "hpx::traits::is_paren_constructible<B, 2>()");
static_assert(hpx::traits::detail::arity<B>().value == 2,
    "hpx::traits::detail::arity<B>() == size<2>{}");
static_assert(hpx::traits::has_struct_serialization<B>::value,
    "has_struct_serialization<B>::value");
static_assert(
    !hpx::traits::has_serialize_adl<B>::value, "!has_serialize_adl<B>::value");

bool operator==(B const& b1, B const& b2)
{
    return std::tie(b1.a, b1.sign) == std::tie(b2.a, b2.sign);
}

// structs with a single member
struct C
{
    int value;
};

struct D
{
    std::vector<std::string> values;
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(D)

struct E
{
    A a;
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(E)

// a default member initializer doesn't change anything
struct F
{
    double value = 1.0;
};

template <typename T>
constexpr bool is_single_member_struct = hpx::traits::has_single_member<T>() &&
    hpx::traits::detail::arity<T>().value == 1 &&
    hpx::traits::has_struct_serialization<T>::value;

static_assert(is_single_member_struct<C>, "is_single_member_struct<C>");
static_assert(is_single_member_struct<D>, "is_single_member_struct<D>");
static_assert(is_single_member_struct<E>, "is_single_member_struct<E>");
static_assert(is_single_member_struct<F>, "is_single_member_struct<F>");

// the others are not mistaken for one
struct empty
{
};

// This has a member, but is an empty type nevertheless (unless the attribute is
// disabled or not supported).
struct empty_member
{
    HPX_NO_UNIQUE_ADDRESS empty value;
};

struct derived_from_a : A
{
};

struct derived_from_c : C
{
};

struct array_member
{
    int values[3];
};

class with_constructor
{
public:
    explicit with_constructor(int value)
      : value_(value)
    {
    }

    int get() const
    {
        return value_;
    }

private:
    int value_;
};

static_assert(!hpx::traits::has_single_member<A>());
static_assert(!hpx::traits::has_single_member<B>());
static_assert(!hpx::traits::has_single_member<empty>());
static_assert(hpx::traits::has_single_member<empty_member>() ==
    !std::is_empty_v<empty_member>);
static_assert(hpx::traits::has_struct_serialization<empty>::value);
static_assert(hpx::traits::has_struct_serialization<empty_member>::value);
#if !defined(HPX_MSVC) || !defined(HPX_HAVE_CXX_MODULES)
static_assert(!hpx::traits::has_single_member<derived_from_a>());
static_assert(!hpx::traits::has_single_member<derived_from_c>());
#endif
#if !defined(HPX_MSVC)
// MSVC doesn't initialize the elements of the array separately here. This makes
// no difference: the array is the only member, and arrays can be serialized.
static_assert(!hpx::traits::has_single_member<array_member>());
#endif
static_assert(!hpx::traits::has_single_member<with_constructor>());
static_assert(!hpx::traits::has_single_member<std::shared_ptr<int>>());

// Writes and reads the given struct, and returns the result
template <typename T>
T round_trip(T const& t)
{
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive ar(buffer);
        ar << t;
    }

    T result;
    {
        hpx::serialization::input_archive ar(buffer);
        ar >> result;
    }
    return result;
}

void test_single_member()
{
    HPX_TEST_EQ(round_trip(C{42}).value, 42);

    D const d{{"some", "strings"}};
    HPX_TEST(round_trip(d).values == d.values);

    E const e{A{"test_string", 1234.8281, -1919}};
    HPX_TEST(round_trip(e).a == e.a);

    HPX_TEST_EQ(round_trip(F{2.5}).value, 2.5);
}

int main()
{
    test_single_member();

    std::vector<char> buf;
    hpx::serialization::output_archive oar(buf);
    hpx::serialization::input_archive iar(buf);

    {
        A a{"test_string", 1234.8281, -1919};
        oar << a;
        A deserialized_a;
        iar >> deserialized_a;

        HPX_TEST(a == deserialized_a);
    }

    {
        A a{"test_string", 1234.8281, -1919};
        B b{a, 'u'};
        oar << b;
        B deserialized_b;
        iar >> deserialized_b;

        HPX_TEST(b == deserialized_b);
    }

    return hpx::util::report_errors();
}

// clang-format off
#if defined(__clang__)
#  pragma clang diagnostic pop
#elif defined (__GNUC__)
#  pragma GCC diagnostic pop
#endif
// clang-format on
