////////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2013 Shuangyang Yang
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
////////////////////////////////////////////////////////////////////////////////

#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/testing.hpp>

#include <iostream>
#include <memory>
#include <sstream>
#include <string>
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
}    // namespace

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_any_cast_returns_value();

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
