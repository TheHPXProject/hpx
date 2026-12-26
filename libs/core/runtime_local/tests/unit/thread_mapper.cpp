//  Copyright (c) 2020-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime.hpp>

#include <cstddef>
#include <latch>
#include <string>
#include <thread>
#include <vector>

namespace {

    void test_enumeration_metadata_lookup()
    {
        for (int iteration = 0; iteration < 3; ++iteration)
        {
            std::size_t visited = 0;
            bool const completed =
                hpx::enumerate_os_threads([&](hpx::os_thread_data const& data) {
                    auto const current = hpx::get_os_thread_data(data.label_);
                    HPX_TEST_EQ(current.label_, data.label_);
                    HPX_TEST(current.id_ == data.id_);
                    HPX_TEST_EQ(current.native_handle_, data.native_handle_);
                    HPX_TEST(current.type_ == data.type_);
                    ++visited;
                    return false;
                });
            HPX_TEST(!completed);
            HPX_TEST_EQ(visited, std::size_t(1));
        }
    }

    void enumerate_threads(std::size_t const num_custom_threads)
    {
        std::size_t counts[static_cast<std::size_t>(
                               hpx::os_thread_type::custom_thread) +
            1] = {0};

        bool const result = hpx::enumerate_os_threads(
            [&counts](hpx::os_thread_data const& data) {
                if (data.type_ != hpx::os_thread_type::unknown)
                {
                    HPX_TEST(static_cast<std::size_t>(data.type_) <=
                        static_cast<std::size_t>(
                            hpx::os_thread_type::custom_thread));

                    ++counts[static_cast<std::size_t>(data.type_)];
                    HPX_TEST(data.label_.find(hpx::get_os_thread_type_name(
                                 data.type_)) != std::string::npos);
                }
                return true;
            });
        HPX_TEST(result);

        HPX_TEST_EQ(
            counts[static_cast<std::size_t>(hpx::os_thread_type::main_thread)],
            static_cast<std::size_t>(1));

        std::size_t const num_workers = hpx::get_num_worker_threads();
        HPX_TEST_EQ(counts[static_cast<std::size_t>(
                        hpx::os_thread_type::worker_thread)],
            num_workers);

#ifdef HPX_HAVE_IO_POOL
        std::size_t const num_io_threads = hpx::util::from_string<std::size_t>(
            hpx::get_config_entry("hpx.threadpools.io_pool_size", "0"));
        HPX_TEST_EQ(
            counts[static_cast<std::size_t>(hpx::os_thread_type::io_thread)],
            num_io_threads);
#endif

#ifdef HPX_HAVE_TIMER_POOL
        std::size_t const num_timer_threads =
            hpx::util::from_string<std::size_t>(
                hpx::get_config_entry("hpx.threadpools.timer_pool_size", "0"));
        HPX_TEST_EQ(
            counts[static_cast<std::size_t>(hpx::os_thread_type::timer_thread)],
            num_timer_threads);
#endif

        HPX_TEST_EQ(counts[static_cast<std::size_t>(
                        hpx::os_thread_type::custom_thread)],
            num_custom_threads);
    }

    void test_unregister()
    {
        hpx::util::thread_mapper mapper;
        constexpr auto type = hpx::os_thread_type::custom_thread;
        auto const first = mapper.register_thread("first", type);
        std::latch registered(1);
        std::latch can_unregister(1);

        std::thread second([&] {
            mapper.register_thread("second", type);
            registered.count_down();
            can_unregister.wait();
            HPX_TEST(mapper.unregister_thread());
        });
        registered.wait();

        auto const second_index = mapper.get_thread_index("second");
        std::string const first_label = mapper.get_thread_label(first);
        HPX_TEST_EQ(first_label, "first");

        HPX_TEST(mapper.unregister_thread());
        HPX_TEST_EQ(mapper.get_thread_index("second"), second_index);
        HPX_TEST_EQ(first_label, "first");
        HPX_TEST(mapper.get_thread_label(first).empty());
        HPX_TEST_EQ(mapper.get_thread_id(first), std::thread::id{});

        std::size_t count = 0;
        mapper.enumerate_os_threads([&](hpx::os_thread_data const& data) {
            HPX_TEST_EQ(data.label_, "second");
            ++count;
            return true;
        });
        HPX_TEST_EQ(count, std::size_t(1));

        can_unregister.count_down();
        second.join();

        // An old index must never act on a later registration.
        auto const third = mapper.register_thread("third", type);
        HPX_TEST_NEQ(third, first);
        HPX_TEST_NEQ(third, second_index);
        HPX_TEST(!mapper.revoke_callback(first));
        HPX_TEST(!mapper.revoke_callback(second_index));
        HPX_TEST(mapper.unregister_thread());
    }
}    // namespace

int hpx_main()
{
    test_unregister();
    enumerate_threads(0);
    test_enumeration_metadata_lookup();

    auto* rt = hpx::get_runtime_ptr();

    std::thread t([rt]() {
        hpx::register_thread(rt, "custom");
        enumerate_threads(1);
        test_enumeration_metadata_lookup();
        hpx::unregister_thread(rt);
    });
    t.join();

    std::thread later([rt]() {
        hpx::register_thread(rt, "later_custom");
        enumerate_threads(1);
        hpx::unregister_thread(rt);
    });
    later.join();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params const init_args;

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);

    return hpx::util::report_errors();
}
