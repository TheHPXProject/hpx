//  Copyright David Abrahams 2001-2004.
//  Copyright (c) Jeremy Siek 2001-2003.
//  Copyright (c) Thomas Witt 2002.
//
//  Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This is really an incomplete test; should be fleshed out.

#include <hpx/iterator_support/tests/iterator_tests.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

// This is a really, really limited test so far.  All we're doing
// right now is checking that the postfix++ proxy for single-pass
// iterators works properly.
template <typename Ref>
class counter_iterator
  : public hpx::util::iterator_facade<counter_iterator<Ref>, int const,
        std::input_iterator_tag, Ref>
{
public:
    counter_iterator() {}
    counter_iterator(int* state)
      : state(state)
    {
    }

    void increment()
    {
        ++*state;
    }

    Ref dereference() const
    {
        return *state;
    }

    bool equal(counter_iterator const& y) const
    {
        return *this->state == *y.state;
    }

    int* state;
};

struct proxy
{
    proxy(proxy const& x) = default;

    proxy(int& x)
      : state(x)
    {
    }

    operator int const&() const
    {
        return state;
    }

    int& operator=(int x)
    {
        state = x;
        return state;
    }

    proxy& operator=(proxy const& other)
    {
        state = other.state;
        return *this;
    }

    int& state;
};

struct value
{
    void mutator() {}    // non-const member function
};

struct input_iter
  : hpx::util::iterator_facade<input_iter, value, std::forward_iterator_tag,
        value>
{
public:
    input_iter() {}

    void increment() {}

    value dereference() const
    {
        return value();
    }

    bool equal(input_iter const&) const
    {
        return false;
    }
};

template <typename T>
struct wrapper
{
    T m_x;

    template <typename T_, typename TD = typename std::decay<T_>::type,
        typename Enable =
            typename std::enable_if<!std::is_same<TD, wrapper<T>>::value>::type>
    explicit wrapper(T_&& x)
      : m_x(std::forward<T_>(x))
    {
    }

    template <typename U>
    wrapper(wrapper<U> const& other,
        typename std::enable_if<std::is_convertible<U, T>::value>::type* = 0)
      : m_x(other.m_x)
    {
    }
};

struct iterator_with_proxy_reference
  : hpx::util::iterator_facade<iterator_with_proxy_reference, wrapper<int>,
        std::forward_iterator_tag, wrapper<int&>>
{
    int& m_x;

    explicit iterator_with_proxy_reference(int& x)
      : m_x(x)
    {
    }

    void increment() {}

    reference dereference() const
    {
        return wrapper<int&>(m_x);
    }
};

template <typename T>
class facade_ptr_iterator
  : public hpx::util::iterator_facade<facade_ptr_iterator<T>, T,
        std::random_access_iterator_tag>
{
public:
    facade_ptr_iterator() = default;

    explicit facade_ptr_iterator(T* p)
      : p_(p)
    {
    }

    template <typename U,
        typename Enable = std::enable_if_t<std::is_convertible_v<U*, T*>>>
    facade_ptr_iterator(facade_ptr_iterator<U> const& other)
      : p_(other.p_)
    {
    }

private:
    template <typename>
    friend class facade_ptr_iterator;
    friend class hpx::util::iterator_core_access;

    T& dereference() const noexcept
    {
        return *p_;
    }

    bool equal(facade_ptr_iterator const& other) const noexcept
    {
        return p_ == other.p_;
    }

    void increment() noexcept
    {
        ++p_;
    }

    void decrement() noexcept
    {
        --p_;
    }

    void advance(std::ptrdiff_t n) noexcept
    {
        p_ += n;
    }

    std::ptrdiff_t distance_to(facade_ptr_iterator const& other) const noexcept
    {
        return other.p_ - p_;
    }

    T* p_ = nullptr;
};

template <typename T, typename U>
void same_type(U const&)
{
    HPX_TEST((std::is_same<T, U>::value));
}

int main()
{
    {
        int state = 0;
        tests::readable_iterator_test(counter_iterator<int const&>(&state), 0);

        state = 3;
        tests::readable_iterator_test(counter_iterator<proxy>(&state), 3);
        tests::writable_iterator_test(counter_iterator<proxy>(&state), 9, 7);

        HPX_TEST_EQ(state, 8);
    }

    {
        // These two lines should be equivalent (and both compile)
        input_iter p;
        (*p).mutator();
        p->mutator();

        same_type<input_iter::pointer>(p.operator->());
    }

    {
        int x = 0;
        iterator_with_proxy_reference i(x);
        HPX_TEST_EQ(x, 0);
        HPX_TEST_EQ(i.m_x, 0);
        ++(*i).m_x;
        HPX_TEST_EQ(x, 1);
        HPX_TEST_EQ(i.m_x, 1);
        ++i->m_x;
        HPX_TEST_EQ(x, 2);
        HPX_TEST_EQ(i.m_x, 2);
    }

    // Interoperable mutable and const random-access iterator_facade pairs
    {
        int values[] = {10, 20, 30, 40};
        facade_ptr_iterator<int> m0(values);
        facade_ptr_iterator<int> m2(values + 2);
        facade_ptr_iterator<int const> c0(m0);
        facade_ptr_iterator<int const> c3(values + 3);

        HPX_TEST(m0 == c0);
        HPX_TEST(c0 == m0);
        HPX_TEST(m0 != c3);
        HPX_TEST(c3 != m0);

        HPX_TEST(m0 < c3);
        HPX_TEST(m0 <= c3);
        HPX_TEST(m0 <= c0);
        HPX_TEST(!(m0 > c3));
        HPX_TEST(!(m0 >= c3));
        HPX_TEST(m0 >= c0);

        HPX_TEST(c3 > m2);
        HPX_TEST(c3 >= m2);
        HPX_TEST(c0 >= m0);
        HPX_TEST(!(c3 < m2));
        HPX_TEST(!(c3 <= m2));
        HPX_TEST(c0 <= m0);

        HPX_TEST_EQ(c3 - m0, static_cast<std::ptrdiff_t>(3));
        HPX_TEST_EQ(m0 - c3, static_cast<std::ptrdiff_t>(-3));
        HPX_TEST_EQ(m2 - c0, static_cast<std::ptrdiff_t>(2));
        HPX_TEST_EQ(c0 - m2, static_cast<std::ptrdiff_t>(-2));
    }

    return hpx::util::report_errors();
}
