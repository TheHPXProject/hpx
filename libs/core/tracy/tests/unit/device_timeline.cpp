//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Timelines of two devices, with zones that are given to them afterwards. The
// test needs no Tracy server, so it can't check what is recorded. With
// --wait-for-tracy it starts only once one is connected: the recording then has
// 100 zones "even" and 100 zones "odd" on each timeline, within "all zones".

#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/thread.hpp>

#include <chrono>
#include <cstdint>
#include <string>

std::uint64_t now()
{
    auto const t = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t).count());
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    using hpx::tracing::device_timeline;

    bool const wait = vm.count("wait-for-tracy") != 0;
    while (wait && !device_timeline::is_recording())
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    {
        std::string name("first device");
        device_timeline first(name.c_str());
        name = "overwritten";    // the timeline has a copy
        device_timeline second("second device");

        hpx::tracing::mark_event const all("all zones");
        std::uint64_t const begin = now();
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));

        for (std::uint64_t i = 0; i != 200; ++i)
        {
            name = i % 2 == 0 ? "even" : "odd";
            std::uint64_t const at = begin + i * 100'000;
            first.zone(name.c_str(), at, at + 80'000);
            second.zone(name.c_str(), at + 10'000, at + 20'000);
        }
        name.clear();
    }

    if (!wait)
    {
        // nothing is recorded while it is disabled, whoever is connected
        hpx::tracing::enable_tracing(false);
        HPX_TEST(!device_timeline::is_recording());
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description options;
    options.add_options()(
        "wait-for-tracy", "start only once a Tracy server is connected");

    hpx::init_params params;
    params.desc_cmdline = options;
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    return hpx::util::report_errors();
}
