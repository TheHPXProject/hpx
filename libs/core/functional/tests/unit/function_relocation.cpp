//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Moving and swapping hpx::function and hpx::move_only_function must move a
// target that is stored in the small buffer with its move constructor: a
// std::list, std::set or std::map can hold pointers into itself. Targets that
// need a stricter alignment than the small buffer has must stay aligned.
// Targets whose move constructor may throw are stored on the heap, trivially
// copyable ones in the small buffer.

#include <hpx/modules/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <set>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int element_value(int value)
{
    return value;
}

int element_value(std::pair<int const, int> const& value)
{
    return value.first + value.second;
}

// walks the nodes of the container up to end()
template <typename Container>
int sum(Container const& c)
{
    int result = 0;
    std::size_t count = 0;
    for (auto const& value : c)
    {
        if (++count > c.size())
        {
            HPX_TEST(false);    // the iteration did not stop at end()
            return -1;
        }
        result += element_value(value);
    }
    return result;
}

// All callables below return 3 * base + 3.
constexpr int expected(int base)
{
    return 3 * base + 3;
}

struct make_list
{
    auto operator()(int base) const
    {
        return
            [c = std::list<int>{base, base + 1, base + 2}]() { return sum(c); };
    }
};

struct make_set
{
    auto operator()(int base) const
    {
        return
            [c = std::set<int>{base, base + 1, base + 2}]() { return sum(c); };
    }
};

struct make_map
{
    auto operator()(int base) const
    {
        return [c = std::map<int, int>{{base, 0}, {base + 1, 0},
                    {base + 2, 0}}]() { return sum(c); };
    }
};

// the same callable, too big for the small buffer
template <typename Make>
struct make_big
{
    auto operator()(int base) const
    {
        return [f = Make{}(base), padding = std::array<char, 64>{}]() {
            return f() + padding[0];
        };
    }
};

///////////////////////////////////////////////////////////////////////////////
template <typename Function, typename MakeA, typename MakeB>
void test_relocation(MakeA make_a, MakeB make_b)
{
    // move construction
    {
        Function f = make_a(1);
        HPX_TEST_EQ(f(), expected(1));

        Function g(std::move(f));
        f = make_a(10);    // reuses the small buffer of f
        HPX_TEST_EQ(g(), expected(1));
        HPX_TEST_EQ(f(), expected(10));
    }

    // move assignment
    {
        Function f = make_a(1);
        Function g = make_b(2);

        g = std::move(f);
        f = make_b(10);
        HPX_TEST_EQ(g(), expected(1));
        HPX_TEST_EQ(f(), expected(10));

        f = std::move(g);
        g = make_a(20);
        HPX_TEST_EQ(f(), expected(1));
        HPX_TEST_EQ(g(), expected(20));
    }

    // swap
    {
        Function f = make_a(1);
        Function g = make_b(2);

        f.swap(g);
        HPX_TEST_EQ(f(), expected(2));
        HPX_TEST_EQ(g(), expected(1));

        g.swap(f);
        HPX_TEST_EQ(f(), expected(1));
        HPX_TEST_EQ(g(), expected(2));

        std::swap(f, g);
        HPX_TEST_EQ(f(), expected(2));
        HPX_TEST_EQ(g(), expected(1));

        f.swap(f);
        HPX_TEST_EQ(f(), expected(2));
    }

    // swap with an empty function
    {
        Function f = make_a(1);
        Function g;

        f.swap(g);
        HPX_TEST(f.empty());
        HPX_TEST_EQ(g(), expected(1));

        f.swap(g);
        HPX_TEST_EQ(f(), expected(1));
        HPX_TEST(g.empty());
    }
}

template <typename Function, typename Make>
void test_relocation()
{
    test_relocation<Function>(Make{}, Make{});              // local/local
    test_relocation<Function>(Make{}, make_list{});         // local/local
    test_relocation<Function>(Make{}, make_big<Make>{});    // local/heap
    test_relocation<Function>(make_big<Make>{}, Make{});    // heap/local
    test_relocation<Function>(make_big<Make>{}, make_big<Make>{});    // heap
}

template <typename Function>
void test_containers()
{
    test_relocation<Function, make_list>();
    test_relocation<Function, make_set>();
    test_relocation<Function, make_map>();
}

