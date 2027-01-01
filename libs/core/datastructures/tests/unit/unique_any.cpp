////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2013 Shuangyang Yang
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>

#include "small_big_object.hpp"

namespace {

    struct move_only_pair
    {
        int a = 0;
        int b = 0;

        move_only_pair() = default;
        move_only_pair(int x, int y)
          : a(x)
          , b(y)
        {
        }
        move_only_pair(std::initializer_list<int> il, int scale = 1)
        {
            for (int v : il)
            {
                a += v * scale;
            }
            b = static_cast<int>(il.size());
        }

        move_only_pair(move_only_pair const&) = delete;
        move_only_pair& operator=(move_only_pair const&) = delete;
        move_only_pair(move_only_pair&&) = default;
        move_only_pair& operator=(move_only_pair&&) = default;

        friend std::ostream& operator<<(
            std::ostream& os, move_only_pair const& p)
        {
            return os << p.a << ':' << p.b;
        }
        friend std::istream& operator>>(std::istream& is, move_only_pair& p)
        {
            char sep = 0;
            return is >> p.a >> sep >> p.b;
        }
    };

    struct throwing_move_only
    {
        std::uint64_t a = 0;
        std::uint64_t b = 0;
        bool throw_on_move = false;

        explicit throwing_move_only(std::uint64_t v, bool thr = false)
          : a(v)
          , b(v + 1)
          , throw_on_move(thr)
        {
        }

        throwing_move_only(throwing_move_only const&) = delete;
        throwing_move_only& operator=(throwing_move_only const&) = delete;

        throwing_move_only(throwing_move_only&& other)
          : a(other.a)
          , b(other.b)
          , throw_on_move(other.throw_on_move)
        {
            if (throw_on_move)
            {
                throw std::runtime_error("move failed");
            }
        }

        throwing_move_only& operator=(throwing_move_only&&) = default;

        friend std::ostream& operator<<(
            std::ostream& os, throwing_move_only const& v)
        {
            return os << v.a;
        }
        friend std::istream& operator>>(std::istream& is, throwing_move_only& v)
        {
            return is >> v.a;
        }
    };

