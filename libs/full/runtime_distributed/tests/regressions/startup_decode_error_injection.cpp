//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Debug regression test: a startup decode failure reported during
// runtime_distributed construction must not hang bootstrap peers.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/testing.hpp>

#if defined(HPX_DEBUG)
#include <hpx/modules/parcelset.hpp>
#endif

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

std::uint32_t get_runtime_locality_id()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(get_runtime_locality_id)

namespace {
    std::string startup_mode = "sequential";    // inject | off | sequential
    std::uint32_t current_node = static_cast<std::uint32_t>(-1);
    bool hpx_main_entered = false;
    bool check_action_ids = false;

    bool injection_has_fired()
    {
#if defined(HPX_DEBUG)
        return hpx::parcelset::detail::injection_has_fired();
#else
        return false;
#endif
    }

    std::vector<char*> with_injection_setting(
        int argc, char* argv[], std::string& override)
    {
        std::vector<char*> result;
        result.reserve(static_cast<std::size_t>(argc) + 2);
        for (int i = 0; i != argc; ++i)
        {
            std::string const arg = argv[i];
            if (arg.rfind("--hpx:ini=hpx.startup.inject_decode_error", 0) != 0)
            {
                result.push_back(argv[i]);
            }
        }
        result.push_back(override.data());
        result.push_back(nullptr);
        return result;
    }

    int run_runtime(int argc, char* argv[],
        hpx::program_options::options_description const& desc,
        std::string& escaped)
    {
        hpx::init_params init_args;
        init_args.desc_cmdline = desc;
        try
        {
            return hpx::init(argc, argv, init_args);
        }
        catch (std::exception const& e)
        {
            escaped = e.what();
            return -1;
        }
    }
}    // namespace

int hpx_main()
{
    hpx_main_entered = true;
    if (check_action_ids)
    {
        std::vector<hpx::id_type> const localities = hpx::find_all_localities();
        for (hpx::id_type const& id : localities)
        {
            HPX_TEST_EQ(hpx::async(get_runtime_locality_id_action(), id).get(),
                hpx::naming::get_locality_id_from_id(id));
        }
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    namespace po = hpx::program_options;
    po::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("startup-mode",
        po::value<std::string>()->default_value("sequential"),
        "inject | off | sequential");

    po::variables_map vm;
    po::store(po::command_line_parser(argc, argv)
                  .options(desc_commandline)
                  .allow_unregistered()
                  .run(),
        vm);
    po::notify(vm);

    startup_mode = vm["startup-mode"].as<std::string>();

    for (int i = 1; i < argc; ++i)
    {
        std::string const arg = argv[i];
        if (arg.rfind("--hpx:node=", 0) == 0)
        {
            current_node =
                static_cast<std::uint32_t>(std::stoul(arg.substr(11)));
        }
    }

    std::string injection_override;
    std::vector<char*> first_argv;
    int first_argc = argc;
    char** first_argv_data = argv;
    if (startup_mode == "sequential")
    {
        injection_override = "--hpx:ini=hpx.startup.inject_decode_error!=0";
        first_argv = with_injection_setting(argc, argv, injection_override);
        first_argc = static_cast<int>(first_argv.size()) - 1;
        first_argv_data = first_argv.data();
        check_action_ids = true;
    }

    int rc = 0;
    std::string escaped;
    rc = run_runtime(first_argc, first_argv_data, desc_commandline, escaped);

#if !defined(HPX_DEBUG)
    HPX_TEST_MSG(false, "test requires an HPX_DEBUG build");
#else
    bool const fired = injection_has_fired();

    if (startup_mode == "off" || startup_mode == "sequential")
    {
        HPX_TEST(escaped.empty());
        if (current_node == 0)
        {
            HPX_TEST(hpx_main_entered);
            HPX_TEST_EQ(rc, 0);
            HPX_TEST(!fired);
        }
        else
        {
            HPX_TEST_EQ(rc, 0);
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(!fired);
        }
    }
    else
    {
        // inject mode
        if (current_node != 0)
        {
            // The AGAS-root failure must prevent hosted localities from
            // completing startup.
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(!escaped.empty() || rc != 0);
        }
        else
        {
            HPX_TEST(escaped.empty());
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(fired);
            HPX_TEST_EQ(rc, -1);
        }
    }

    if (startup_mode == "sequential")
    {
        hpx_main_entered = false;
        rc = 0;
        escaped.clear();

        auto const unassigned_actions =
            hpx::actions::detail::action_registry::instance()
                .get_unassigned_typenames();
        auto const unassigned_serializations =
            hpx::serialization::detail::id_registry::instance()
                .get_unassigned_typenames();

        injection_override = "--hpx:ini=hpx.startup.inject_decode_error!=1";
        std::vector<char*> second_argv =
            with_injection_setting(argc, argv, injection_override);
        rc = run_runtime(static_cast<int>(second_argv.size()) - 1,
            second_argv.data(), desc_commandline, escaped);

        bool const second_fired = injection_has_fired();
        if (current_node == 0)
        {
            HPX_TEST(escaped.empty());
            HPX_TEST_EQ(rc, -1);
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(second_fired);
        }
        else
        {
            HPX_TEST(!hpx_main_entered);
            HPX_TEST(!escaped.empty() || rc != 0);
            HPX_TEST(!second_fired);
        }

        HPX_TEST(hpx::actions::detail::action_registry::instance()
                     .get_unassigned_typenames() == unassigned_actions);
        HPX_TEST(hpx::serialization::detail::id_registry::instance()
                     .get_unassigned_typenames() == unassigned_serializations);
    }
#endif

    return hpx::util::report_errors();
}

#endif    // !HPX_COMPUTE_DEVICE_CODE
