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

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <variant>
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

// The innermost member can be created from any type, which must not be mistaken
// for a base class.
struct from_anything
{
    std::string text;

    from_anything() = default;

    template <typename T>
    from_anything(T const&)
    {
    }
};

struct holds_from_anything
{
    from_anything data;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data.text;
        // clang-format on
    }
};

struct G
{
    holds_from_anything data;
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(G)

template <typename T>
constexpr bool is_single_member_struct = hpx::traits::has_single_member<T>() &&
    hpx::traits::detail::arity<T>().value == 1 &&
    hpx::traits::has_struct_serialization<T>::value;

static_assert(is_single_member_struct<C>, "is_single_member_struct<C>");
static_assert(is_single_member_struct<D>, "is_single_member_struct<D>");
static_assert(is_single_member_struct<E>, "is_single_member_struct<E>");
static_assert(is_single_member_struct<F>, "is_single_member_struct<F>");
static_assert(is_single_member_struct<G>, "is_single_member_struct<G>");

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

struct derived_from_g : G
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
static_assert(!hpx::traits::has_single_member<derived_from_a>());
static_assert(!hpx::traits::has_single_member<derived_from_c>());
static_assert(!hpx::traits::has_single_member<derived_from_g>());
#if !defined(HPX_MSVC)
// MSVC doesn't initialize the elements of the array separately here. This makes
// no difference: the array is the only member, and arrays can be serialized.
static_assert(!hpx::traits::has_single_member<array_member>());
#endif
static_assert(!hpx::traits::has_single_member<with_constructor>());
static_assert(!hpx::traits::has_single_member<std::shared_ptr<int>>());

// Regression tests for #8867: structs with std::optional members must
// be counted correctly. Only results (arity, has_struct_serialization,
// and round trips) are tested, not the internal probes.
struct with_optional
{
    std::int32_t type;
    std::optional<std::vector<std::uint64_t>> id_positions;
    std::uint64_t generation;
};

static_assert(hpx::traits::detail::arity<with_optional>().value == 3);
static_assert(hpx::traits::has_struct_serialization<with_optional>::value);

HPX_IS_NOT_BITWISE_SERIALIZABLE(with_optional)

struct with_optional_scalar
{
    std::int32_t first;
    std::optional<int> value;
    std::uint64_t last;
};

static_assert(hpx::traits::detail::arity<with_optional_scalar>().value == 3);
static_assert(
    hpx::traits::has_struct_serialization<with_optional_scalar>::value);

struct with_optional_first
{
    std::optional<int> value;
    int last;
};

static_assert(hpx::traits::detail::arity<with_optional_first>().value == 2);
static_assert(
    hpx::traits::has_struct_serialization<with_optional_first>::value);

struct with_many_optionals
{
    std::optional<int> first;
    std::optional<int> second;
    std::optional<int> third;
    int last;
};

static_assert(hpx::traits::detail::arity<with_many_optionals>().value == 4);
static_assert(
    hpx::traits::has_struct_serialization<with_many_optionals>::value);

struct with_single_optional
{
    std::optional<int> value;
};

static_assert(hpx::traits::detail::arity<with_single_optional>().value == 1);
static_assert(
    hpx::traits::has_struct_serialization<with_single_optional>::value);

struct with_variant
{
    std::variant<int, std::string> value;
    int last;
};

static_assert(hpx::traits::detail::arity<with_variant>().value == 2);
static_assert(hpx::traits::has_struct_serialization<with_variant>::value);

HPX_IS_NOT_BITWISE_SERIALIZABLE(with_variant)

struct with_optional_and_variant
{
    std::optional<int> first;
    std::variant<int, std::string> second;
};

static_assert(
    hpx::traits::detail::arity<with_optional_and_variant>().value == 2);
static_assert(
    hpx::traits::has_struct_serialization<with_optional_and_variant>::value);

HPX_IS_NOT_BITWISE_SERIALIZABLE(with_optional_and_variant)

struct with_variant_and_optional
{
    std::variant<int, std::string> first;
    std::optional<int> second;
};

static_assert(
    hpx::traits::detail::arity<with_variant_and_optional>().value == 2);
static_assert(
    hpx::traits::has_struct_serialization<with_variant_and_optional>::value);

HPX_IS_NOT_BITWISE_SERIALIZABLE(with_variant_and_optional)

struct array_and_tail
{
    int values[3];
    int tail;
};

// A trailing or middle empty member must not be lost: the
// braced-initializer probe stops at the empty member, but the brace/paren
// condition counts it, so that result is kept.
struct trailing_empty
{
    int first;
    int second;
    empty marker;
};

static_assert(hpx::traits::detail::arity<trailing_empty>().value == 3);
static_assert(hpx::traits::has_struct_serialization<trailing_empty>::value);

struct middle_empty
{
    int first;
    int second;
    empty marker;
    int last;
};

static_assert(hpx::traits::detail::arity<middle_empty>().value == 4);
static_assert(hpx::traits::has_struct_serialization<middle_empty>::value);

// The elements of the array must not be counted separately.
static_assert(hpx::traits::detail::arity<array_and_tail>().value == 2);
static_assert(hpx::traits::has_struct_serialization<array_and_tail>::value);

struct array_and_struct
{
    int values[3];
    A a;
};

static_assert(hpx::traits::detail::arity<array_and_struct>().value == 2);

// A member with an explicit default constructor can't be initialized from empty
// braces.
struct explicit_default
{
    int value = 0;

