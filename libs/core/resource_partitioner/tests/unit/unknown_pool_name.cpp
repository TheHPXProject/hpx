//  Copyright (c) 2026 Abhishek Kumar
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Looking up a thread pool by a name that doesn't exist throws bad_parameter,
// and the message lists the pools that do exist (#8630). The pool "custom"
// gets the first PU, so this needs two worker threads.

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>

#include <string>

// the braces check that the name is put into the message as it is and not
// used as a format string
constexpr char const* misspelled = "custm{}";

template <typename F>
void test_unknown_pool(F&& f)
{
    bool caught = false;
    try
    {
        f();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);

        std::string const what = e.what();
        HPX_TEST_NEQ(what.find(std::string("named '") + misspelled + "'"),
            std::string::npos);
        HPX_TEST_NEQ(what.find("(existing pools: 'default', 'custom')"),
            std::string::npos);
    }
    HPX_TEST(caught);
}

int hpx_main()
{
    // the partitioner
    test_unknown_pool([] { hpx::resource::get_pool_index(misspelled); });
    test_unknown_pool([] { hpx::resource::get_num_threads(misspelled); });

    // the thread manager
    test_unknown_pool([] { hpx::resource::get_thread_pool(misspelled); });

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool(
            "custom", hpx::resource::scheduling_policy::local_priority_fifo);

        hpx::resource::pu const& p = rp.numa_domains()[0].cores()[0].pus()[0];
        test_unknown_pool([&] { rp.add_resource(p, misspelled); });
        rp.add_resource(p, "custom");
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
