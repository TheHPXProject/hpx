//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Localities may be lost when hpx::finalize() has been called: they stay
// registered with AGAS then, as supervision has ended by that time. Termination
// detection has to remove them, it would go on asking them forever otherwise.
//
// Three worker localities are launched (see force_disconnect_worker.cpp). The
// processes of the first and the third one are killed right before
// hpx::finalize(), without telling HPX. The token goes to the localities with
// the highest ids first: this locality fails to send it to the third worker, and
// the second worker to the first one. This program has to end nevertheless.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

namespace {

    // Launches a worker and returns it together with the locality it
    // registered as.
    std::pair<process::child, hpx::id_type> launch_worker(
        fs::path const& exe, std::uint64_t const spawn_id)
    {
        std::unordered_set<hpx::id_type> before;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            before.insert(id);
        }

        process::child worker = process::launch_connecting_locality(
            fs::to_string(exe), {"--hpx:threads=1"}, {}, spawn_id);
        worker.wait();
        HPX_TEST(worker);

        hpx::id_type new_locality;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            if (!before.contains(id))
            {
                new_locality = id;
                break;
            }
        }
        HPX_TEST(new_locality);
        return std::make_pair(HPX_MOVE(worker), new_locality);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    auto [first, first_id] = launch_worker(exe, 1);
    auto [second, second_id] = launch_worker(exe, 2);
    auto [third, third_id] = launch_worker(exe, 3);

    for (process::child* const lost : {&first, &third})
    {
        lost->terminate(hpx::launch::sync);
        [[maybe_unused]] int const killed =
            lost->wait_for_exit(hpx::launch::sync);
    }

    // nothing has noticed yet
    HPX_TEST_EQ(hpx::find_all_localities().size(), std::size_t(4));

    std::cout << "shutting down" << std::endl;
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities!=1",
        // look for lost localities soon; less than TCP needs to report a
        // refused connection
        "hpx.termination_detection.send_timeout!=20"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
