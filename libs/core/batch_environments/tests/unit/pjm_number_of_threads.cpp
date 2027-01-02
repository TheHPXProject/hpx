//  Copyright (c) 2027 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Without PJM_NODE_CORE and PJM_TOTAL_CORE the number of threads is the number
// of cores listed in FLIB_AFFINITY_ON_PROCESS. This list used to be read after
// the string holding it was destroyed.

#include <hpx/config.hpp>
#include <hpx/modules/batch_environments.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

void set_env(char const* name, char const* value)
{
#if defined(HPX_WINDOWS)
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void unset_env(char const* name)
{
#if defined(HPX_WINDOWS)
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

void test(char const* cores, std::size_t expected)
{
    set_env("FLIB_AFFINITY_ON_PROCESS", cores);

    std::vector<std::string> nodes;
    hpx::util::batch_environment const env(nodes);

    HPX_TEST(env.found_batch_environment());
    HPX_TEST_EQ(env.get_batch_name(), std::string("PJM"));
    HPX_TEST_EQ(
        env.retrieve_number_of_localities(), static_cast<std::size_t>(1));
    HPX_TEST_EQ(env.retrieve_number_of_threads(), expected);
}

int main()
{
    // an ALPS environment would be preferred
    unset_env("ALPS_APP_PE");

    set_env("PJM_NODE", "1");
    unset_env("PJM_NODE_CORE");
    unset_env("PJM_TOTAL_CORE");

    test("12", 1);
    test("12,13,14,15", 4);

    // the cores of one and of all core memory groups of a node of Fugaku
    test("12,13,14,15,16,17,18,19,20,21,22,23", 12);
    test("12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,"
         "35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,"
         "58,59",
        48);

    return hpx::util::report_errors();
}