    explicit explicit_default() = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & value;
        // clang-format on
    }
};

struct explicit_and_struct
{
    explicit_default first;
    A second;
};

HPX_IS_NOT_BITWISE_SERIALIZABLE(explicit_and_struct)

struct struct_and_explicit
{
    A first;
    explicit_default second;
};

static_assert(hpx::traits::detail::arity<explicit_and_struct>().value == 2);
static_assert(hpx::traits::detail::arity<struct_and_explicit>().value == 2);
static_assert(
    hpx::traits::has_struct_serialization<explicit_and_struct>::value);

// The braced probe also stops at a member it cannot initialize from a single
// braced wildcard, a reference to a non-copyable type for instance. Such a
// member must not be mistaken for the end of the members, which would report
// an arity that is too small.
inline std::unique_ptr<int> reference_backing;

struct with_reference_member
{
    std::optional<int> first;
    int& required;
    std::unique_ptr<int>& later = reference_backing;
    int tail;
};

static_assert(
    !hpx::traits::has_struct_serialization<with_reference_member>::value);

// An empty member next to a std::optional cannot be counted: the braced probe
// stops at the empty member, while the brace/paren condition stops at the
// optional. The braced count is a prefix only then, and the brace/paren count
// is smaller still, so the type has no arity and gets no structured binding.
struct with_optional_and_empty
{
    int first;
    std::optional<int> value;
    empty marker;
    std::string tail;
};

static_assert(
    !hpx::traits::has_struct_serialization<with_optional_and_empty>::value);

struct with_sixteen_members
{
    int value0;
    int value1;
    int value2;
    int value3;
    int value4;
    int value5;
    int value6;
    int value7;
    int value8;
    int value9;
    int value10;
    int value11;
    int value12;
    int value13;
    int value14;
    int value15;
};

// Arity is capped at 15, so a 16-member struct must not be reported
// as serializable with a smaller arity.
static_assert(
    !hpx::traits::has_struct_serialization<with_sixteen_members>::value);

struct with_mixed_sixteen_members
{
    int value0;
    int value1;
    int value2;
    int value3;
    int value4;
    int value5;
    int value6;
    int value7;
    int value8;
    int value9;
    int value10;
    int value11;
    int value12;
    int value13;
    std::optional<int> optional_value;
    std::string last;
};

static_assert(
    !hpx::traits::has_struct_serialization<with_mixed_sixteen_members>::value);

struct with_public_members_and_constructor
{
    int first = 0;
    int second = 0;

    with_public_members_and_constructor() = default;
    with_public_members_and_constructor(int first, int second)
      : first(first)
      , second(second)
    {
    }
};

static_assert(!std::is_aggregate_v<with_public_members_and_constructor>);
static_assert(
    hpx::traits::detail::arity<with_public_members_and_constructor>().value ==
    2);
static_assert(hpx::traits::has_struct_serialization<
    with_public_members_and_constructor>::value);

struct with_optional_constructor
{
    int first;
    int second;

    with_optional_constructor() = default;
    with_optional_constructor(int first, int second)
      : first(first)
      , second(second)
    {
    }
    with_optional_constructor(std::optional<int> first, int second, int)
      : first(first.value_or(0))
      , second(second)
    {
    }
};

static_assert(!std::is_aggregate_v<with_optional_constructor>);
static_assert(
    hpx::traits::detail::arity<with_optional_constructor>().value == 2);
static_assert(
    hpx::traits::has_struct_serialization<with_optional_constructor>::value);

struct with_defaulted_third_constructor
{
    int first;
    int second;
    int third;

    with_defaulted_third_constructor() = default;
    with_defaulted_third_constructor(int first, int second, int third = 0)
      : first(first)
      , second(second)
      , third(third)
    {
    }
};

static_assert(!std::is_aggregate_v<with_defaulted_third_constructor>);
static_assert(
    hpx::traits::detail::arity<with_defaulted_third_constructor>().value == 3);
