//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::traits::has_custom_iter_swap_v and has_custom_iter_move_v follow the
// rules of std::ranges::iter_swap and std::ranges::iter_move

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#include <array>
#include <iterator>
#include <span>
#include <string>
#include <vector>

using hpx::traits::has_custom_iter_move_v;
using hpx::traits::has_custom_iter_swap_v;

namespace custom {

    // iterators with an iter_swap and an iter_move of their own, found by
    // argument-dependent lookup: as free functions for a pair of different
    // iterator types, and as hidden friends
    template <int Tag>
    struct iterator
    {
        int* p;
    };

    template <int Tag1, int Tag2>
    void iter_swap(iterator<Tag1>, iterator<Tag2>)
    {
    }

    template <int Tag>
    int&& iter_move(iterator<Tag> it)
    {
        return static_cast<int&&>(*it.p);
    }

    struct friend_iterator
    {
        int* p;

        friend void iter_swap(friend_iterator, friend_iterator) {}
        friend int&& iter_move(friend_iterator it)
        {
            return static_cast<int&&>(*it.p);
        }
    };

    // customizations for one value category only: iter_swap for an rvalue
    // and an lvalue, as std::ranges::iter_swap(first++, --last) passes them,
    // iter_move for rvalues
    struct category_iterator
    {
        int* p;

        friend void iter_swap(category_iterator&&, category_iterator&) {}
        friend int&& iter_move(category_iterator&& it)
        {
            return static_cast<int&&>(*it.p);
        }
    };

    // a union is a class type for the customization points
    union union_iterator
    {
        int* p;

        friend void iter_swap(union_iterator, union_iterator) {}
        friend int&& iter_move(union_iterator it)
        {
            return static_cast<int&&>(*it.p);
        }
    };

    // an iterator in the same namespace without either
    struct plain_iterator
    {
        int* p;
    };
}    // namespace custom

static_assert(has_custom_iter_swap_v<custom::iterator<0>, custom::iterator<0>>);
static_assert(has_custom_iter_swap_v<custom::iterator<0>, custom::iterator<1>>);
static_assert(
    has_custom_iter_swap_v<custom::friend_iterator, custom::friend_iterator>);
static_assert(has_custom_iter_move_v<custom::iterator<0>>);
static_assert(has_custom_iter_move_v<custom::friend_iterator>);

static_assert(has_custom_iter_swap_v<custom::category_iterator,
    custom::category_iterator>);
static_assert(has_custom_iter_move_v<custom::category_iterator>);
static_assert(
    has_custom_iter_swap_v<custom::union_iterator, custom::union_iterator>);
static_assert(has_custom_iter_move_v<custom::union_iterator>);

// an iter_swap for one pair doesn't cover another
static_assert(!has_custom_iter_swap_v<custom::iterator<0>, int*>);
static_assert(
    !has_custom_iter_swap_v<custom::friend_iterator, custom::iterator<0>>);

static_assert(
    !has_custom_iter_swap_v<custom::plain_iterator, custom::plain_iterator>);
static_assert(!has_custom_iter_move_v<custom::plain_iterator>);

// the iterators of the standard library's containers and pointers use the
// default exchange and move (the generic std::iter_swap doesn't count)
static_assert(!has_custom_iter_swap_v<int*, int*>);
static_assert(!has_custom_iter_move_v<int*>);
static_assert(!has_custom_iter_swap_v<std::vector<int>::iterator,
    std::vector<int>::iterator>);
static_assert(!has_custom_iter_swap_v<std::vector<int>::iterator, int*>);
static_assert(!has_custom_iter_move_v<std::vector<int>::iterator>);
static_assert(!has_custom_iter_swap_v<std::array<double, 4>::iterator,
    std::array<double, 4>::iterator>);
static_assert(!has_custom_iter_move_v<std::array<double, 4>::iterator>);
static_assert(!has_custom_iter_swap_v<std::span<float>::iterator,
    std::span<float>::iterator>);
static_assert(!has_custom_iter_move_v<std::span<float>::iterator>);
static_assert(
    !has_custom_iter_swap_v<std::string::iterator, std::string::iterator>);
static_assert(!has_custom_iter_move_v<std::string::iterator>);

// the iterator adaptors that forward to their base have their own
static_assert(has_custom_iter_swap_v<std::reverse_iterator<int*>,
    std::reverse_iterator<int*>>);
static_assert(has_custom_iter_move_v<std::move_iterator<int*>>);

int main(int, char*[]) {}
