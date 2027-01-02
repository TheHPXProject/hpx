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

///////////////////////////////////////////////////////////////////////////////
// hpx::any_cast<T> of a const or an rvalue any returns a T, as std::any_cast
// does, not a reference into the any
namespace {

    std::string const long_text(100, 'x');

    hpx::any_nonser make_any()
    {
        return hpx::any_nonser(long_text);
    }

    // counts how often it is copy or move constructed
    struct counted
    {
        static inline int copies = 0;
        static inline int moves = 0;

        counted() = default;
        counted(counted const&)
        {
            ++copies;
        }
        counted(counted&&) noexcept
        {
            ++moves;
        }
        counted& operator=(counted const&) = default;
        counted& operator=(counted&&) = default;
        ~counted() = default;
    };

    void test_any_cast_returns_value()
    {
        // the result outlives the temporary any (it used to dangle)
        {
            auto const& s = hpx::any_cast<std::string>(make_any());
            HPX_TEST_EQ(s, long_text);
        }

        // the result doesn't change with the any
        {
            hpx::any_nonser a(long_text);
            hpx::any_nonser const& ca = a;
            auto const& s = hpx::any_cast<std::string>(ca);
            a = hpx::any_nonser(42);
            HPX_TEST_EQ(s, long_text);
        }

        // a reference to const still refers to the value in the any
        {
            hpx::any_nonser const a(long_text);
            std::string const& s = hpx::any_cast<std::string const&>(a);
            HPX_TEST_EQ(&s, hpx::any_cast<std::string>(&a));
        }

        // an rvalue any is moved from, not copied
        {
            hpx::any_nonser a(counted{});
            counted::copies = 0;
            counted::moves = 0;
            counted c = hpx::any_cast<counted>(std::move(a));
            HPX_TEST_EQ(counted::copies, 0);
            HPX_TEST_EQ(counted::moves, 1);

            counted const& cc = hpx::any_cast<counted const&>(a);
            HPX_TEST_EQ(counted::copies, 0);
            HPX_TEST_EQ(counted::moves, 1);
            (void) c;
            (void) cc;
        }

        {
            hpx::any_nonser a(long_text);
            std::string s = hpx::any_cast<std::string>(std::move(a));
            HPX_TEST_EQ(s, long_text);
            HPX_TEST(a.has_value());    // NOLINT
        }

        // a move-only value can be taken out of a unique any
        {
            hpx::unique_any_nonser a(std::make_unique<int>(42));
            auto p = hpx::any_cast<std::unique_ptr<int>>(std::move(a));
            HPX_TEST(p != nullptr);
            HPX_TEST_EQ(*p, 42);
            HPX_TEST(a.has_value());    // NOLINT
            HPX_TEST(hpx::any_cast<std::unique_ptr<int>>(&a)->get() == nullptr);
        }

        // a wrong type throws
        {
            hpx::any_nonser const a(42);
            bool caught = false;
            try
            {
                [[maybe_unused]] auto s = hpx::any_cast<std::string>(a);
            }
            catch (hpx::bad_any_cast const&)
            {
                caught = true;
            }
            HPX_TEST(caught);

            caught = false;
            try
            {
                [[maybe_unused]] auto s =
                    hpx::any_cast<std::string>(hpx::any_nonser(42));
            }
            catch (hpx::bad_any_cast const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
        }
    }

    struct init_list_only
    {
        int sum = 0;

        init_list_only(std::initializer_list<int> il)
        {
            for (int v : il)
            {
                sum += v;
            }
        }

        init_list_only(std::initializer_list<int> il, int factor)
        {
            for (int v : il)
            {
                sum += v * factor;
            }
        }
    };

    struct no_default_ctor
    {
        int x;
        explicit no_default_ctor(int v)
          : x(v)
        {
        }
    };

    struct throwing_copy
    {
        int tag = 0;
        bool should_throw = false;

        explicit throwing_copy(int t, bool thr = false)
          : tag(t)
          , should_throw(thr)
        {
        }

        throwing_copy(throwing_copy const& other)
          : tag(other.tag)
          , should_throw(other.should_throw)
        {
            if (should_throw)
            {
                throw std::runtime_error("copy failed");
            }
        }

        throwing_copy& operator=(throwing_copy const&) = default;

        friend std::ostream& operator<<(
            std::ostream& os, throwing_copy const& v)
        {
            return os << v.tag;
        }
        friend std::istream& operator>>(std::istream& is, throwing_copy& v)
        {
            return is >> v.tag;
        }
    };

    struct wide_big_streamable
    {
        std::uint64_t a = 0;
        std::uint64_t b = 0;

        friend std::wostream& operator<<(
            std::wostream& os, wide_big_streamable const& v)
        {
            return os << v.a << L',' << v.b;
        }
        friend std::wistream& operator>>(
            std::wistream& is, wide_big_streamable& v)
        {
            wchar_t comma = 0;
            return is >> v.a >> comma >> v.b;
        }
    };

    void test_in_place_and_streamable_assignment()
    {
        static_assert(!std::is_constructible_v<hpx::any_nonser,
            std::in_place_type_t<no_default_ctor>>);
        static_assert(!std::is_constructible_v<hpx::util::streamable_any_nonser,
            std::in_place_type_t<no_default_ctor>>);

        // initializer_list in-place construction without default constructor
        {
            hpx::any_nonser a1(std::in_place_type<init_list_only>, {1, 2, 3});
            HPX_TEST_EQ(hpx::any_cast<init_list_only const&>(a1).sum, 6);

            auto a2 = hpx::make_any_nonser<init_list_only, int>({1, 2, 3}, 10);
            HPX_TEST_EQ(hpx::any_cast<init_list_only const&>(a2).sum, 60);
        }

        // throwing assignment on streamable_any_nonser must propagate and keep
        // the existing value intact instead of calling std::terminate
        {
            hpx::util::streamable_any_nonser sa(throwing_copy(11, false));
            throwing_copy bad(99, true);
            bool caught = false;
            try
            {
                sa = bad;
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(hpx::any_cast<throwing_copy const&>(sa).tag, 11);
        }

        // wide streaming on large object exercises streaming_base<..., wchar_t>
        {
            hpx::util::streamable_wany_nonser wa(wide_big_streamable{12, 34});
            std::wstringstream wss;
            wss << wa;
            HPX_TEST(wss.str() == L"12,34");
        }
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_any_cast_returns_value();
    test_in_place_and_streamable_assignment();

    {
        hpx::util::streamable_any_nonser any1(big_object(30, 40));
        std::stringstream buffer;

        buffer << any1;

        HPX_TEST(buffer.str() == "3040");
    }

    // non serializable version
    {
        // test equality
        {
            hpx::any_nonser any1_nonser(7), any2_nonser(7), any3_nonser(10),
                any4_nonser(std::string("seven"));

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
            any2_nonser = any1_nonser;
            any3_nonser = other_str;
            any4_nonser = 10.0f;

            HPX_TEST_EQ(hpx::any_cast<std::string>(any1_nonser), long_str);
            HPX_TEST_NEQ(hpx::any_cast<std::string>(any1_nonser), other_str);
            HPX_TEST(any1_nonser.type() == typeid(std::string));
            HPX_TEST(hpx::any_cast<std::string>(any1_nonser) ==
                hpx::any_cast<std::string>(any1_nonser));
            HPX_TEST(hpx::any_cast<std::string>(any1_nonser) ==
                hpx::any_cast<std::string>(any2_nonser));
            HPX_TEST(any1_nonser.type() == any3_nonser.type());
            HPX_TEST(any1_nonser.type() != any4_nonser.type());
        }

        {
            if (sizeof(small_object) <= sizeof(void*))
                std::cout << "object is small\n";
            else
                std::cout << "object is large\n";

            small_object const f(17);

            hpx::any_nonser any1_nonser(f);
            hpx::any_nonser any2_nonser(any1_nonser);
            hpx::any_nonser any3_nonser = any1_nonser;

            HPX_TEST_EQ((hpx::any_cast<small_object>(any1_nonser))(2),
                uint64_t(17 + 2));
            HPX_TEST_EQ((hpx::any_cast<small_object>(any2_nonser))(4),
                uint64_t(17 + 4));
            HPX_TEST_EQ((hpx::any_cast<small_object>(any3_nonser))(6),
                uint64_t(17 + 6));
        }

        {
            if (sizeof(big_object) <= sizeof(void*))
                std::cout << "object is small\n";
            else
                std::cout << "object is large\n";

            big_object const f(5, 12);

            hpx::any_nonser any1_nonser(f);
            hpx::any_nonser any2_nonser(any1_nonser);
            hpx::any_nonser any3_nonser = any1_nonser;

            HPX_TEST_EQ((hpx::any_cast<big_object>(any1_nonser))(3, 4),
                uint64_t(5 + 12 + 3 + 4));
            HPX_TEST_EQ((hpx::any_cast<big_object>(any2_nonser))(5, 6),
                uint64_t(5 + 12 + 5 + 6));
            HPX_TEST_EQ((hpx::any_cast<big_object>(any3_nonser))(7, 8),
                uint64_t(5 + 12 + 7 + 8));
        }

        // move semantics
        {
            hpx::any_nonser any1(5);
            HPX_TEST(any1.has_value());
            hpx::any_nonser any2(std::move(any1));
            HPX_TEST(any2.has_value());
            HPX_TEST(!any1.has_value());    // NOLINT
        }

        {
            hpx::any_nonser any1(5);
            HPX_TEST(any1.has_value());
            hpx::any_nonser any2;
            HPX_TEST(!any2.has_value());

            any2 = std::move(any1);
            HPX_TEST(any2.has_value());
            HPX_TEST(!any1.has_value());    // NOLINT
        }
    }

    return hpx::util::report_errors();
}
