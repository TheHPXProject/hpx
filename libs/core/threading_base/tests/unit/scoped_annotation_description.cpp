//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// scoped_annotation sets the description of the calling task for its scope
// and restores the one from before afterwards.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <string>

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
namespace {

    std::string current_name()
    {
        hpx::threads::thread_description const desc =
            hpx::threads::get_thread_description(hpx::threads::get_self_id());
        return desc.kind() ==
                hpx::threads::thread_description::data_type::description ?
            std::string(desc.get_description()) :
            std::string();
    }

    void test_scoped_annotation()
    {
        hpx::threads::set_thread_description(
            hpx::threads::get_self_id(), "outer");

        {
            hpx::scoped_annotation const ann("by name");
            HPX_TEST_EQ(current_name(), std::string("by name"));
        }
        HPX_TEST_EQ(current_name(), std::string("outer"));

        {
            // an explicit description is set, it isn't a function without
            // a name
            hpx::scoped_annotation const ann(
                hpx::threads::thread_description("explicit"));
            HPX_TEST_EQ(current_name(), std::string("explicit"));
        }
        HPX_TEST_EQ(current_name(), std::string("outer"));

#if !defined(HPX_HAVE_THREAD_DESCRIPTION_FULL)
        {
            // a function without a name leaves the description as it is
            hpx::scoped_annotation const ann([] {});
            HPX_TEST_EQ(current_name(), std::string("outer"));
        }
        HPX_TEST_EQ(current_name(), std::string("outer"));
#endif
    }
}    // namespace
#endif

int hpx_main()
{
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
    test_scoped_annotation();
#endif
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
