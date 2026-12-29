//  (C) Copyright Thomas Witt 2003.
//
//  Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/iterator_support/tests/iterator_tests.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iterator>
#include <list>
#include <numeric>
#include <set>
#include <type_traits>
#include <vector>

struct mult_functor
{
    // Functors used with transform_iterator must be
    // DefaultConstructible, as the transform_iterator must be
    // DefaultConstructible to satisfy the requirements for
    // TrivialIterator.
    mult_functor() {}
    mult_functor(int aa)
      : a(aa)
    {
    }

    int operator()(int b) const
    {
        return a * b;
    }

    int a;
};

template <typename Pair>
struct select1st_
{
    typename Pair::first_type const& operator()(Pair const& x) const
    {
        return x.first;
    }

    typename Pair::first_type& operator()(Pair& x) const
    {
        return x.first;
    }
};

struct one_or_four
{
    bool operator()(tests::dummy_type x) const
    {
        return x.foo() == 1 || x.foo() == 4;
    }
};

typedef std::deque<int> storage;
typedef std::deque<int*> pointer_deque;
typedef std::set<storage::iterator> iterator_set;

template <class T>
struct foo;

void blah(int) {}

struct my_gen
{
    typedef int result_type;

    my_gen()
      : n(0)
    {
    }

    int operator()()
    {
        return ++n;
    }

    int n;
};

struct no_default_value
{
    int v;

    no_default_value() = delete;

    explicit no_default_value(int x)
      : v(x)
    {
    }

    bool operator==(no_default_value const& other) const
    {
        return v == other.v;
    }
};

struct no_default_gen
{
    using result_type = no_default_value;

    int n = 0;

    result_type operator()()
    {
        return no_default_value(++n);
    }
};

template <typename V>
struct member_sub_base
{
    using iterator_category = std::random_access_iterator_tag;
    using value_type = std::remove_cv_t<V>;
    using difference_type = std::ptrdiff_t;
    using pointer = V*;
    using reference = V&;

    V* p = nullptr;

    member_sub_base() = default;

    explicit member_sub_base(V* ptr)
      : p(ptr)
    {
    }

    template <typename V2,
        typename = std::enable_if_t<std::is_convertible_v<V2*, V*>>>
    member_sub_base(member_sub_base<V2> const& other) noexcept
      : p(other.p)
    {
    }

    V& operator*() const noexcept
    {
        return *p;
    }

    member_sub_base& operator++() noexcept
    {
        ++p;
        return *this;
    }

    member_sub_base operator++(int) noexcept
    {
        member_sub_base tmp(*this);
        ++p;
        return tmp;
    }

    member_sub_base& operator--() noexcept
    {
        --p;
        return *this;
    }

    member_sub_base& operator+=(std::ptrdiff_t n) noexcept
    {
        p += n;
        return *this;
    }

    std::ptrdiff_t operator-(member_sub_base const& rhs) const noexcept
    {
        return p - rhs.p;
    }

    bool operator==(member_sub_base const& rhs) const noexcept
    {
        return p == rhs.p;
    }
};

template <typename V>
struct member_sub_iterator
  : hpx::util::iterator_adaptor<member_sub_iterator<V>, member_sub_base<V>, V,
        std::random_access_iterator_tag>
{
    using base_adaptor_type =
        hpx::util::iterator_adaptor<member_sub_iterator<V>, member_sub_base<V>,
            V, std::random_access_iterator_tag>;

    member_sub_iterator() = default;

    explicit member_sub_iterator(V* ptr)
      : base_adaptor_type(member_sub_base<V>(ptr))
    {
    }

    template <typename V2,
        typename = std::enable_if_t<std::is_convertible_v<V2*, V*>>>
    member_sub_iterator(member_sub_iterator<V2> const& other)
      : base_adaptor_type(other.base())
    {
    }
};

template <typename V>
struct ptr_iterator
  : hpx::util::iterator_adaptor<ptr_iterator<V>, V*, V,
        std::random_access_iterator_tag>
{
private:
    typedef hpx::util::iterator_adaptor<ptr_iterator<V>, V*, V,
        std::random_access_iterator_tag>
        base_adaptor_type;

public:
    ptr_iterator() {}

    ptr_iterator(V* d)
      : base_adaptor_type(d)
    {
    }

    template <typename V2>
    ptr_iterator(ptr_iterator<V2> const& x,
        typename std::enable_if<std::is_convertible<V2*, V*>::value>::type* =
            nullptr)
      : base_adaptor_type(x.base())
    {
    }
};

// Non-functional iterator for category modification checking
template <typename Iter, typename Category>
struct modify_traversal
  : hpx::util::iterator_adaptor<modify_traversal<Iter, Category>, Iter, void,
        Category>
{
};

