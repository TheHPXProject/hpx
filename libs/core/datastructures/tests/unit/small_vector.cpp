//  Copyright (c) 2021-2024 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// (C) Copyright Ion Gaztanaga 2004-2014. Distributed under the Boost
// Copyright (C) 2013 Cromwell D. Enage
//
// See http://www.boost.org/libs/container for documentation.

#include <hpx/config.hpp>

#if !defined(HPX_HAVE_HIP)
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <deque>
#include <forward_list>
#include <limits>
#include <list>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace test {

    // Very simple allocator
    template <typename T>
    class simple_allocator
    {
    public:
        using value_type = T;

        simple_allocator() noexcept = default;

        template <typename U>
        explicit simple_allocator(simple_allocator<U> const&) noexcept
        {
        }

        static T* allocate(std::size_t n)
        {
            return reinterpret_cast<T*>(::new char[sizeof(T) * n]);
        }

        static void deallocate(T* p, std::size_t) noexcept
        {
            // clang-format off
            delete[] (reinterpret_cast<char*>(p));
            // clang-format on
        }

        friend bool operator==(
            simple_allocator const&, simple_allocator const&) noexcept
        {
            return true;
        }

        friend bool operator!=(
            simple_allocator const&, simple_allocator const&) noexcept
        {
            return false;
        }
    };

    class movable_and_copyable_int
    {
    public:
        static inline unsigned int count = 0;

        movable_and_copyable_int() noexcept
          : int_(0)
        {
            ++count;
        }

        explicit movable_and_copyable_int(int a) noexcept
          : int_(a)
        {
            // Disallow INT_MIN
            HPX_TEST(this->int_ != INT_MIN);
            ++count;
        }

        movable_and_copyable_int(movable_and_copyable_int const& mmi) noexcept
          : int_(mmi.int_)
        {
            ++count;
        }

        movable_and_copyable_int(movable_and_copyable_int&& mmi) noexcept
          : int_(mmi.int_)
        {
            mmi.int_ = 0;
            ++count;
        }

        ~movable_and_copyable_int()
        {
            HPX_TEST(this->int_ != INT_MIN);
            this->int_ = INT_MIN;
            --count;
        }

        movable_and_copyable_int& operator=(
            movable_and_copyable_int const& mi) noexcept
        {
            this->int_ = mi.int_;
            return *this;
        }

        movable_and_copyable_int& operator=(
            movable_and_copyable_int&& mmi) noexcept
        {
            this->int_ = mmi.int_;
            mmi.int_ = 0;
            return *this;
        }

        movable_and_copyable_int& operator=(int i) noexcept
        {
            this->int_ = i;
            HPX_TEST(this->int_ != INT_MIN);
            return *this;
        }

        friend bool operator==(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ == r.int_;
        }

        friend bool operator!=(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ != r.int_;
        }

        friend bool operator<(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ < r.int_;
        }

        friend bool operator<=(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ <= r.int_;
        }

        friend bool operator>=(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ >= r.int_;
        }

        friend bool operator>(movable_and_copyable_int const& l,
            movable_and_copyable_int const& r) noexcept
        {
            return l.int_ > r.int_;
        }

        int get_int() const noexcept
        {
            return int_;
        }

        friend bool operator==(
            movable_and_copyable_int const& l, int r) noexcept
        {
            return l.get_int() == r;
        }

        friend bool operator==(
            int l, movable_and_copyable_int const& r) noexcept
        {
            return l == r.get_int();
        }

    private:
        int int_;
    };
}    // namespace test

namespace hpx {

    // Explicit instantiation to detect compilation errors
    template class hpx::detail::small_vector<char, 1>;
    template class hpx::detail::small_vector<char, 2>;
    template class hpx::detail::small_vector<char, 10>;

    template class hpx::detail::small_vector<int, 1>;
    template class hpx::detail::small_vector<int, 2>;
    template class hpx::detail::small_vector<int, 10>;

    template class hpx::detail::small_vector<test::movable_and_copyable_int, 10,
        test::simple_allocator<test::movable_and_copyable_int>>;

    template class hpx::detail::small_vector<test::movable_and_copyable_int, 10,
        std::allocator<test::movable_and_copyable_int>>;
}    // namespace hpx

namespace test {

    void small_vector_test()
    {
        // basic test with fewer elements than static size
        {
            using sm5_t = hpx::detail::small_vector<int, 5>;
            static_assert(
                sm5_t::static_capacity == 5, "sm5_t::static_capacity == 5");

            sm5_t sm5;
            sm5.push_back(1);
            HPX_TEST_EQ(sm5[0], 1);

            sm5_t const sm5_copy(sm5);
            HPX_TEST(sm5 == sm5_copy);
        }
        {
            using sm7_t = hpx::detail::small_vector<int, 7>;
            static_assert(
                sm7_t::static_capacity == 7, "sm7_t::static_capacity == 7");

            sm7_t sm7;
            sm7.push_back(1);
            HPX_TEST_EQ(sm7[0], 1);

            sm7_t const sm7_copy(sm7);
            HPX_TEST(sm7 == sm7_copy);
        }
        {
            using sm5_t = hpx::detail::small_vector<int, 5>;
            sm5_t sm5;
            sm5.push_back(1);
            HPX_TEST_EQ(sm5[0], 1);

            sm5_t sm5_copy(sm5);
            HPX_TEST(sm5 == sm5_copy);

            sm5.push_back(2);
            HPX_TEST_EQ(sm5[1], 2);
            HPX_TEST_EQ(sm5.size(), static_cast<std::size_t>(2));

            sm5_copy = sm5;
            HPX_TEST(sm5 == sm5_copy);

            sm5[0] = 3;
            HPX_TEST_EQ(sm5[0], 3);
            HPX_TEST_EQ(sm5_copy[0], 1);

            sm5_copy = sm5;
            sm5_t sm5_move(std::move(sm5));
            sm5 = sm5_t();
            HPX_TEST(sm5_move == sm5_copy);

            sm5 = sm5_copy;
            sm5_move = std::move(sm5);
            sm5 = sm5_t();
            HPX_TEST(sm5_move == sm5_copy);
        }

        // basic test with more elements than static size
        {
            using sm2_t = hpx::detail::small_vector<int, 2>;
            sm2_t sm2;
            sm2.push_back(1);
            HPX_TEST_EQ(sm2[0], 1);

            sm2_t sm2_copy(sm2);
            HPX_TEST(sm2 == sm2_copy);

            sm2.push_back(2);
            sm2.push_back(3);
            HPX_TEST_EQ(sm2[1], 2);
            HPX_TEST_EQ(sm2[2], 3);
            HPX_TEST_EQ(sm2.size(), static_cast<std::size_t>(3));

            sm2_copy = sm2;
            HPX_TEST(sm2 == sm2_copy);

            sm2[2] = 4;
            HPX_TEST_EQ(sm2[2], 4);
            HPX_TEST_EQ(sm2_copy[2], 3);

            sm2_copy = sm2;
            sm2_t sm2_move(std::move(sm2));
            sm2 = sm2_t();
            HPX_TEST(sm2_move == sm2_copy);

            sm2 = sm2_copy;
            sm2_move = std::move(sm2);
            sm2 = sm2_t();
            HPX_TEST(sm2_move == sm2_copy);
        }
    }

