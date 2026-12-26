//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A thread changes its descriptions while other threads read them, and
// another thread changes its LCO description at the same time. Every read has
// to give one of the descriptions that were set, never a mix of two.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iterator>
#include <vector>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
namespace {

    char const* const first = "first";
    char const* const second = "second";

    constexpr std::size_t num_reads = 100000;

    bool is_expected(hpx::threads::thread_description const& desc)
    {
        if (desc.kind() !=
            hpx::threads::thread_description::data_type::description)
        {
            return false;
        }
        char const* name = desc.get_description();
        return name == first || name == second;
    }

    void test_concurrent_reads(std::size_t const num_readers)
    {
        std::atomic<hpx::threads::thread_data*> writer{nullptr};

        // keeps the first writer's data alive until the second writer is done
        hpx::threads::thread_id_ref_type writer_ref;
        std::atomic<std::size_t> readers_done{0};
        std::atomic<std::size_t> unexpected{0};

        // the second writer changes the LCO description of the first one
        hpx::future<void> other_writer_done = hpx::async([&] {
            hpx::threads::thread_data* thrd = nullptr;
            while ((thrd = writer.load()) == nullptr)
            {
                hpx::this_thread::yield();
            }

            bool flip = false;
            while (readers_done.load() != num_readers)
            {
                thrd->set_lco_description(flip ? first : second);
                flip = !flip;
            }
        });

        hpx::future<void> writer_done = hpx::async([&] {
            auto const self = hpx::threads::get_self_id();
            hpx::threads::set_thread_description(self, first);
            hpx::threads::set_thread_lco_description(self, first);
            writer_ref = hpx::threads::thread_id_ref_type(self);
            writer.store(hpx::threads::get_thread_id_data(self));

            bool flip = false;
            while (readers_done.load() != num_readers)
            {
                char const* const name = flip ? first : second;
                hpx::threads::set_thread_description(self, name);
                hpx::threads::set_thread_lco_description(self, name);
                flip = !flip;
            }
        });

        std::vector<hpx::future<void>> readers;
        readers.reserve(num_readers);
        std::generate_n(std::back_inserter(readers), num_readers, [&] {
            return hpx::async([&] {
                hpx::threads::thread_data* thrd = nullptr;
                while ((thrd = writer.load()) == nullptr)
                {
                    hpx::this_thread::yield();
                }

                auto const num_unexpected =
                    std::count_if(hpx::util::counting_iterator<std::size_t>(0),
                        hpx::util::counting_iterator<std::size_t>(num_reads),
                        [thrd](std::size_t) {
                            return !is_expected(thrd->get_description()) ||
                                !is_expected(thrd->get_lco_description());
                        });
                unexpected += static_cast<std::size_t>(num_unexpected);
                ++readers_done;
            });
        });

        hpx::wait_all(readers);
        writer_done.get();
        other_writer_done.get();

        HPX_TEST_EQ(unexpected.load(), static_cast<std::size_t>(0));
    }
}    // namespace
#endif

int hpx_main()
{
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    std::size_t const num_threads = hpx::get_os_thread_count();
    if (num_threads > 2)
    {
        test_concurrent_reads(num_threads - 2);
    }
#endif
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
