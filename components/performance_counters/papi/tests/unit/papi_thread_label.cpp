//  Copyright (c) 2026 Pray Karia
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/components/performance_counters/papi/util/papi.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <latch>
#include <string>
#include <thread>
#include <vector>

int hpx_main()
{
    namespace pc = hpx::performance_counters;
    namespace papi = pc::papi::util;

    // The component initializes PAPI before hpx_main. Exercise bare discovery
    // on an HPX worker before this test performs any other PAPI operations.
    pc::counter_info bare_query;
    bare_query.fullname_ = "/papi";
    bool found_worker_template = false;
    HPX_TEST(pc::papi::discover_papi_counters(
        bare_query,
        [&](pc::counter_info const& info, hpx::error_code&) {
            found_worker_template |=
                info.fullname_ == "/papi{locality#*/worker-thread#*}";
            return true;
        },
        pc::discover_counters_mode::minimal, hpx::throws));
    HPX_TEST(found_worker_template);

    auto& runtime = hpx::get_runtime();
    auto& mapper = runtime.get_thread_mapper();
    auto const locality = runtime.get_locality_id(hpx::throws);
    auto const prefix = "locality#" + std::to_string(locality) + "/";
    // Round-trip concrete events when this machine exposes them.
    std::string const worker = "/papi{" + prefix + "worker-thread#0}/";
    HPX_TEST(pc::papi::discover_papi_counters(
        bare_query,
        [&](pc::counter_info const& info, hpx::error_code&) {
            if (info.fullname_.starts_with(worker))
            {
                bool validated = false;
                HPX_TEST(pc::papi::discover_papi_counters(
                    info,
                    [&](pc::counter_info const& concrete, hpx::error_code&) {
                        HPX_TEST_EQ(concrete.fullname_, info.fullname_);
                        validated = true;
                        return true;
                    },
                    pc::discover_counters_mode::full, hpx::throws));
                HPX_TEST(validated);
            }
            return true;
        },
        pc::discover_counters_mode::full, hpx::throws));

    auto const type = hpx::runtime_local::os_thread_type::custom_thread;
    auto const num_workers = hpx::get_num_worker_threads();
    auto const custom_worker = "worker-thread#" + std::to_string(num_workers);

    constexpr char retired_name[] = "papi-test-retired#4";
    std::latch retired_ready(1), retire(1);
    auto retired = std::thread([&] {
        mapper.register_thread(retired_name, type);
        retired_ready.count_down();
        retire.wait();
        HPX_TEST(mapper.unregister_thread());
    });
    retired_ready.wait();

    std::vector<std::string> const labels{prefix + "papi-test-custom",
        "papi-test-plain#6", prefix + "papi-test-shared#7",
        "papi-test-shared#7",
        "locality#" + std::to_string(locality + 1) + "/papi-test-foreign#8",
        prefix + "papi-test-custom-thread#7", prefix + "papi-test-leading#007",
        prefix + "papi-test-custom-node#7", "papi-test-custom-pool#7",
        prefix + "papi-test-overflow#9223372036854775808",
        prefix + "papi-test-max#9223372036854775807", "papi-test-custom#abc",
        prefix + "papi-test-custom#-1", "papi-test-custom#*",
        prefix + "papi-test-custom#", "pool#7",
        prefix + "papi-test-custom/extra", "papi-test-plain/extra#7", "#7",
        prefix + "bad}name#7", "bad}unindexed", custom_worker};
    std::vector<std::uint32_t> indices(labels.size());
    std::latch ready(static_cast<std::ptrdiff_t>(labels.size())), release(1);
    std::latch release_qualified(1), qualified_retired(1);
    std::vector<std::thread> workers;
    for (std::size_t i = 0; i != labels.size(); ++i)
    {
        workers.emplace_back([&, i] {
            indices[i] = mapper.register_thread(labels[i].c_str(), type);
            ready.count_down();
            (i == 2 ? release_qualified : release).wait();
            HPX_TEST(mapper.unregister_thread());
            if (i == 2)
            {
                qualified_retired.count_down();
            }
        });
    }
    ready.wait();
    // Retire a non-tail record while keeping later registrations live.
    retire.count_down();
    retired.join();

    auto const full = papi::get_counter_thread_names(
        locality, pc::discover_counters_mode::full);
    auto const minimal = papi::get_counter_thread_names(
        locality, pc::discover_counters_mode::minimal);
    // Discovery emits each name in this set once for each available event.
    HPX_TEST_EQ(minimal.count("worker-thread#*"), std::size_t(1));
    HPX_TEST(!full.contains("worker-thread#*"));
    for (std::size_t i = 0; i != num_workers; ++i)
    {
        auto const worker = "worker-thread#" + std::to_string(i);
        HPX_TEST(full.contains(worker));
        HPX_TEST(!minimal.contains(worker));
    }
    HPX_TEST(minimal.contains(custom_worker));
    HPX_TEST(full.contains(custom_worker));

    HPX_TEST(minimal.contains("papi-test-custom"));
    HPX_TEST(minimal.contains("papi-test-plain#*"));
    HPX_TEST(minimal.contains("papi-test-shared#*"));
    HPX_TEST(!minimal.contains("locality#*"));
    HPX_TEST(!minimal.contains("papi-test-retired#*"));
    HPX_TEST(!minimal.contains("papi-test-foreign#*"));
    HPX_TEST(!full.contains(retired_name));
    HPX_TEST(!full.contains("papi-test-foreign#8"));

    HPX_TEST(minimal.contains("papi-test-custom-thread#7"));
    HPX_TEST(!minimal.contains("papi-test-custom-thread#*"));
    HPX_TEST(!minimal.contains("papi-test-leading#*"));
    HPX_TEST(!full.contains("papi-test-leading#007"));

    HPX_TEST(minimal.contains("papi-test-custom-node#7"));
    HPX_TEST(minimal.contains("papi-test-custom-pool#7"));
    HPX_TEST(!minimal.contains("papi-test-custom-node#*"));
    HPX_TEST(!minimal.contains("papi-test-custom-pool#*"));
    HPX_TEST(!minimal.contains("papi-test-overflow#*"));
    HPX_TEST(!full.contains("papi-test-overflow#9223372036854775808"));

    for (auto const* name : {"papi-test-custom#abc", "papi-test-custom#-1",
             "papi-test-custom#*", "papi-test-custom#", "pool#7", "pool#*"})
    {
        HPX_TEST(!full.contains(name));
        HPX_TEST(!minimal.contains(name));
    }

    for (auto const* name : {"papi-test-custom/extra",
             "papi-test-plain/extra#7", "papi-test-plain/extra#*", "#7", "#*",
             "bad}name#7", "bad}name#*", "bad}unindexed"})
    {
        HPX_TEST(!full.contains(name));
        HPX_TEST(!minimal.contains(name));
    }

    // The public parser splits slash-delimited labels and rejects an empty
    // child name or a closing brace that prematurely ends the instance.
    pc::counter_path_elements subinstance;
    HPX_TEST(pc::status_is_valid(get_counter_path_elements(
        "/papi{" + prefix + "papi-test-custom/extra}/PAPI_TOT_INS",
        subinstance)));
    HPX_TEST_EQ(subinstance.instancename_, "papi-test-custom");
    HPX_TEST_EQ(subinstance.subinstancename_, "extra");
    std::string resolved_label;
    HPX_TEST_EQ(
        papi::get_counter_thread(subinstance, resolved_label), indices[0]);
    HPX_TEST_EQ(resolved_label, labels[0]);

    for (auto const* name : {"#7", "bad}name#7"})
    {
        pc::counter_path_elements invalid;
        hpx::error_code ec;
        HPX_TEST(!pc::status_is_valid(get_counter_path_elements(
            "/papi{" + prefix + name + "}/PAPI_TOT_INS", invalid, ec)));
        HPX_TEST(bool(ec));
    }

    pc::counter_path_elements noncanonical;
    HPX_TEST(pc::status_is_valid(get_counter_path_elements(
        "/papi{" + prefix + "papi-test-leading#007}/PAPI_TOT_INS",
        noncanonical)));
    HPX_TEST_EQ(noncanonical.instanceindex_, 7);

    auto check_resolution = [&](std::string const& instance,
                                std::size_t expected) {
        HPX_TEST_EQ(full.count(instance), std::size_t(1));
        pc::counter_path_elements path;
        HPX_TEST(pc::status_is_valid(get_counter_path_elements(
            "/papi{" + prefix + instance + "}/PAPI_TOT_INS", path)));
        std::string label;
        HPX_TEST_EQ(papi::get_counter_thread(path, label), indices[expected]);
        HPX_TEST_EQ(label, labels[expected]);
    };
    check_resolution("papi-test-custom", 0);
    check_resolution("papi-test-plain#6", 1);
    check_resolution("papi-test-shared#7", 2);
    check_resolution("papi-test-custom-thread#7", 5);

    check_resolution("papi-test-custom-node#7", 7);
    check_resolution("papi-test-custom-pool#7", 8);
    check_resolution("papi-test-max#9223372036854775807", 10);

    // Retiring the qualified registration exposes the still-live plain one.
    release_qualified.count_down();
    qualified_retired.wait();
    check_resolution("papi-test-shared#7", 3);

    // An event-only query keeps the portable worker template and does not
    // advertise an aggregate that the PAPI creator cannot instantiate.
    pc::counter_info query;
    query.fullname_ = "/papi/PAPI_TOT_INS";
    for (auto mode :
        {pc::discover_counters_mode::minimal, pc::discover_counters_mode::full})
    {
        std::vector<std::string> advertised;
        HPX_TEST(pc::papi::discover_papi_counters(
            query,
            [&](pc::counter_info const& info, hpx::error_code&) {
                advertised.push_back(info.fullname_);
                return true;
            },
            mode, hpx::throws));
        HPX_TEST(advertised ==
            (std::vector<std::string>{
                "/papi{locality#*/worker-thread#*}/PAPI_TOT_INS"}));
    }

    release.count_down();
    for (auto& worker : workers)
    {
        worker.join();
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