    // small vector has internal storage so some special swap cases must be tested
    void test_swap()
    {
        using vec = hpx::detail::small_vector<int, 10>;

        {
            // v bigger than static capacity, w empty
            vec v;
            HPX_TEST_EQ(v.capacity(), vec::static_capacity);

            for (std::size_t i = 0, max = v.capacity() + 1; i != max; ++i)
            {
                v.push_back(static_cast<int>(i));
            }

            vec w;

            vec const v_copy(v);
            vec const w_copy(w);

            v.swap(w);
            HPX_TEST(v == w_copy);
            HPX_TEST(w == v_copy);
        }
        {
            // v smaller than static capacity, w empty
            vec v;
            for (std::size_t i = 0, max = v.capacity() - 1; i != max; ++i)
            {
                v.push_back(static_cast<int>(i));
            }

            vec w;

            vec const v_copy(v);
            vec const w_copy(w);

            v.swap(w);
            HPX_TEST(v == w_copy);
            HPX_TEST(w == v_copy);
        }
        {
            // v & w smaller than static capacity
            vec v;
            for (std::size_t i = 0, max = v.capacity() - 1; i != max; ++i)
            {
                v.push_back(static_cast<int>(i));
            }

            vec w;
            for (std::size_t i = 0, max = v.capacity() / 2; i != max; ++i)
            {
                w.push_back(static_cast<int>(i));
            }

            vec const v_copy(v);
            vec const w_copy(w);

            v.swap(w);
            HPX_TEST(v == w_copy);
            HPX_TEST(w == v_copy);
        }
        {
            // v & w bigger than static capacity
            vec v;
            for (std::size_t i = 0, max = v.capacity() + 1; i != max; ++i)
            {
                v.push_back(static_cast<int>(i));
            }

            vec w;
            for (std::size_t i = 0, max = v.capacity() * 2; i != max; ++i)
            {
                w.push_back(static_cast<int>(i));
            }

            vec const v_copy(v);
            vec const w_copy(w);

            v.swap(w);
            HPX_TEST(v == w_copy);
            HPX_TEST(w == v_copy);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename ContA, typename ContB>
    void check_equal_containers(ContA const& cont_a, ContB const& cont_b)
    {
        HPX_TEST_EQ(cont_a.size(), cont_b.size());

        auto itcont_a(cont_a.begin());
        auto itcont_a_end(cont_a.end());
        std::size_t dist = std::distance(itcont_a, itcont_a_end);
        HPX_TEST_EQ(dist, cont_a.size());

        auto itcont_b(cont_b.begin());
        auto itcont_b_end(cont_b.end());
        std::size_t dist2 = std::distance(itcont_b, itcont_b_end);
        HPX_TEST_EQ(dist2, cont_b.size());

        for (std::size_t i = 0; itcont_a != itcont_a_end;
            ++itcont_a, ++itcont_b, ++i)
        {
            HPX_TEST_EQ(*itcont_a, *itcont_b);
        }
    }

    template <typename SeqContainer>
    void test_insert_range(std::deque<int>& std_deque,
        SeqContainer& seq_container, std::deque<int> const& input_deque,
        std::size_t index)
    {
        check_equal_containers(std_deque, seq_container);

        std_deque.insert(std_deque.begin() + static_cast<std::ptrdiff_t>(index),
            input_deque.begin(), input_deque.end());
        seq_container.insert(
            seq_container.begin() + static_cast<std::ptrdiff_t>(index),
            input_deque.begin(), input_deque.end());

        check_equal_containers(std_deque, seq_container);
    }

    template <typename SeqContainer>
    void test_range_insertion()
    {
        using value_type = typename SeqContainer::value_type;

        std::deque<int> input_deque;
        for (int element = -10; element < 10; ++element)
        {
            input_deque.push_back(element + 20);
        }

        for (std::size_t i = 0; i <= input_deque.size(); ++i)
        {
            std::deque<int> std_deque;
            SeqContainer seq_container;

            for (int element = -10; element < 10; ++element)
            {
                std_deque.push_back(element);
                seq_container.push_back(value_type(element));
            }

            test_insert_range(std_deque, seq_container, input_deque, i);
        }
    }

    template <typename Vector>
    void vector_test()
    {
        using value_type = typename Vector::value_type;

        test_range_insertion<Vector>();

        {
            // Vector(n)
            Vector const vector(100);
            std::vector<int> const v(100);
            test::check_equal_containers(vector, v);
        }
        {
            // Vector(n, alloc)
            Vector const vector(100, typename Vector::allocator_type());
            std::vector<int> const v(100);
            test::check_equal_containers(vector, v);
        }
        {
            // Vector(Vector &&)
            Vector const vector(100);
            Vector const vector2(std::move(vector));
            std::vector<int> const v(100);
            test::check_equal_containers(vector2, v);
        }
        {
            // Vector operator=(Vector &&)
            Vector const vector(100);
            Vector vector2;
            vector2 = std::move(vector);
            std::vector<int> const v(100);
            test::check_equal_containers(vector2, v);
        }
        {
            constexpr int max = 100;
            Vector vector;
            std::vector<int> v;

            vector.resize(100);
            v.resize(100);
            test::check_equal_containers(vector, v);

            vector.resize(200);
            v.resize(200);
            test::check_equal_containers(vector, v);

            vector.resize(0);
            v.resize(0);
            test::check_equal_containers(vector, v);

            for (int i = 0; i < max; ++i)
            {
                value_type new_int(i);
                vector.insert(vector.end(), std::move(new_int));
                v.insert(v.end(), i);
                test::check_equal_containers(vector, v);
            }

            auto it = vector.begin();
            auto stdit = v.begin();
            typename Vector::const_iterator cit = it;
            (void) cit;
            ++it;
            ++stdit;
            vector.erase(it);
            v.erase(stdit);
            test::check_equal_containers(vector, v);

            vector.erase(vector.begin());
            v.erase(v.begin());
            test::check_equal_containers(vector, v);

            {
                // Initialize values
                value_type aux_vect[50];
                for (int i = 0; i < 50; ++i)
                {
                    value_type new_int(-1);
                    aux_vect[i] = std::move(new_int);
                }

                int aux_vect2[50];
                for (int i = 0; i < 50; ++i)
                {
                    aux_vect2[i] = -1;
                }

                auto insert_it =
                    vector.insert(vector.end(), &aux_vect[0], aux_vect + 50);
                HPX_TEST_EQ(static_cast<std::size_t>(
                                std::distance(insert_it, vector.end())),
                    static_cast<std::size_t>(50));

                v.insert(v.end(), aux_vect2, aux_vect2 + 50);
                test::check_equal_containers(vector, v);

                for (int i = 0, j = static_cast<int>(vector.size()); i < j; ++i)
                {
                    vector.erase(vector.begin());
                    v.erase(v.begin());
                }
                test::check_equal_containers(vector, v);
            }
            {
                vector.resize(100);
                v.resize(100);
                test::check_equal_containers(vector, v);

                value_type aux_vect[50];
                for (int i = 0; i < 50; ++i)
                {
                    value_type new_int(-i);
                    aux_vect[i] = std::move(new_int);
                }

                int aux_vect2[50];
                for (int i = 0; i < 50; ++i)
                {
                    aux_vect2[i] = -i;
                }

                auto old_size = vector.size();
                auto insert_it = vector.insert(
                    vector.begin() + old_size / 2, &aux_vect[0], aux_vect + 50);
                HPX_TEST(vector.begin() + old_size / 2 == insert_it);

                v.insert(v.begin() + old_size / 2, aux_vect2, aux_vect2 + 50);
                test::check_equal_containers(vector, v);
            }

            vector.shrink_to_fit();
            v.shrink_to_fit();
            test::check_equal_containers(vector, v);

            {    //push_back with not enough capacity
                value_type push_back_this(1);
                vector.push_back(std::move(push_back_this));
                v.push_back(static_cast<int>(1));
                vector.push_back(value_type(1));
                v.push_back(static_cast<int>(1));
                test::check_equal_containers(vector, v);
            }

            {
                // test back()
                value_type const test_this(1);
                HPX_TEST_EQ(test_this, vector.back());
            }
            {
                // pop_back with enough capacity
                vector.pop_back();
                vector.pop_back();
                v.pop_back();
                v.pop_back();

                value_type push_back_this(1);
                vector.push_back(std::move(push_back_this));
                v.push_back(static_cast<int>(1));
                vector.push_back(value_type(1));
                v.push_back(static_cast<int>(1));
                test::check_equal_containers(vector, v);
            }

            vector.erase(vector.begin());
            v.erase(v.begin());
            test::check_equal_containers(vector, v);

            for (int i = 0; i < max; ++i)
            {
                value_type insert_this(i);
                vector.insert(vector.begin(), std::move(insert_this));
                v.insert(v.begin(), i);
                vector.insert(vector.begin(), value_type(i));
                v.insert(v.begin(), static_cast<int>(i));
            }
            test::check_equal_containers(vector, v);

            // some comparison operators
            HPX_TEST(vector == vector);
            HPX_TEST(!(vector != vector));
            HPX_TEST(!(vector < vector));
            HPX_TEST(!(vector > vector));
            HPX_TEST(vector <= vector);
            HPX_TEST(vector >= vector);

            // Test insertion from list
            {
                std::list<int> l(50, static_cast<int>(1));
                auto it_insert =
                    vector.insert(vector.begin(), l.begin(), l.end());
                HPX_TEST(vector.begin() == it_insert);

                v.insert(v.begin(), l.begin(), l.end());
                test::check_equal_containers(vector, v);

                vector.assign(l.begin(), l.end());
                v.assign(l.begin(), l.end());
                test::check_equal_containers(vector, v);

                std::forward_list<int> fl(50, static_cast<int>(1));
                vector.clear();
                v.clear();
                vector.assign(fl.begin(), fl.end());
                v.assign(fl.begin(), fl.end());
                test::check_equal_containers(vector, v);
            }

            vector.clear();
            vector.shrink_to_fit();
            v.clear();
            v.shrink_to_fit();
            test::check_equal_containers(vector, v);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    class emplace_int
    {
    public:
        explicit emplace_int(
            int a = 0, int b = 0, int c = 0, int d = 0, int e = 0) noexcept
          : a_(a)
          , b_(b)
          , c_(c)
          , d_(d)
          , e_(e)
        {
        }

        emplace_int(emplace_int const& o) = delete;
        emplace_int(emplace_int&& o) noexcept
          : a_(o.a_)
          , b_(o.b_)
          , c_(o.c_)
          , d_(o.d_)
          , e_(o.e_)
        {
        }

        emplace_int& operator=(emplace_int const& o) = delete;
        emplace_int& operator=(emplace_int&& o) noexcept
        {
            a_ = o.a_;
            b_ = o.b_;
            c_ = o.c_;
            d_ = o.d_;
            e_ = o.e_;
            return *this;
        }

        friend bool operator==(emplace_int const& l, emplace_int const& r)
        {
            return l.a_ == r.a_ && l.b_ == r.b_ && l.c_ == r.c_ &&
                l.d_ == r.d_ && l.e_ == r.e_;
        }

        friend bool operator<(emplace_int const& l, emplace_int const& r)
        {
            return l.sum() < r.sum();
        }

        friend bool operator>(emplace_int const& l, emplace_int const& r)
        {
            return l.sum() > r.sum();
        }

        friend bool operator!=(emplace_int const& l, emplace_int const& r)
        {
            return !(l == r);
        }

        ~emplace_int()
        {
            a_ = b_ = c_ = d_ = e_ = 0;
        }

        int sum() const
        {
            return a_ + b_ + c_ + d_ + e_;
        }

        int a_, b_, c_, d_, e_;
        int padding[6] = {};
    };

    static emplace_int expected[10];

    template <typename Container>
    void test_expected_container(Container const& ec,
        emplace_int const* expected, unsigned int only_first_n,
        unsigned int cont_offset = 0)
    {
        HPX_TEST(cont_offset <= ec.size());
        HPX_TEST(only_first_n <= (ec.size() - cont_offset));

        using const_iterator = typename Container::const_iterator;

        const_iterator itb(ec.begin()), ite(ec.end());
        unsigned int cur = 0;
        while (cont_offset--)
        {
            ++itb;
        }

        for (; itb != ite && only_first_n--; ++itb, ++cur)
        {
            emplace_int const& cr = *itb;
            HPX_TEST(cr == expected[cur]);
        }
    }

    template <typename Container>
    void test_emplace_back()
    {
        {
            new (&expected[0]) emplace_int();
            new (&expected[1]) emplace_int(1);
            new (&expected[2]) emplace_int(1, 2);
            new (&expected[3]) emplace_int(1, 2, 3);
            new (&expected[4]) emplace_int(1, 2, 3, 4);
            new (&expected[5]) emplace_int(1, 2, 3, 4, 5);

            Container c;
            using reference = typename Container::reference;

            {
                reference r = c.emplace_back();
                HPX_TEST(&r == &c.back());
                test_expected_container(c, &expected[0], 1);
            }
            {
                reference r = c.emplace_back(1);
                HPX_TEST(&r == &c.back());
                test_expected_container(c, &expected[0], 2);
            }

            c.emplace_back(1, 2);
            test_expected_container(c, &expected[0], 3);

            c.emplace_back(1, 2, 3);
            test_expected_container(c, &expected[0], 4);

            c.emplace_back(1, 2, 3, 4);
            test_expected_container(c, &expected[0], 5);

            c.emplace_back(1, 2, 3, 4, 5);
            test_expected_container(c, &expected[0], 6);
        }
    }

    template <typename Container>
    void test_emplace_before()
    {
        {
            new (&expected[0]) emplace_int();
            new (&expected[1]) emplace_int(1);
            new (&expected[2]) emplace_int();

            Container c;
            c.emplace(c.cend(), 1);
            c.emplace(c.cbegin());
            test_expected_container(c, &expected[0], 2);

            c.emplace(c.cend());
            test_expected_container(c, &expected[0], 3);
        }
        {
            new (&expected[0]) emplace_int();
            new (&expected[1]) emplace_int(1);
            new (&expected[2]) emplace_int(1, 2);
            new (&expected[3]) emplace_int(1, 2, 3);
            new (&expected[4]) emplace_int(1, 2, 3, 4);
            new (&expected[5]) emplace_int(1, 2, 3, 4, 5);

            // emplace_front-like
            Container c;
            c.emplace(c.cbegin(), 1, 2, 3, 4, 5);
            c.emplace(c.cbegin(), 1, 2, 3, 4);
            c.emplace(c.cbegin(), 1, 2, 3);
            c.emplace(c.cbegin(), 1, 2);
            c.emplace(c.cbegin(), 1);
            c.emplace(c.cbegin());
            test_expected_container(c, &expected[0], 6);
            c.clear();

            // emplace_back-like
            auto i = c.emplace(c.cend());
            test_expected_container(c, &expected[0], 1);

            i = c.emplace(++i, 1);
            test_expected_container(c, &expected[0], 2);

            i = c.emplace(++i, 1, 2);
            test_expected_container(c, &expected[0], 3);

            i = c.emplace(++i, 1, 2, 3);
            test_expected_container(c, &expected[0], 4);

            i = c.emplace(++i, 1, 2, 3, 4);
            test_expected_container(c, &expected[0], 5);

            i = c.emplace(++i, 1, 2, 3, 4, 5);
            test_expected_container(c, &expected[0], 6);
            c.clear();

            // emplace in the middle
            c.emplace(c.cbegin());
            test_expected_container(c, &expected[0], 1);

            i = c.emplace(c.cend(), 1, 2, 3, 4, 5);
            test_expected_container(c, &expected[0], 1);

            test_expected_container(c, &expected[5], 1, 1);

            i = c.emplace(i, 1, 2, 3, 4);
            test_expected_container(c, &expected[0], 1);

            test_expected_container(c, &expected[4], 2, 1);

            i = c.emplace(i, 1, 2, 3);
            test_expected_container(c, &expected[0], 1);
            test_expected_container(c, &expected[3], 3, 1);

            i = c.emplace(i, 1, 2);
            test_expected_container(c, &expected[0], 1);
            test_expected_container(c, &expected[2], 4, 1);

            i = c.emplace(i, 1);
            test_expected_container(c, &expected[0], 6);
        }
    }

    template <typename VectorContainerType>
    void test_vector_methods_with_initializer_list_as_argument_for()
    {
        using allocator_type = typename VectorContainerType::allocator_type;

        {
            VectorContainerType const tested_vector = {1, 2, 3};
            std::vector<int> const expected_vector = {1, 2, 3};
            check_equal_containers(tested_vector, expected_vector);
        }
        {
            VectorContainerType const tested_vector(
                {1, 2, 3}, allocator_type());
            std::vector<int> const expected_vector = {1, 2, 3};
            check_equal_containers(tested_vector, expected_vector);
        }
        {
            VectorContainerType tested_vector = {1, 2, 3};
            tested_vector = {11, 12, 13};

            std::vector<int> const expected_vector = {11, 12, 13};
            check_equal_containers(tested_vector, expected_vector);
        }

        {
            VectorContainerType tested_vector = {1, 2, 3};
            tested_vector.assign({5, 6, 7});

            std::vector<int> const expected_vector = {5, 6, 7};
            check_equal_containers(tested_vector, expected_vector);
        }

        {
            VectorContainerType tested_vector = {1, 2, 3};
            tested_vector.insert(tested_vector.cend(), {5, 6, 7});

            std::vector<int> const expected_vector = {1, 2, 3, 5, 6, 7};
            check_equal_containers(tested_vector, expected_vector);
        }
    }

    struct throwing_counted
    {
        static inline int live = 0;
        int value = 0;

        explicit throwing_counted(int v)
          : value(v)
        {
            if (v < 0)
            {
                throw std::runtime_error("throwing_counted");
            }
            ++live;
        }

        throwing_counted(throwing_counted const& other)
          : value(other.value)
        {
            if (other.value < 0)
            {
                throw std::runtime_error("throwing_counted copy");
            }
            ++live;
        }

        throwing_counted(throwing_counted&& other) noexcept
          : value(other.value)
        {
            other.value = 0;
            ++live;
        }

        throwing_counted& operator=(throwing_counted const&) = default;
        throwing_counted& operator=(throwing_counted&&) noexcept = default;

        ~throwing_counted()
        {
            --live;
        }
    };

    void test_self_referential_push_and_emplace_back()
    {
        {
            hpx::detail::small_vector<int, 2> sv;
            for (std::size_t i = 0; i != sv.capacity(); ++i)
            {
                sv.push_back(static_cast<int>(42 + i));
            }

            // Direct -> indirect reallocation reading sv[0]
            sv.push_back(sv[0]);
            HPX_TEST_EQ(sv.back(), 42);
            HPX_TEST_EQ(sv[0], 42);

            while (sv.size() < sv.capacity())
            {
                sv.push_back(7);
            }

            // Indirect -> indirect reallocation reading sv[0]
            sv.emplace_back(sv[0]);
            HPX_TEST_EQ(sv.back(), 42);
            HPX_TEST_EQ(sv[0], 42);
        }

        HPX_TEST_EQ(movable_and_copyable_int::count, 0U);
        {
            hpx::detail::small_vector<movable_and_copyable_int, 2> sv;
            for (std::size_t i = 0; i != sv.capacity(); ++i)
            {
                sv.emplace_back(static_cast<int>(100 + i));
            }

            sv.push_back(sv[0]);
            HPX_TEST_EQ(sv.back().get_int(), 100);
            HPX_TEST_EQ(sv[0].get_int(), 100);

            while (sv.size() < sv.capacity())
            {
                sv.emplace_back(5);
            }

            sv.emplace_back(sv.front());
            HPX_TEST_EQ(sv.back().get_int(), 100);
            HPX_TEST_EQ(sv.front().get_int(), 100);
        }
        HPX_TEST_EQ(movable_and_copyable_int::count, 0U);
    }

    void test_throwing_emplace_back()
    {
        HPX_TEST_EQ(throwing_counted::live, 0);
        {
            hpx::detail::small_vector<throwing_counted, 2> sv;
            sv.emplace_back(10);
            HPX_TEST_EQ(sv.size(), static_cast<std::size_t>(1));
            HPX_TEST_EQ(throwing_counted::live, 1);

            // Throw in direct mode without reallocation (s < N)
            bool caught = false;
            try
            {
                sv.emplace_back(-1);
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(sv.size(), static_cast<std::size_t>(1));
            HPX_TEST_EQ(sv[0].value, 10);
            HPX_TEST_EQ(throwing_counted::live, 1);

            while (sv.size() < sv.capacity())
            {
                sv.emplace_back(20);
            }
            std::size_t const direct_cap = sv.capacity();

            // Throw across direct -> indirect reallocation (s == N)
            caught = false;
            try
            {
                sv.emplace_back(-1);
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(sv.size(), direct_cap);
            HPX_TEST_EQ(sv.capacity(), direct_cap);
            HPX_TEST_EQ(sv[0].value, 10);
            HPX_TEST_EQ(throwing_counted::live, static_cast<int>(direct_cap));

            sv.emplace_back(30);
            HPX_TEST_EQ(sv.size(), direct_cap + 1);

            // Throw in indirect mode without reallocation (s < capacity)
            if (sv.size() < sv.capacity())
            {
                std::size_t const before = sv.size();
                caught = false;
                try
                {
                    sv.emplace_back(-1);
                }
                catch (std::runtime_error const&)
                {
                    caught = true;
                }
                HPX_TEST(caught);
                HPX_TEST_EQ(sv.size(), before);
                HPX_TEST_EQ(throwing_counted::live, static_cast<int>(before));
            }

            while (sv.size() < sv.capacity())
            {
                sv.emplace_back(40);
            }
            std::size_t const indirect_cap = sv.capacity();

            // Throw across indirect -> indirect reallocation (s == capacity)
            caught = false;
            try
            {
                sv.emplace_back(-1);
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(sv.size(), indirect_cap);
            HPX_TEST_EQ(sv.capacity(), indirect_cap);
            HPX_TEST_EQ(sv[0].value, 10);
            HPX_TEST_EQ(throwing_counted::live, static_cast<int>(indirect_cap));
        }
        HPX_TEST_EQ(throwing_counted::live, 0);
    }

    struct tracked_insert_string
    {
        static inline int live_count = 0;
        static inline int throw_after_copies = -1;

        std::string value;

        explicit tracked_insert_string(std::string s)
          : value(std::move(s))
        {
            ++live_count;
        }

        tracked_insert_string(tracked_insert_string const& other)
          : value(other.value)
        {
            if (throw_after_copies == 0)
            {
                throw std::runtime_error("copy constructor failed");
            }
            if (throw_after_copies > 0)
            {
                --throw_after_copies;
            }
            ++live_count;
        }

        tracked_insert_string(tracked_insert_string&& other) noexcept
          : value(std::move(other.value))
        {
            ++live_count;
        }

        tracked_insert_string& operator=(tracked_insert_string const& other)
        {
            if (throw_after_copies == 0)
            {
                throw std::runtime_error("copy assignment failed");
            }
            if (throw_after_copies > 0)
            {
                --throw_after_copies;
            }
            value = other.value;
            return *this;
        }
        tracked_insert_string& operator=(
            tracked_insert_string&& other) noexcept = default;

        ~tracked_insert_string()
        {
            --live_count;
        }
    };

    void test_emplace_insert_aliasing()
    {
        {
            hpx::detail::small_vector<std::string, 4> sv;
            sv.emplace_back("alpha-long-string-0123456789");
            sv.emplace_back("beta-long-string-0123456789");
            sv.emplace_back("gamma-long-string-0123456789");

            // Direct in-place shift: alias back() into begin()
            auto it = sv.insert(sv.begin(), sv.back());
            HPX_TEST_EQ(*it, std::string("gamma-long-string-0123456789"));
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            HPX_TEST_EQ(sv[0], std::string("gamma-long-string-0123456789"));
            HPX_TEST_EQ(sv[1], std::string("alpha-long-string-0123456789"));
            HPX_TEST_EQ(sv[2], std::string("beta-long-string-0123456789"));
            HPX_TEST_EQ(sv[3], std::string("gamma-long-string-0123456789"));

            // Direct -> indirect reallocation: alias back() into begin()
            it = sv.insert(sv.begin(), sv.back());
            HPX_TEST_EQ(*it, std::string("gamma-long-string-0123456789"));
            HPX_TEST_EQ(sv.size(), std::size_t(5));
            HPX_TEST_EQ(sv[0], std::string("gamma-long-string-0123456789"));
            HPX_TEST_EQ(sv[1], std::string("gamma-long-string-0123456789"));
            HPX_TEST_EQ(sv[2], std::string("alpha-long-string-0123456789"));

            // Indirect in-place shift: alias middle element via emplace
            it = sv.emplace(sv.begin() + 1, sv[2]);
            HPX_TEST_EQ(*it, std::string("alpha-long-string-0123456789"));
            HPX_TEST_EQ(sv.size(), std::size_t(6));
            HPX_TEST_EQ(sv[1], std::string("alpha-long-string-0123456789"));

            // Fill up to indirect capacity and trigger indirect -> indirect
            while (sv.size() < sv.capacity())
            {
                sv.emplace_back("pad-long-string-0123456789");
            }
            std::string const expected_back = sv.back();
            std::size_t const cap_before = sv.capacity();
            it = sv.insert(sv.begin(), sv.back());
            HPX_TEST(sv.capacity() > cap_before);
            HPX_TEST_EQ(*it, expected_back);
            HPX_TEST_EQ(sv[0], expected_back);
            HPX_TEST_EQ(sv.back(), expected_back);

            // Rvalue self-aliasing insert(pos, std::move(sv.back()))
            sv.emplace_back("movable-tail-string-0123456789");
            std::size_t const size_before = sv.size();
            it = sv.insert(sv.begin(), std::move(sv.back()));
            HPX_TEST_EQ(sv.size(), size_before + 1);
            HPX_TEST_EQ(*it, std::string("movable-tail-string-0123456789"));
        }

        // Self-aliasing fill insert(pos, count, value)
        {
            hpx::detail::small_vector<std::string, 8> sv;
            sv.emplace_back("first-long-string-0123456789");
            sv.emplace_back("second-long-string-0123456789");
            sv.emplace_back("third-long-string-0123456789");

            // count == 0
            auto it = sv.insert(sv.begin() + 1, 0, sv.back());
            HPX_TEST(it == sv.begin() + 1);
            HPX_TEST_EQ(sv.size(), std::size_t(3));

            // In-place with elems_after (3) > count (2)
            it = sv.insert(sv.begin(), 2, sv.back());
            HPX_TEST(it == sv.begin());
            HPX_TEST_EQ(sv.size(), std::size_t(5));
            HPX_TEST_EQ(sv[0], std::string("third-long-string-0123456789"));
            HPX_TEST_EQ(sv[1], std::string("third-long-string-0123456789"));
            HPX_TEST_EQ(sv[2], std::string("first-long-string-0123456789"));
            HPX_TEST_EQ(sv[3], std::string("second-long-string-0123456789"));
            HPX_TEST_EQ(sv[4], std::string("third-long-string-0123456789"));

            // In-place with elems_after (1) <= count (3)
            it = sv.insert(sv.end() - 1, 3, sv.front());
            HPX_TEST(it == sv.begin() + 4);
            HPX_TEST_EQ(sv.size(), std::size_t(8));
            HPX_TEST_EQ(sv[4], std::string("third-long-string-0123456789"));
            HPX_TEST_EQ(sv[7], std::string("third-long-string-0123456789"));

            // Reallocation with self-aliasing value
            std::string const expected = sv[2];
            it = sv.insert(sv.begin(), 4, sv[2]);
            HPX_TEST(it == sv.begin());
            HPX_TEST_EQ(sv.size(), std::size_t(12));
            for (std::size_t i = 0; i != 4; ++i)
            {
                HPX_TEST_EQ(sv[i], expected);
            }
            HPX_TEST_EQ(sv[6], expected);
        }

        // Static capacity N == 0 with emplace and fill insert
        {
            hpx::detail::small_vector<std::string, 0> sv;
            sv.emplace(sv.begin(), "zero-cap-first-0123456789");
            sv.insert(sv.begin(), sv.back());
            sv.insert(sv.begin(), 2, sv.back());
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            for (auto const& s : sv)
            {
                HPX_TEST_EQ(s, std::string("zero-cap-first-0123456789"));
            }
        }

        // Self-range insert with spare capacity (both elems_after > count and
        // elems_after <= count).
        {
            hpx::detail::small_vector<int, 8> sv = {1, 2, 3, 4};
            auto it = sv.insert(sv.begin(), sv.begin() + 2, sv.end());
            HPX_TEST(it == sv.begin());
            std::vector<int> const expected1 = {3, 4, 1, 2, 3, 4};
            check_equal_containers(sv, expected1);

            hpx::detail::small_vector<int, 12> sv2 = {10, 20, 30};
            it = sv2.insert(sv2.begin() + 2, sv2.cbegin(), sv2.cend());
            HPX_TEST(it == sv2.begin() + 2);
            std::vector<int> const expected2 = {10, 20, 10, 20, 30, 30};
            check_equal_containers(sv2, expected2);
        }

        // Fill count overflowing size() + count throws std::length_error
        {
            hpx::detail::small_vector<int, 4> sv = {1, 2};
            bool threw = false;
            try
            {
                sv.insert(sv.begin(),
                    (std::numeric_limits<std::size_t>::max)() - 1, 0);
            }
            catch (std::length_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(sv[0], 1);
            HPX_TEST_EQ(sv[1], 2);
        }
    }

    struct throwing_move_string
    {
        static inline int live_count = 0;
        static inline int throw_after_copies = -1;
        static inline int throw_after_moves = -1;

        std::string value;

        explicit throwing_move_string(std::string s)
          : value(std::move(s))
        {
            ++live_count;
        }

        throwing_move_string(throwing_move_string const& other)
          : value(other.value)
        {
            if (throw_after_copies == 0)
            {
                throw std::runtime_error("copy constructor failed");
            }
            if (throw_after_copies > 0)
            {
                --throw_after_copies;
            }
            ++live_count;
        }

        throwing_move_string(throwing_move_string&& other)
          : value(std::move(other.value))
        {
            if (throw_after_moves == 0)
            {
                throw std::runtime_error("move constructor failed");
            }
            if (throw_after_moves > 0)
            {
                --throw_after_moves;
            }
            ++live_count;
        }

        throwing_move_string& operator=(throwing_move_string const&) = default;
        throwing_move_string& operator=(throwing_move_string&&) = default;

        ~throwing_move_string()
        {
            --live_count;
        }
    };

    struct move_only_throwing_string
    {
        static inline int live_count = 0;
        static inline int throw_after_moves = -1;

        std::string value;

        explicit move_only_throwing_string(std::string s)
          : value(std::move(s))
        {
            ++live_count;
        }

        move_only_throwing_string(move_only_throwing_string const&) = delete;
        move_only_throwing_string& operator=(
            move_only_throwing_string const&) = delete;

        move_only_throwing_string(move_only_throwing_string&& other)
          : value(std::move(other.value))
        {
            if (throw_after_moves == 0)
            {
                throw std::runtime_error("move-only constructor failed");
            }
            if (throw_after_moves > 0)
            {
                --throw_after_moves;
            }
            ++live_count;
        }

        move_only_throwing_string& operator=(
            move_only_throwing_string&&) = default;

        ~move_only_throwing_string()
        {
            --live_count;
        }
    };

    void test_emplace_insert_exception_safety()
    {
        tracked_insert_string::live_count = 0;
        tracked_insert_string::throw_after_copies = -1;

        {
            hpx::detail::small_vector<tracked_insert_string, 4> sv;
            sv.emplace_back("one");
            sv.emplace_back("two");
            HPX_TEST_EQ(tracked_insert_string::live_count, 2);

            // In-place emplace throws while constructing temporary
            tracked_insert_string::throw_after_copies = 0;
            bool threw = false;
            try
            {
                sv.insert(sv.begin(), sv.back());
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(sv[0].value, std::string("one"));
            HPX_TEST_EQ(sv[1].value, std::string("two"));
            HPX_TEST_EQ(tracked_insert_string::live_count, 2);

            // Reallocating emplace throws
            tracked_insert_string::throw_after_copies = -1;
            sv.emplace_back("three");
            sv.emplace_back("four");
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            tracked_insert_string::throw_after_copies = 0;
            threw = false;
            try
            {
                sv.insert(sv.begin() + 1, sv.back());
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            HPX_TEST_EQ(sv[0].value, std::string("one"));
            HPX_TEST_EQ(sv[3].value, std::string("four"));
            HPX_TEST_EQ(tracked_insert_string::live_count, 4);

            // Reallocating fill insert throws mid-way (after 2 copies)
            tracked_insert_string::throw_after_copies = 2;
            threw = false;
            try
            {
                sv.insert(sv.begin(), 4, sv.back());
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            HPX_TEST_EQ(tracked_insert_string::live_count, 4);

            // In-place range insert throws mid-way during uninitialized_copy
            // (elems_after == 2, count == 4 -> 2 uninitialized copies, throws
            // on the second; vector stays intact with size 4).
            tracked_insert_string::throw_after_copies = -1;
            sv.reserve(10);
            std::vector<tracked_insert_string> extra;
            extra.emplace_back("w");
            extra.emplace_back("x");
            extra.emplace_back("y");
            extra.emplace_back("z");
            tracked_insert_string::throw_after_copies = 1;
            threw = false;
            try
            {
                sv.insert(sv.begin() + 2, extra.begin(), extra.end());
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(4));
            HPX_TEST_EQ(
                static_cast<std::size_t>(tracked_insert_string::live_count),
                sv.size() + extra.size());

            // In-place range insert throws mid-way during copy assignment
            // (elems_after == 4 > count == 2); all elements remain valid.
            tracked_insert_string::throw_after_copies = 1;
            threw = false;
            try
            {
                sv.insert(sv.begin(), extra.begin(), extra.begin() + 2);
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(
                static_cast<std::size_t>(tracked_insert_string::live_count),
                sv.size() + extra.size());
        }
        HPX_TEST_EQ(tracked_insert_string::live_count, 0);

        // Throwing move constructor during reallocating insert and in-place
        // elems_after <= count fill/range insert must not terminate or leak.
        throwing_move_string::live_count = 0;
        throwing_move_string::throw_after_copies = -1;
        throwing_move_string::throw_after_moves = -1;
        {
            hpx::detail::small_vector<throwing_move_string, 2> sv;
            sv.emplace_back("a-long-string-0123456789");
            sv.emplace_back("b-long-string-0123456789");
            HPX_TEST_EQ(throwing_move_string::live_count, 2);

            // Because throwing_move_string is copy-constructible with a
            // potentially throwing move constructor, reallocating insert
            // relocates via copy so throwing on the suffix leaves the original
            // elements completely unchanged.
            throwing_move_string::throw_after_copies = 1;
            bool threw = false;
            try
            {
                sv.emplace(sv.begin() + 1, "mid");
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(sv[0].value, std::string("a-long-string-0123456789"));
            HPX_TEST_EQ(sv[1].value, std::string("b-long-string-0123456789"));
            HPX_TEST_EQ(throwing_move_string::live_count, 2);

            // emplace_back uses realloc_and_insert as well, so growing with a
            // throwing relocation keeps the original elements intact too.
            throwing_move_string::throw_after_copies = 1;
            threw = false;
            try
            {
                sv.emplace_back("tail");
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(sv[0].value, std::string("a-long-string-0123456789"));
            HPX_TEST_EQ(sv[1].value, std::string("b-long-string-0123456789"));
            HPX_TEST_EQ(throwing_move_string::live_count, 2);

            // In-place fill insert (elems_after <= count) throws during move
            throwing_move_string::throw_after_copies = -1;
            throwing_move_string::throw_after_moves = -1;
            sv.reserve(8);
            throwing_move_string::throw_after_moves = 0;
            threw = false;
            try
            {
                sv.insert(sv.begin() + 1, 2, throwing_move_string("f"));
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(throwing_move_string::live_count, 2);

            // In-place range insert (elems_after <= count) throws during move
            throwing_move_string::throw_after_moves = -1;
            std::vector<throwing_move_string> src;
            src.emplace_back("p");
            src.emplace_back("q");
            throwing_move_string::throw_after_moves = 0;
            threw = false;
            try
            {
                sv.insert(sv.begin() + 1, src.begin(), src.end());
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(
                static_cast<std::size_t>(throwing_move_string::live_count),
                sv.size() + src.size());
        }
        HPX_TEST_EQ(throwing_move_string::live_count, 0);

        // Move-only type with throwing move constructor still propagates
        // without terminating or leaking on reallocating insert.
        move_only_throwing_string::live_count = 0;
        move_only_throwing_string::throw_after_moves = -1;
        {
            hpx::detail::small_vector<move_only_throwing_string, 2> sv;
            sv.emplace_back("first");
            sv.emplace_back("second");
            move_only_throwing_string::throw_after_moves = 1;
            bool threw = false;
            try
            {
                sv.emplace(sv.begin() + 1, "mid");
            }
            catch (std::runtime_error const&)
            {
                threw = true;
            }
            HPX_TEST(threw);
            HPX_TEST_EQ(sv.size(), std::size_t(2));
            HPX_TEST_EQ(move_only_throwing_string::live_count, 2);
        }
        HPX_TEST_EQ(move_only_throwing_string::live_count, 0);
    }

}    // namespace test

int main()
{
    test::small_vector_test();
    test::test_swap();

    test::vector_test<hpx::detail::small_vector<int, 1>>();
    test::vector_test<hpx::detail::small_vector<int, 100>>();

    // Emplace testing
    test::test_emplace_back<hpx::detail::small_vector<test::emplace_int, 5>>();
    test::test_emplace_before<
        hpx::detail::small_vector<test::emplace_int, 5>>();

    // Initializer lists testing
    test::test_vector_methods_with_initializer_list_as_argument_for<
        hpx::detail::small_vector<int, 5>>();

    test::test_self_referential_push_and_emplace_back();
    test::test_throwing_emplace_back();
    test::test_emplace_insert_aliasing();
    test::test_emplace_insert_exception_safety();

    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
