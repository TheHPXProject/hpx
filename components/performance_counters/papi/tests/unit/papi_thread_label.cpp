// Copyright (c) 2019 The STE||AR-Group
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/components/performance_counters/papi/util/papi.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <string>
#include <thread>

int hpx_main()
{
    auto& mapper = hpx::get_runtime().get_thread_mapper();
    std::thread test([&] {
        auto const index = mapper.register_thread("locality#0/custom-thread#7",
            hpx::runtime_local::os_thread_type::custom_thread);
        hpx::performance_counters::counter_path_elements path;
        HPX_TEST(hpx::performance_counters::status_is_valid(
            get_counter_path_elements(
                "/papi{locality#0/custom-thread#7}/PAPI_TOT_INS", path)));
        std::string label;
        HPX_TEST_EQ(hpx::performance_counters::papi::util::get_counter_thread(
                        path, label),
            index);
        HPX_TEST_EQ(label, "locality#0/custom-thread#7");
        HPX_TEST(mapper.unregister_thread());
    });
    test.join();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
