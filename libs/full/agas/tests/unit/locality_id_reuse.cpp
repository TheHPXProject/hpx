//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality id is never given out again once its locality has left: state
// that is kept per locality id (the record of a lost locality, an explicit
// name, ...) and released asynchronously could otherwise be taken for the
// state of a later locality with the same id. A locality that asks for an id
// (hpx.locality, e.g. from --hpx:node) gets it only if no locality had it
// before, a new one otherwise.
//
// The test launches workers that connect and leave right away:
//  - the first one asks for id 1, which it gets;
//  - the second one asks for no id: the next id would be 1 again, it gets
//    another one;
//  - the third one asks for id 1 again and gets another one as well.

// The test and the worker are separate executables, as only a locality that
// connected late can leave (see hpx::disconnect).
#define HPX_HAVE_FORCE_NO_CXX_MODULES

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace fs = hpx::filesystem;
namespace process = hpx::components::process;

namespace {

    // Whether a locality with the given id is registered
    bool is_registered(std::uint32_t const locality_id)
    {
        std::vector<hpx::id_type> const localities = hpx::find_all_localities();
        return std::ranges::any_of(localities, [&](hpx::id_type const& id) {
            return hpx::naming::get_locality_id_from_id(id) == locality_id;
        });
    }

    // Launches the worker, which asks for the given id unless it is empty,
    // and returns the id it got, once it has left again
    std::uint32_t launch_and_leave(
        fs::path const& exe, std::string const& suggested_id)
    {
        std::vector<std::string> args = {"--hpx:threads=1"};
        if (!suggested_id.empty())
        {
            args.push_back("--hpx:ini=hpx.locality!=" + suggested_id);
        }

        process::child worker =
            process::launch_connecting_locality(fs::to_string(exe), args);
        std::uint32_t const locality_id = hpx::naming::get_locality_id_from_id(
            worker.locality(hpx::launch::sync));

        HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);

        // The locality has left once it isn't registered anymore, which
        // isn't reflected here synchronously: poll (bounded) until then.
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (is_registered(locality_id) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        HPX_TEST(!is_registered(locality_id));

        return locality_id;
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe =
        base_dir / "locality_id_reuse_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << "\n";

    // the suggested id is given out, as no locality had it before
    std::uint32_t const first = launch_and_leave(exe, "1");
    HPX_TEST_EQ(first, std::uint32_t(1));

    // the next id would be the one the first worker had
    std::uint32_t const second = launch_and_leave(exe, "");

    // the suggested id was given out before
    std::uint32_t const third = launch_and_leave(exe, "1");

    std::set<std::uint32_t> const ids = {
        hpx::get_locality_id(), first, second, third};
    HPX_TEST_EQ(ids.size(), std::size_t(4));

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

    // Make sure networking will not be disabled.
    std::vector<std::string> const cfg = {
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
