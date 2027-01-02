//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.default_scheduler_mode sets the mode of the default pool: it is read
// from the configuration the runtime starts with (the partitioner exists
// before that configuration is known). A pool created by the application
// keeps the mode it was given.
//
// The runtime is started with the program's name only, and with a scheduler
// that keeps the mode it is given (local-priority-fifo): the command line the
// tests are run with may name another one, and the work-requesting
// schedulers add modes of their own (fast idle mode, stealing).

#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using hpx::threads::policies::scheduler_mode;

namespace {

    // the mode of every worker of the default pool
    std::vector<scheduler_mode> modes_of_default_pool()
    {
        auto* const scheduler =
            hpx::resource::get_thread_pool("default").get_scheduler();
        std::size_t const num_threads =
            hpx::resource::get_num_threads("default");

        std::vector<scheduler_mode> modes;
        modes.reserve(num_threads);
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            modes.push_back(scheduler->get_scheduler_mode(i));
        }
        return modes;
    }

    // run the runtime with the given configuration and return the modes of
    // the default pool's workers
    char* program_ = nullptr;

    template <typename F>
    int init(F&& f, hpx::local::init_params& init_args)
    {
        char* argv[] = {program_, nullptr};
        init_args.cfg.emplace_back("hpx.os_threads=2");
        init_args.cfg.emplace_back("hpx.scheduler=local-priority-fifo");
        return hpx::local::init(HPX_FORWARD(F, f), 1, argv, init_args);
    }

    std::vector<scheduler_mode> run(std::vector<std::string> cfg,
        hpx::local::detail::rp_callback_type rp_callback = {})
    {
        std::vector<scheduler_mode> modes;

        hpx::local::init_params init_args;
        init_args.cfg = HPX_MOVE(cfg);
        init_args.rp_callback = HPX_MOVE(rp_callback);

        HPX_TEST_EQ(init(
                        [&]() {
                            modes = modes_of_default_pool();
                            return hpx::local::finalize();
                        },
                        init_args),
            0);
        return modes;
    }

    bool has(scheduler_mode const mode, scheduler_mode const flag)
    {
        return (mode & flag) != 0;
    }

    // fast idle mode on and steal_after_local off: neither is the default
    constexpr std::uint32_t configured =
        (scheduler_mode::default_ | scheduler_mode::fast_idle_mode) &
        ~scheduler_mode::steal_after_local;

    void test_default()
    {
        auto const modes = run({});
        HPX_TEST(!modes.empty());
        for (scheduler_mode const mode : modes)
        {
            HPX_TEST(!has(mode, scheduler_mode::fast_idle_mode));
            HPX_TEST(has(mode, scheduler_mode::steal_after_local));
        }
    }

    void test_configured()
    {
        auto const modes =
            run({"hpx.default_scheduler_mode=" + std::to_string(configured)});
        HPX_TEST(!modes.empty());
        for (scheduler_mode const mode : modes)
        {
            HPX_TEST(has(mode, scheduler_mode::fast_idle_mode));
            HPX_TEST(!has(mode, scheduler_mode::steal_after_local));
        }
    }

    // the application's own default pool keeps the mode it was created with
    void test_application_pool()
    {
        auto const modes =
            run({"hpx.default_scheduler_mode=" + std::to_string(configured)},
                [](hpx::resource::partitioner& rp,
                    hpx::program_options::variables_map const&) {
                    rp.create_thread_pool("default",
                        hpx::resource::scheduling_policy::local_priority_fifo,
                        scheduler_mode::default_);
                });
        HPX_TEST(!modes.empty());
        for (scheduler_mode const mode : modes)
        {
            HPX_TEST(!has(mode, scheduler_mode::fast_idle_mode));
            HPX_TEST(has(mode, scheduler_mode::steal_after_local));
        }
    }

    // a mode with bits that name no scheduler mode is refused, also bits
    // beyond those of a scheduler_mode, and a mode that is not a number
    bool refused(std::string const& mode)
    {
        hpx::local::init_params init_args;
        init_args.cfg = {"hpx.default_scheduler_mode=" + mode};
        return init([]() { return hpx::local::finalize(); }, init_args) != 0;
    }

    void test_unknown_mode()
    {
        // was part of the default mode, and is ignored
        HPX_TEST(!refused(std::to_string(configured | 0x4)));

        HPX_TEST(refused(std::to_string(std::uint32_t(1) << 31)));
        HPX_TEST(refused(std::to_string(std::uint64_t(1) << 32)));
        HPX_TEST(refused("fast"));
    }
}    // namespace

int main(int, char* argv[])
{
    program_ = argv[0];

    test_default();
    test_configured();
    test_application_pool();
    test_unknown_mode();

    return hpx::util::report_errors();
}
