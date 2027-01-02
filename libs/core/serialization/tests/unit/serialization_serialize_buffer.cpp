//  Copyright (c) 2026 Shikha Bhadoria
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

    struct tracked_element
    {
        static inline int live = 0;
        static inline int throw_after = -1;

        std::string payload = "default_payload_exceeding_small_string_buffer";

        tracked_element()
        {
            if (throw_after == 0)
            {
                throw std::runtime_error("tracked_element default ctor failed");
            }
            if (throw_after > 0)
            {
                --throw_after;
            }
            ++live;
        }

        explicit tracked_element(std::string s)
          : payload(std::move(s))
        {
            ++live;
        }

        tracked_element(tracked_element const& other)
          : payload(other.payload)
        {
            ++live;
        }

        tracked_element& operator=(tracked_element const&) = default;

        ~tracked_element()
        {
            --live;
        }
    };

    template <typename T>
    struct tracking_allocator
    {
        using value_type = T;

        static inline int allocations = 0;
        static inline int deallocations = 0;
        static inline std::size_t last_dealloc_size = 0;

        static void reset_counts() noexcept
        {
            allocations = 0;
            deallocations = 0;
            last_dealloc_size = 0;
        }

        T* allocate(std::size_t n)
        {
            ++allocations;
            return std::allocator<T>{}.allocate(n);
        }

        void deallocate(T* p, std::size_t n) noexcept
        {
            ++deallocations;
            last_dealloc_size = n;
            std::allocator<T>{}.deallocate(p, n);
        }
    };

    template <typename T>
    struct tracking_deallocator
    {
        using value_type = T;

        static inline int deallocations = 0;
        static inline std::size_t last_dealloc_size = 0;

        static void reset_counts() noexcept
        {
            deallocations = 0;
            last_dealloc_size = 0;
        }

        void deallocate(T* p, std::size_t n) noexcept
        {
            ++deallocations;
            last_dealloc_size = n;
            std::allocator<T>{}.deallocate(p, n);
        }
    };

    void test_copy_constructors_no_double_construction()
    {
        using buf_t = hpx::serialization::serialize_buffer<tracked_element>;

        HPX_TEST_EQ(tracked_element::live, 0);
        {
            tracked_element src[3] = {tracked_element("one"),
                tracked_element("two"), tracked_element("three")};
            tracked_element const* csrc = src;
            auto dummy_deleter = [](tracked_element*) noexcept {};

            HPX_TEST_EQ(tracked_element::live, 3);

            {
                buf_t b1(src, 3, buf_t::copy);
                HPX_TEST_EQ(tracked_element::live, 6);
                HPX_TEST_EQ(b1[0].payload, std::string("one"));
                HPX_TEST_EQ(b1[2].payload, std::string("three"));

                buf_t b2(src, 3, buf_t::copy, dummy_deleter);
                HPX_TEST_EQ(tracked_element::live, 9);
                HPX_TEST_EQ(b2[1].payload, std::string("two"));

                buf_t b3(csrc, 3, buf_t::copy, dummy_deleter);
                HPX_TEST_EQ(tracked_element::live, 12);
                HPX_TEST_EQ(b3[0].payload, std::string("one"));

                buf_t b4(csrc, 3);
                HPX_TEST_EQ(tracked_element::live, 15);
                HPX_TEST_EQ(b4[1].payload, std::string("two"));

                buf_t b5(csrc, 3, dummy_deleter);
                HPX_TEST_EQ(tracked_element::live, 18);
                HPX_TEST_EQ(b5[2].payload, std::string("three"));

                buf_t b6(csrc, 3, buf_t::copy);
                HPX_TEST_EQ(tracked_element::live, 21);
                HPX_TEST_EQ(b6[0].payload, std::string("one"));
            }

            HPX_TEST_EQ(tracked_element::live, 3);
        }
        HPX_TEST_EQ(tracked_element::live, 0);
    }

    void test_two_allocator_deleter_lifetime_and_size()
    {
        using buf_t = hpx::serialization::serialize_buffer<tracked_element,
            std::allocator<tracked_element>>;
        using dealloc_t = tracking_deallocator<tracked_element>;

        dealloc_t::reset_counts();
        HPX_TEST_EQ(tracked_element::live, 0);

        std::allocator<tracked_element> alloc;
        dealloc_t dealloc;

        {
            tracked_element* raw = alloc.allocate(4);
            std::uninitialized_default_construct(raw, raw + 4);
            HPX_TEST_EQ(tracked_element::live, 4);

            std::shared_ptr<tracked_element[]> handle;
            {
                auto b = std::make_unique<buf_t>(raw, 4, alloc, dealloc);
                b->resize_norealloc(2);
                HPX_TEST_EQ(b->size(), static_cast<std::size_t>(2));
                handle = b->data_array();
            }

            HPX_TEST_EQ(tracked_element::live, 4);
            HPX_TEST_EQ(dealloc_t::deallocations, 0);

            handle.reset();
            HPX_TEST_EQ(tracked_element::live, 0);
            HPX_TEST_EQ(dealloc_t::deallocations, 1);
            HPX_TEST_EQ(
                dealloc_t::last_dealloc_size, static_cast<std::size_t>(4));
        }
    }

    void test_custom_allocator_exception_safety()
    {
        using alloc_t = tracking_allocator<tracked_element>;
        using buf_t =
            hpx::serialization::serialize_buffer<tracked_element, alloc_t>;

        alloc_t::reset_counts();
        HPX_TEST_EQ(tracked_element::live, 0);

        tracked_element::throw_after = 2;
        bool caught = false;
        try
        {
            buf_t b(4);
            (void) b;
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }
        tracked_element::throw_after = -1;

        HPX_TEST(caught);
        HPX_TEST_EQ(tracked_element::live, 0);
        HPX_TEST_EQ(alloc_t::allocations, 1);
        HPX_TEST_EQ(alloc_t::deallocations, 1);
        HPX_TEST_EQ(alloc_t::last_dealloc_size, static_cast<std::size_t>(4));
    }
}    // namespace

int main()
{
    test_copy_constructors_no_double_construction();
    test_two_allocator_deleter_lifetime_and_size();
    test_custom_allocator_exception_safety();

    return hpx::util::report_errors();
}
