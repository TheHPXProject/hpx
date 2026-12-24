//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::traits::needs_preprocessing: which types a parcel can be saved with
// in one pass, as access::serialize dispatches them.

#include <hpx/config.hpp>
#include <hpx/datastructures/serialization/dynamic_bitset.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/serialization/array.hpp>
#include <hpx/serialization/bitset.hpp>
#include <hpx/serialization/chrono.hpp>
#include <hpx/serialization/complex.hpp>
#include <hpx/serialization/error_code.hpp>
#include <hpx/serialization/list.hpp>
#include <hpx/serialization/map.hpp>
#include <hpx/serialization/serialize_buffer.hpp>
#include <hpx/serialization/set.hpp>
#include <hpx/serialization/std_tuple.hpp>
#include <hpx/serialization/string.hpp>
#include <hpx/serialization/unordered_map.hpp>
#include <hpx/serialization/unordered_set.hpp>
#include <hpx/serialization/valarray.hpp>
#include <hpx/serialization/variant.hpp>
#include <hpx/serialization/vector.hpp>

#include <array>
#include <bitset>
#include <chrono>
#include <complex>
#include <cstddef>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <valarray>
#include <variant>
#include <vector>

using hpx::traits::needs_preprocessing_v;

namespace test {

    // a type with a serialize function of its own: may defer
    struct intrusive
    {
        std::vector<int> v;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & v;
        }
    };

    struct non_intrusive
    {
        std::vector<int> v;
    };

    template <typename Archive>
    void serialize(Archive& ar, non_intrusive& t, unsigned)
    {
        ar & t.v;
    }

    // ...unless it says otherwise
    struct says_no
    {
        std::vector<int> v;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & v;
        }
    };

    struct empty
    {
    };

    // serialized member by member
    struct plain_members
    {
        int i;
        double d;
        std::string s;
        std::vector<double> v;
    };

    struct member_that_defers
    {
        int i;
        intrusive x;
    };

    // a function object that saves nothing
    struct callable
    {
        template <typename... Ts>
        void operator()(Ts&&...) const
        {
        }
    };

    // trivially copyable, but saved through its serialize function
    struct trivial_intrusive
    {
        int i;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & i;
        }
    };

    // an allocator that saves its state
    struct allocator_with_state : std::allocator<char>
    {
        int id = 0;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & id;
        }
    };

    // a recursive type: the trait mustn't instantiate itself for node
    struct node
    {
        std::vector<node> children;
        int value;
    };
}    // namespace test

// serialized member by member also if all types are bitwise serializable
// (HPX_SERIALIZATION_WITH_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
HPX_IS_NOT_BITWISE_SERIALIZABLE(test::plain_members)
HPX_IS_NOT_BITWISE_SERIALIZABLE(test::member_that_defers)
HPX_IS_NOT_BITWISE_SERIALIZABLE(test::node)

template <>
struct hpx::traits::needs_preprocessing<test::says_no> : std::false_type
{
};

// bitwise serializable and empty types, strings
static_assert(!needs_preprocessing_v<int>);
static_assert(!needs_preprocessing_v<double const&>);
static_assert(!needs_preprocessing_v<test::empty>);
static_assert(!needs_preprocessing_v<std::string>);

// other standard types (and hpx::error_code) saved as plain values
static_assert(!needs_preprocessing_v<std::chrono::milliseconds>);
static_assert(!needs_preprocessing_v<std::chrono::steady_clock::time_point>);
static_assert(!needs_preprocessing_v<std::complex<double>>);
static_assert(!needs_preprocessing_v<std::bitset<17>>);
static_assert(!needs_preprocessing_v<std::valarray<float>>);
static_assert(!needs_preprocessing_v<hpx::error_code>);

// a serialize function of its own, unless specialized
static_assert(needs_preprocessing_v<test::intrusive>);
static_assert(needs_preprocessing_v<test::non_intrusive>);
static_assert(!needs_preprocessing_v<test::says_no>);

// fixed layouts look at their elements
static_assert(!needs_preprocessing_v<std::array<double, 4>>);
static_assert(needs_preprocessing_v<std::array<test::intrusive, 2>>);
static_assert(!needs_preprocessing_v<hpx::serialization::array<double>>);
static_assert(
    needs_preprocessing_v<hpx::serialization::array<test::intrusive>>);
