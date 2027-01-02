//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Copying a container must keep default_init_allocator around the allocator
// the wrapped allocator chooses for the copy. A std::pmr allocator chooses a
// default-constructed one (the default memory resource), and its own
// select_on_container_copy_construction returns the wrapped type, which the
// container could not take without the adaptor's own version.

#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <memory_resource>
#include <type_traits>
#include <utility>
#include <vector>

// A std::pmr allocator chooses the default memory resource for the copy.
void copy_with_pmr()
{
    using allocator_type = hpx::util::default_init_allocator<char,
        std::pmr::polymorphic_allocator<char>>;
    using container_type = std::vector<char, allocator_type>;

    // the copy's allocator keeps the adaptor's type
    static_assert(
        std::is_same_v<decltype(std::allocator_traits<allocator_type>::
                               select_on_container_copy_construction(
                                   std::declval<allocator_type const&>())),
            allocator_type>);

    std::pmr::monotonic_buffer_resource resource;
    container_type const original(16, 'x',
        allocator_type(std::pmr::polymorphic_allocator<char>(&resource)));
    HPX_TEST(original.get_allocator().resource() == &resource);

    // as std::pmr chooses on copy: the default memory resource
    container_type const copy(original);
    HPX_TEST(copy == original);
    HPX_TEST(
        copy.get_allocator().resource() == std::pmr::get_default_resource());
}

// std::allocator, as the message buffers use it (parcel_data_type).
void copy_with_std_allocator()
{
    using allocator_type = hpx::util::default_init_allocator<char>;
    using container_type = std::vector<char, allocator_type>;

    static_assert(
        std::is_same_v<decltype(std::allocator_traits<allocator_type>::
                               select_on_container_copy_construction(
                                   std::declval<allocator_type const&>())),
            allocator_type>);

    container_type const original(16, 'x');
    container_type const copy(original);
    HPX_TEST(copy == original);
    HPX_TEST(copy.get_allocator() == original.get_allocator());
}

int main()
{
    copy_with_pmr();
    copy_with_std_allocator();

    return hpx::util::report_errors();
}