///////////////////////////////////////////////////////////////////////////////
// a callable that points into itself
struct self_ref
{
    static inline int live = 0;

    int value;
    int const* self;

    explicit self_ref(int v) noexcept
      : value(v)
      , self(&value)
    {
        ++live;
    }

    self_ref(self_ref const& other) noexcept
      : value(other.value)
      , self(&value)
    {
        other.test_self_pointer();
        ++live;
    }

    self_ref(self_ref&& other) noexcept
      : value(other.value)
      , self(&value)
    {
        other.test_self_pointer();
        ++live;
    }

    self_ref& operator=(self_ref const&) = delete;
    self_ref& operator=(self_ref&&) = delete;

    ~self_ref()
    {
        test_self_pointer();
        self = nullptr;
        --live;
    }

    void test_self_pointer() const
    {
        HPX_TEST(self == &value);
    }

    int operator()() const
    {
        test_self_pointer();
        return value;
    }
};

template <typename T, typename Function>
bool is_in_small_buffer(Function const& f)
{
    auto const target =
        reinterpret_cast<std::uintptr_t>(f.template target<T>());
    auto const begin = reinterpret_cast<std::uintptr_t>(&f);
    return target >= begin && target < begin + sizeof(f);
}

template <typename Function>
void test_self_ref()
{
    {
        Function f = self_ref(1);
        HPX_TEST(is_in_small_buffer<self_ref>(f));
        HPX_TEST_EQ(f(), 1);

        Function g(std::move(f));
        HPX_TEST_EQ(g(), 1);

        f = self_ref(2);
        f = std::move(g);
        HPX_TEST_EQ(f(), 1);

        g = self_ref(3);
        f.swap(g);    // local/local
        HPX_TEST_EQ(f(), 3);
        HPX_TEST_EQ(g(), 1);

        Function h = make_big<make_list>{}(1);
        f.swap(h);    // local/heap
        HPX_TEST_EQ(f(), expected(1));
        HPX_TEST_EQ(h(), 3);
        h.swap(f);    // local/heap
        HPX_TEST_EQ(f(), 3);
        HPX_TEST_EQ(h(), expected(1));

        Function e;
        e.swap(f);    // empty/local
        HPX_TEST(f.empty());
        HPX_TEST_EQ(e(), 3);

        std::swap(e, g);
        HPX_TEST_EQ(e(), 1);
        HPX_TEST_EQ(g(), 3);
    }
    HPX_TEST_EQ(self_ref::live, 0);

    {
        // the vector moves its elements when it grows
        std::vector<Function> fs;
        for (int i = 0; i != 20; ++i)
        {
            fs.emplace_back(self_ref(i));
        }
        for (std::size_t i = 0; i != fs.size(); ++i)
        {
            HPX_TEST_EQ(fs[i](), static_cast<int>(i));
        }
        fs.erase(fs.begin());    // move assigns the remaining elements
        for (std::size_t i = 0; i != fs.size(); ++i)
        {
            HPX_TEST_EQ(fs[i](), static_cast<int>(i + 1));
        }
    }
    HPX_TEST_EQ(self_ref::live, 0);
}

///////////////////////////////////////////////////////////////////////////////
// a callable that needs a stricter alignment than the small buffer has
struct alignas(16) aligned_callable
{
    float values[4];

    int operator()() const
    {
        HPX_TEST_EQ(reinterpret_cast<std::uintptr_t>(this) % 16,
            static_cast<std::uintptr_t>(0));
        return static_cast<int>(values[3]);
    }
};

template <typename Function>
bool is_aligned(Function const& f)
{
    auto const target =
        reinterpret_cast<std::uintptr_t>(f.template target<aligned_callable>());
    return target != 0 && target % alignof(aligned_callable) == 0;
}