template <typename T>
struct fwd_iterator
  : hpx::util::iterator_adaptor<fwd_iterator<T>,
        tests::forward_iterator_archetype<T>>
{
private:
    typedef hpx::util::iterator_adaptor<fwd_iterator<T>,
        tests::forward_iterator_archetype<T>>
        base_adaptor_type;

public:
    fwd_iterator() {}

    fwd_iterator(tests::forward_iterator_archetype<T> d)
      : base_adaptor_type(d)
    {
    }
};

template <typename T>
struct in_iterator
  : hpx::util::iterator_adaptor<in_iterator<T>,
        tests::input_iterator_archetype_no_proxy<T>>
{
private:
    typedef hpx::util::iterator_adaptor<in_iterator<T>,
        tests::input_iterator_archetype_no_proxy<T>>
        base_adaptor_type;

public:
    in_iterator() {}
    in_iterator(tests::input_iterator_archetype_no_proxy<T> d)
      : base_adaptor_type(d)
    {
    }
};

template <typename Iter>
struct constant_iterator
  : hpx::util::iterator_adaptor<constant_iterator<Iter>, Iter,
        typename std::iterator_traits<Iter>::value_type const>
{
    typedef hpx::util::iterator_adaptor<constant_iterator<Iter>, Iter,
        typename std::iterator_traits<Iter>::value_type const>
        base_adaptor_type;

    constant_iterator() {}
    constant_iterator(Iter it)
      : base_adaptor_type(it)
    {
    }
};

