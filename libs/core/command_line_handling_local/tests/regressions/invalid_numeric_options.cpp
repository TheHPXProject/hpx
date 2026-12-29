//  Copyright (c) 2026 Vaatsalya Srivastava
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A non-numeric or negative value for a numeric command line option is a
// command line error: hpx::local::init reports it and returns -1. It used to
// let hpx::util::bad_lexical_cast (or a failed allocation for a value
// wrapped around from a negative number) escape, which terminates the process.

#include <hpx/config.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <string>
#include <vector>

namespace {

    int hpx_main()
    {
        return hpx::local::finalize();
    }

    void test_rejected(std::string const& option)
    {
        std::vector<std::string> arguments = {
            "invalid_numeric_options_test", option};

        std::vector<char*> args;
        for (std::string& a : arguments)
            args.push_back(a.data());
        args.push_back(nullptr);

        try
        {
            int const result = hpx::local::init(
                hpx_main, static_cast<int>(args.size() - 1), args.data());
            HPX_TEST_EQ_MSG(result, -1, option);
        }
        catch (...)
        {
            HPX_TEST_MSG(false, option + " threw instead of being rejected");
        }
    }
}    // namespace

int main()
{
    test_rejected("--hpx:threads=abc");
    test_rejected("--hpx:threads=-1");
    test_rejected("--hpx:cores=abc");
    test_rejected("--hpx:cores=-1");
    test_rejected("--hpx:ini=hpx.os_threads=abc");
    test_rejected("--hpx:ini=hpx.os_threads=-1");
    test_rejected("--hpx:ini=hpx.cores=abc");
    test_rejected("--hpx:ini=hpx.cores=-1");
    test_rejected("--hpx:ini=hpx.force_min_os_threads=abc");
    test_rejected("--hpx:ini=hpx.force_min_os_threads=-1");

    // text after the number is not ignored
    test_rejected("--hpx:ini=hpx.os_threads=4 abc");
    test_rejected("--hpx:ini=hpx.cores=1 abc");
    test_rejected("--hpx:ini=hpx.force_min_os_threads=2 abc");

    return hpx::util::report_errors();
}