template <typename Function>
void test_overaligned()
{
    // at offset 8 of a struct
    struct holder
    {
        void* p = nullptr;
        Function f;
    };

    std::vector<holder> hs(4);
    for (std::size_t i = 0; i != hs.size(); ++i)
    {
        hs[i].f = aligned_callable{{0.f, 0.f, 0.f, static_cast<float>(i)}};
        HPX_TEST(is_aligned(hs[i].f));
        HPX_TEST_EQ(hs[i].f(), static_cast<int>(i));
    }

    holder h;
    h.f = std::move(hs[0].f);
    HPX_TEST(is_aligned(h.f));
    HPX_TEST_EQ(h.f(), 0);

    hs[1].f.swap(hs[2].f);
    HPX_TEST(is_aligned(hs[1].f));
    HPX_TEST(is_aligned(hs[2].f));
    HPX_TEST_EQ(hs[1].f(), 2);
    HPX_TEST_EQ(hs[2].f(), 1);

    hs[3].f.swap(hs[0].f);    // with an empty function
    HPX_TEST(is_aligned(hs[0].f));
    HPX_TEST_EQ(hs[0].f(), 3);

    // in a vector, the elements are sizeof(Function) bytes apart
    std::vector<Function> fs;
    for (int i = 0; i != 8; ++i)
    {
        fs.emplace_back(
            aligned_callable{{0.f, 0.f, 0.f, static_cast<float>(i)}});
    }
    for (std::size_t i = 0; i != fs.size(); ++i)
    {
        HPX_TEST(is_aligned(fs[i]));
        HPX_TEST_EQ(fs[i](), static_cast<int>(i));
    }
}

///////////////////////////////////////////////////////////////////////////////
// whether the target is stored inside the function object
template <typename T, typename Function>
bool is_local(Function const& f)
{
    auto const target =
        reinterpret_cast<std::uintptr_t>(f.template target<T>());
    auto const begin = reinterpret_cast<std::uintptr_t>(&f);
    return target >= begin && target < begin + sizeof(Function);
}

// small and trivially copyable
struct trivial_callable
{
    int value = 2;

    int operator()() const
    {
        return value;
    }
};

// small, but its move constructor may throw
struct throwing_move_callable
{
    int value = 1;

    throwing_move_callable() = default;
    throwing_move_callable(throwing_move_callable const&) = default;
    throwing_move_callable(throwing_move_callable&& other) noexcept(false)
      : value(other.value)
    {
    }

    int operator()() const
    {
        return value;
    }
};

// too big for the small buffer; its move constructor is declared but not
// defined, the function must not use it (the test would not link otherwise)
struct heap_only_callable
{
    int value = 4;
    std::array<char, 64> padding{};

    heap_only_callable() = default;
    heap_only_callable(heap_only_callable const&) = default;
    heap_only_callable(heap_only_callable&&) noexcept;

    int operator()() const
    {
        return value + padding[0];
    }
};

template <typename Function>
void test_placement()
{
    // trivially copyable targets stay in the small buffer
    {
        Function f = trivial_callable{};
        HPX_TEST(is_local<trivial_callable>(f));
        Function g = std::move(f);
        HPX_TEST(is_local<trivial_callable>(g));
        HPX_TEST_EQ(g(), 2);
    }

    // a target whose move constructor may throw goes to the heap, so that
    // the move operations of the function can't throw
    {
        Function f = throwing_move_callable{};
        HPX_TEST(f.template target<throwing_move_callable>() != nullptr);
        HPX_TEST(!is_local<throwing_move_callable>(f));
        Function g = std::move(f);
        HPX_TEST(!is_local<throwing_move_callable>(g));
        HPX_TEST_EQ(g(), 1);
    }

    // a target that is always on the heap is never moved
    {
        heap_only_callable const c{};
        Function f = c;
        HPX_TEST(!is_local<heap_only_callable>(f));
        Function g = std::move(f);
        f = trivial_callable{};
        f.swap(g);    // local/heap
        HPX_TEST(!is_local<heap_only_callable>(f));
        HPX_TEST_EQ(f(), 4);
        HPX_TEST_EQ(g(), 2);
    }
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    test_containers<hpx::function<int()>>();
    test_containers<hpx::move_only_function<int()>>();

    test_self_ref<hpx::function<int()>>();
    test_self_ref<hpx::move_only_function<int()>>();

    test_overaligned<hpx::function<int()>>();
    test_overaligned<hpx::move_only_function<int()>>();

    test_placement<hpx::function<int()>>();
    test_placement<hpx::move_only_function<int()>>();

    return hpx::util::report_errors();
}