static_assert(!needs_preprocessing_v<double[4]>);
static_assert(needs_preprocessing_v<test::intrusive[2]>);
static_assert(!needs_preprocessing_v<std::pair<int, std::string>>);
static_assert(needs_preprocessing_v<std::pair<int, test::intrusive>>);
static_assert(!needs_preprocessing_v<std::tuple<int, std::vector<double>>>);
static_assert(needs_preprocessing_v<std::tuple<int, test::intrusive>>);
static_assert(!needs_preprocessing_v<std::variant<int, std::string>>);
static_assert(needs_preprocessing_v<std::variant<int, test::intrusive>>);

// containers that may hold incomplete types: only plain elements
static_assert(!needs_preprocessing_v<std::vector<double>>);
static_assert(!needs_preprocessing_v<std::vector<bool>>);
static_assert(!needs_preprocessing_v<std::vector<std::string>>);
static_assert(!needs_preprocessing_v<std::list<int>>);
static_assert(!needs_preprocessing_v<std::map<int, std::string>>);
static_assert(!needs_preprocessing_v<std::multimap<int, double>>);
static_assert(!needs_preprocessing_v<std::multiset<std::string>>);
static_assert(
    !needs_preprocessing_v<std::unordered_multimap<int, std::string>>);
static_assert(!needs_preprocessing_v<std::unordered_multiset<int>>);
static_assert(needs_preprocessing_v<std::multiset<test::intrusive>>);
static_assert(needs_preprocessing_v<std::vector<std::vector<double>>>);
static_assert(needs_preprocessing_v<std::vector<test::says_no>>);
static_assert(needs_preprocessing_v<std::map<int, test::intrusive>>);
static_assert(needs_preprocessing_v<std::list<test::trivial_intrusive>>);
static_assert(needs_preprocessing_v<std::vector<test::trivial_intrusive>>);
static_assert(
    !needs_preprocessing_v<hpx::serialization::serialize_buffer<char>>);
static_assert(needs_preprocessing_v<
    hpx::serialization::serialize_buffer<char, test::allocator_with_state>>);

// wrappers around callables answer from the callable and the arguments
static_assert(!needs_preprocessing_v<decltype(hpx::bind(
        test::callable{}, 1, std::string(), hpx::placeholders::_1))>);
static_assert(needs_preprocessing_v<decltype(hpx::bind(
        test::callable{}, test::intrusive{}, hpx::placeholders::_1))>);
static_assert(
    !needs_preprocessing_v<decltype(hpx::bind_front(test::callable{}, 1.0))>);
static_assert(needs_preprocessing_v<decltype(hpx::bind_back(
        test::callable{}, test::intrusive{}))>);
static_assert(!needs_preprocessing_v<decltype(hpx::util::deferred_call(
        test::callable{}, std::vector<double>{}))>);
static_assert(
    !needs_preprocessing_v<decltype(hpx::util::one_shot(test::callable{}))>);

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
static_assert(!needs_preprocessing_v<decltype(hpx::annotated_function(
        test::callable{}, "callable"))>);
#endif

// other core types
static_assert(!needs_preprocessing_v<hpx::detail::dynamic_bitset<>>);
static_assert(!needs_preprocessing_v<
    hpx::parallel::util::in_out_result<std::size_t, std::size_t>>);
static_assert(
    !needs_preprocessing_v<hpx::parallel::util::min_max_result<double>>);
static_assert(needs_preprocessing_v<
    hpx::parallel::util::in_fun_result<std::size_t, test::intrusive>>);

// structs serialized member by member
static_assert(!needs_preprocessing_v<test::plain_members>);
static_assert(needs_preprocessing_v<test::member_that_defers>);
static_assert(needs_preprocessing_v<test::node>);

int main()
{
    // a type the trait answers false for is saved without deferring
    std::vector<char> buffer;
    hpx::serialization::output_archive oarchive(buffer);
    oarchive.enable_optimistic_save();

    test::plain_members const value{1, 2.0, "three", {4.0, 5.0}};
    oarchive << value << std::map<int, std::string>{{1, "one"}};
    HPX_TEST(!oarchive.needs_await());

    return hpx::util::report_errors();
}