int main()
{
    tests::dummy_type array[] = {tests::dummy_type(0), tests::dummy_type(1),
        tests::dummy_type(2), tests::dummy_type(3), tests::dummy_type(4),
        tests::dummy_type(5)};
    int const N = sizeof(array) / sizeof(tests::dummy_type);

    // sanity check, if this doesn't pass the test is buggy
    tests::random_access_iterator_test(array, N, array);

    // Test the iterator_adaptor
    {
        ptr_iterator<tests::dummy_type> i(array);
        tests::random_access_iterator_test(i, N, array);

        ptr_iterator<tests::dummy_type const> j(array);
        tests::random_access_iterator_test(j, N, array);
        tests::const_nonconst_iterator_test(i, ++j);
    }

    // Test the iterator_traits
    {
        // Test computation of defaults
        typedef ptr_iterator<int> Iter1;

        // don't use std::iterator_traits here to avoid VC++ problems
        HPX_TEST((std::is_same<Iter1::value_type, int>::value));
        HPX_TEST((std::is_same<Iter1::reference, int&>::value));
        HPX_TEST((std::is_same<Iter1::pointer, int*>::value));
        HPX_TEST((std::is_same<Iter1::difference_type, std::ptrdiff_t>::value));

        HPX_TEST((std::is_convertible<Iter1::iterator_category,
            std::random_access_iterator_tag>::value));
    }

    {
        // Test computation of default when the Value is const
        typedef ptr_iterator<int const> Iter1;
        HPX_TEST((std::is_same<Iter1::value_type, int>::value));
        HPX_TEST((std::is_same<Iter1::reference, int const&>::value));

        //HPX_TEST(boost::is_readable_iterator<Iter1>::value);
        //HPX_TEST(boost::is_lvalue_iterator<Iter1>::value);

        HPX_TEST((std::is_same<Iter1::pointer, int const*>::value));
    }

    {
        // Test constant iterator idiom
        typedef ptr_iterator<int> BaseIter;
        typedef constant_iterator<BaseIter> Iter;

        Iter it;

        HPX_TEST((std::is_same<Iter::value_type, int>::value));
        HPX_TEST((std::is_same<Iter::reference, int const&>::value));
        HPX_TEST((std::is_same<Iter::pointer, int const*>::value));

        //HPX_TEST(boost::is_non_const_lvalue_iterator<BaseIter>::value);
        //HPX_TEST(boost::is_lvalue_iterator<Iter>::value);

        typedef modify_traversal<BaseIter, std::input_iterator_tag>
            IncrementableIter;

        HPX_TEST((std::is_same<BaseIter::iterator_category,
            std::random_access_iterator_tag>::value));
        HPX_TEST((std::is_same<IncrementableIter::iterator_category,
            std::input_iterator_tag>::value));
    }

    // Test the iterator_adaptor
    {
        ptr_iterator<tests::dummy_type> i(array);
        tests::random_access_iterator_test(i, N, array);

        ptr_iterator<tests::dummy_type const> j(array);
        tests::random_access_iterator_test(j, N, array);
        tests::const_nonconst_iterator_test(i, ++j);
    }

    // check operator-> with a forward iterator
    {
        tests::forward_iterator_archetype<tests::dummy_type> forward_iter;

        typedef fwd_iterator<tests::dummy_type> adaptor_type;

        adaptor_type i(forward_iter);
        int zero = 0;
        if (zero)    // don't do this, just make sure it compiles
        {
            HPX_TEST_EQ((*i).x_, i->foo());
        }
    }

    // check operator-> with an input iterator
    {
        tests::input_iterator_archetype_no_proxy<tests::dummy_type> input_iter;
        typedef in_iterator<tests::dummy_type> adaptor_type;
        adaptor_type i(input_iter);
        int zero = 0;
        if (zero)    // don't do this, just make sure it compiles
        {
            HPX_TEST_EQ((*i).x_, i->foo());
        }
    }

    // check that base_type is correct
    {
        // Test constant iterator idiom
        typedef ptr_iterator<int> BaseIter;

        HPX_TEST((std::is_same<BaseIter::base_type, int*>::value));
        HPX_TEST((std::is_same<constant_iterator<BaseIter>::base_type,
            BaseIter>::value));

        typedef modify_traversal<BaseIter, std::forward_iterator_tag>
            IncrementableIter;

        HPX_TEST((std::is_same<IncrementableIter::base_type, BaseIter>::value));
    }

    // check interoperable relational and distance operations on
    // iterator_adaptor
    {
        ptr_iterator<tests::dummy_type> i(array);
        ptr_iterator<tests::dummy_type const> j(array + 2);

        HPX_TEST(i < j);
        HPX_TEST(i <= j);
        HPX_TEST(!(i > j));
        HPX_TEST(!(i >= j));
        HPX_TEST(j > i);
        HPX_TEST(j >= i);
        HPX_TEST(!(j < i));
        HPX_TEST(!(j <= i));
        HPX_TEST_EQ(j - i, static_cast<std::ptrdiff_t>(2));
        HPX_TEST_EQ(i - j, static_cast<std::ptrdiff_t>(-2));

        // base iterators with homogeneous member operator- only
        member_sub_iterator<tests::dummy_type> mi(array);
        member_sub_iterator<tests::dummy_type const> mj(array + 3);
        HPX_TEST(mi < mj);
        HPX_TEST(mj > mi);
        HPX_TEST_EQ(mj - mi, static_cast<std::ptrdiff_t>(3));
        HPX_TEST_EQ(mi - mj, static_cast<std::ptrdiff_t>(-3));

        // base iterators without operator- (exercising std::distance fallback
        // across convertible heterogeneous bases)
        struct list_ra_iter
          : hpx::util::iterator_adaptor<list_ra_iter, std::list<int>::iterator,
                int, std::random_access_iterator_tag>
        {
            using base_t = hpx::util::iterator_adaptor<list_ra_iter,
                std::list<int>::iterator, int, std::random_access_iterator_tag>;
            using base_t::base_t;
        };
        struct list_ra_citer
          : hpx::util::iterator_adaptor<list_ra_citer,
                std::list<int>::const_iterator, int const,
                std::random_access_iterator_tag>
        {
            using base_t = hpx::util::iterator_adaptor<list_ra_citer,
                std::list<int>::const_iterator, int const,
                std::random_access_iterator_tag>;
            using base_t::base_t;
            list_ra_citer(list_ra_iter const& other)
              : base_t(other.base())
            {
            }
        };

        std::list<int> lst = {10, 20, 30, 40};
        list_ra_iter li(lst.begin());
        list_ra_citer lj(std::next(lst.cbegin(), 2));
        HPX_TEST(li < lj);
        HPX_TEST_EQ(lj - li, static_cast<std::ptrdiff_t>(2));

        list_ra_citer lc0(lst.cbegin());
        list_ra_iter lm2(std::next(lst.begin(), 2));
        HPX_TEST(lc0 < lm2);
        HPX_TEST_EQ(lm2 - lc0, static_cast<std::ptrdiff_t>(2));
    }

    // check default-constructed and active generator_iterator (including
    // non-default-constructible result_type)
    {
        hpx::util::generator_iterator<my_gen> default_a;
        hpx::util::generator_iterator<my_gen> default_b;
        HPX_TEST(default_a == default_b);

        my_gen gen;
        hpx::util::generator_iterator<my_gen> it(&gen);
        HPX_TEST(it != default_a);
        HPX_TEST_EQ(*it, 1);
        ++it;
        HPX_TEST_EQ(*it, 2);

        no_default_gen nd_gen;
        hpx::util::generator_iterator<no_default_gen> nd_it(&nd_gen);
        HPX_TEST_EQ((*nd_it).v, 1);
        ++nd_it;
        HPX_TEST_EQ((*nd_it).v, 2);
    }

    return hpx::util::report_errors();
}