    void test_unique_any_in_place()
    {
        // 0-arg in-place construction must construct T, not store
        // std::in_place_type_t<T>
        {
            hpx::unique_any_nonser u(std::in_place_type<std::unique_ptr<int>>);
            HPX_TEST(u.type() == typeid(std::unique_ptr<int>));
            HPX_TEST(hpx::any_cast<std::unique_ptr<int> const&>(u) == nullptr);
        }

        // 1-arg pointer in-place construction must take ownership of the
        // pointer rather than discarding it via a void* SFINAE parameter
        {
            auto u =
                hpx::make_unique_any_nonser<std::unique_ptr<int>>(new int(42));
            HPX_TEST(u.type() == typeid(std::unique_ptr<int>));
            HPX_TEST_EQ(*hpx::any_cast<std::unique_ptr<int> const&>(u), 42);
        }

        // multi-arg and initializer_list in-place construction for move-only T
        {
            auto u1 = hpx::make_unique_any_nonser<move_only_pair>(10, 20);
            HPX_TEST_EQ(hpx::any_cast<move_only_pair const&>(u1).a, 10);
            HPX_TEST_EQ(hpx::any_cast<move_only_pair const&>(u1).b, 20);

            auto u2 =
                hpx::make_unique_any_nonser<move_only_pair, int>({1, 2, 3}, 5);
            HPX_TEST_EQ(hpx::any_cast<move_only_pair const&>(u2).a, 30);
            HPX_TEST_EQ(hpx::any_cast<move_only_pair const&>(u2).b, 3);

            auto su =
                hpx::util::make_streamable_unique_any_nonser<move_only_pair,
                    char>({2, 4}, 3);
            std::stringstream ss;
            ss << su;
            HPX_TEST_EQ(ss.str(), std::string("18:2"));
        }

        // throwing move assignment on streamable_unique_any_nonser must
        // propagate instead of calling std::terminate
        {
            hpx::util::streamable_unique_any_nonser su(
                throwing_move_only(7, false));
            bool caught = false;
            try
            {
                su = throwing_move_only(99, true);
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(hpx::any_cast<throwing_move_only const&>(su).a,
                std::uint64_t(7));
        }
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_unique_any_in_place();

    {
        hpx::util::streamable_unique_any_nonser any1(big_object(30, 40));
        std::stringstream buffer;

        buffer << any1;

        HPX_TEST_EQ(buffer.str(), "3040");
    }

    // non serializable version
    {
        // test equality
        {
            hpx::unique_any_nonser any1_nonser(7), any2_nonser(7),
                any3_nonser(10), any4_nonser(std::string("seven"));

            HPX_TEST_EQ(hpx::any_cast<int>(any1_nonser), 7);
            HPX_TEST_NEQ(hpx::any_cast<int>(any1_nonser), 10);
            HPX_TEST_NEQ(hpx::any_cast<int>(any1_nonser), 10.0f);
            HPX_TEST_EQ(hpx::any_cast<int>(any1_nonser),
                hpx::any_cast<int>(any1_nonser));
            HPX_TEST_EQ(hpx::any_cast<int>(any1_nonser),
                hpx::any_cast<int>(any2_nonser));
            HPX_TEST(any1_nonser.type() == any3_nonser.type());
            HPX_TEST(any1_nonser.type() != any4_nonser.type());

            std::string long_str =
                std::string("This is a looooooooooooooooooooooooooong string");
            std::string other_str = std::string("a different string");
            any1_nonser = long_str;
            any2_nonser = std::move(any1_nonser);
            any3_nonser = other_str;
            any4_nonser = 10.0f;

            HPX_TEST_EQ(hpx::any_cast<std::string>(any2_nonser), long_str);
            HPX_TEST_NEQ(hpx::any_cast<std::string>(any2_nonser), other_str);
            HPX_TEST(any2_nonser.type() == typeid(std::string));
            HPX_TEST(hpx::any_cast<std::string>(any2_nonser) ==
                hpx::any_cast<std::string>(any2_nonser));
            HPX_TEST(any2_nonser.type() == any3_nonser.type());
            HPX_TEST(any2_nonser.type() != any4_nonser.type());
        }

        {
            if (sizeof(small_object) <= sizeof(void*))
                std::cout << "object is small\n";
            else
                std::cout << "object is large\n";

            small_object const f(17);

            hpx::unique_any_nonser any1_nonser(f);
            hpx::unique_any_nonser any2_nonser(std::move(any1_nonser));
            HPX_TEST(!any1_nonser.has_value());    // NOLINT

            hpx::unique_any_nonser any3_nonser(f);
            hpx::unique_any_nonser any4_nonser = std::move(any3_nonser);
            HPX_TEST(!any3_nonser.has_value());    // NOLINT

            HPX_TEST_EQ((hpx::any_cast<small_object>(any2_nonser))(4),
                uint64_t(17 + 4));
            HPX_TEST_EQ((hpx::any_cast<small_object>(any4_nonser))(6),
                uint64_t(17 + 6));
        }

        {
            if (sizeof(big_object) <= sizeof(void*))
                std::cout << "object is small\n";
            else
                std::cout << "object is large\n";

            big_object const f(5, 12);

            hpx::unique_any_nonser any1_nonser(f);
            hpx::unique_any_nonser any2_nonser(std::move(any1_nonser));
            HPX_TEST(!any1_nonser.has_value());    // NOLINT

            hpx::unique_any_nonser any3_nonser(f);
            hpx::unique_any_nonser any4_nonser = std::move(any3_nonser);
            HPX_TEST(!any3_nonser.has_value());    // NOLINT

            HPX_TEST_EQ((hpx::any_cast<big_object>(any2_nonser))(5, 6),
                uint64_t(5 + 12 + 5 + 6));
            HPX_TEST_EQ((hpx::any_cast<big_object>(any4_nonser))(7, 8),
                uint64_t(5 + 12 + 7 + 8));
        }

        // move semantics
        {
            hpx::unique_any_nonser any1(5);
            HPX_TEST(any1.has_value());
            hpx::unique_any_nonser any2(std::move(any1));
            HPX_TEST(any2.has_value());
            HPX_TEST(!any1.has_value());    // NOLINT
        }

        {
            hpx::unique_any_nonser any1(5);
            HPX_TEST(any1.has_value());
            hpx::unique_any_nonser any2;
            HPX_TEST(!any2.has_value());

            any2 = std::move(any1);
            HPX_TEST(any2.has_value());
            HPX_TEST(!any1.has_value());    // NOLINT
        }
    }

    return hpx::util::report_errors();
}