static_assert(hpx::traits::has_struct_serialization<
    with_defaulted_third_constructor>::value);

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

    G g;
    g.data.data.text = "test_string";
    HPX_TEST_EQ(round_trip(g).data.data.text, g.data.data.text);
}

void test_optional_members()
{
    with_optional const original{42, std::vector<std::uint64_t>{1, 2, 3}, 7};
    auto restored = round_trip(original);
    HPX_TEST_EQ(restored.type, original.type);
    HPX_TEST(restored.id_positions == original.id_positions);
    HPX_TEST_EQ(restored.generation, original.generation);

    with_optional_scalar const scalar{1, std::optional<int>{42}, 3};
    auto scalar_restored = round_trip(scalar);
    HPX_TEST_EQ(scalar_restored.first, scalar.first);
    HPX_TEST(scalar_restored.value == scalar.value);
    HPX_TEST_EQ(scalar_restored.last, scalar.last);

    with_many_optionals const many{
        std::optional<int>{1}, std::nullopt, std::optional<int>{3}, 4};
    auto many_restored = round_trip(many);
    HPX_TEST(many_restored.first == many.first);
    HPX_TEST(many_restored.second == many.second);
    HPX_TEST(many_restored.third == many.third);
    HPX_TEST_EQ(many_restored.last, many.last);

    with_single_optional const single{std::optional<int>{42}};
    auto single_restored = round_trip(single);
    HPX_TEST(single_restored.value == single.value);

    with_variant const variant{std::string{"text"}, 42};
    auto variant_restored = round_trip(variant);
    HPX_TEST(variant_restored.value == variant.value);
    HPX_TEST_EQ(variant_restored.last, variant.last);

    with_optional_and_variant const mixed{
        std::optional<int>{1}, std::string{"text"}};
    auto mixed_restored = round_trip(mixed);
    HPX_TEST(mixed_restored.first == mixed.first);
    HPX_TEST(mixed_restored.second == mixed.second);

    with_variant_and_optional const mixed_reversed{
        std::string{"text"}, std::optional<int>{42}};
    auto mixed_reversed_restored = round_trip(mixed_reversed);
    HPX_TEST(mixed_reversed_restored.first == mixed_reversed.first);
    HPX_TEST(mixed_reversed_restored.second == mixed_reversed.second);

    trailing_empty const trailing{7, 8, {}};
    auto trailing_restored = round_trip(trailing);
    HPX_TEST_EQ(trailing_restored.first, trailing.first);
    HPX_TEST_EQ(trailing_restored.second, trailing.second);

    middle_empty const middle{7, 8, {}, 9};
    auto middle_restored = round_trip(middle);
    HPX_TEST_EQ(middle_restored.first, middle.first);
    HPX_TEST_EQ(middle_restored.second, middle.second);
    HPX_TEST_EQ(middle_restored.last, middle.last);

    array_and_tail const array_value{{1, 2, 3}, 4};
    auto array_restored = round_trip(array_value);
    HPX_TEST_EQ(array_restored.values[0], array_value.values[0]);
    HPX_TEST_EQ(array_restored.values[1], array_value.values[1]);
    HPX_TEST_EQ(array_restored.values[2], array_value.values[2]);
    HPX_TEST_EQ(array_restored.tail, array_value.tail);

    explicit_and_struct explicit_value;
    explicit_value.first.value = 5;
    explicit_value.second = A{"test_string", 1234.8281, -1919};
    auto explicit_restored = round_trip(explicit_value);
    HPX_TEST_EQ(explicit_restored.first.value, explicit_value.first.value);
    HPX_TEST(explicit_restored.second == explicit_value.second);

    with_public_members_and_constructor const constructed{7, 8};
    auto constructed_restored = round_trip(constructed);
    HPX_TEST_EQ(constructed_restored.first, constructed.first);
    HPX_TEST_EQ(constructed_restored.second, constructed.second);

    with_optional_constructor const optional_constructed{7, 8};
    auto optional_constructed_restored = round_trip(optional_constructed);
    HPX_TEST_EQ(
        optional_constructed_restored.first, optional_constructed.first);
    HPX_TEST_EQ(
        optional_constructed_restored.second, optional_constructed.second);

    with_defaulted_third_constructor const defaulted_third{7, 8, 9};
    auto defaulted_third_restored = round_trip(defaulted_third);
    HPX_TEST_EQ(defaulted_third_restored.first, defaulted_third.first);
    HPX_TEST_EQ(defaulted_third_restored.second, defaulted_third.second);
    HPX_TEST_EQ(defaulted_third_restored.third, defaulted_third.third);
}

int main()
{
    test_single_member();
    test_optional_members();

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
