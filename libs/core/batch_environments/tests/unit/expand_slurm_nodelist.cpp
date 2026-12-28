//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The compressed node list of SLURM must expand to the names of all nodes.
// Names with more than one bracket ("rack[0-1]node[1-3]") used to expand to
// wrong names.

#include <hpx/config.hpp>
#include <hpx/modules/batch_environments.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include "hpx/batch_environments/detail/slurm_environment.hpp"

void set_env(char const* name, char const* value)
{
#if defined(HPX_WINDOWS)
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void test(char const* nodelist, std::vector<std::string> const& expected)
{
    set_env("SLURM_STEP_NODELIST", nodelist);

    std::vector<std::string> nodes;
    hpx::util::batch_environments::detail::slurm_environment const env(
        nodes, false);

    HPX_TEST(env.valid());
    HPX_TEST_MSG(nodes == expected, nodelist);
}

int main()
{
    set_env("SLURM_PROCID", "0");
    set_env("SLURM_NODEID", "0");
    set_env("SLURM_STEP_NUM_TASKS", "1");
    set_env("SLURM_STEP_TASKS_PER_NODE", "1");
    set_env("SLURM_CPUS_PER_TASK", "1");

    test("node1", {"node1"});
    test("n[1-2]", {"n1", "n2"});
    test("n[01-03,7],m5", {"n01", "n02", "n03", "n7", "m5"});
    test("n[1-2]-ib", {"n1-ib", "n2-ib"});

    // more than one bracket
    test("rack[0-1]node[1-3]",
        {"rack0node1", "rack0node2", "rack0node3", "rack1node1", "rack1node2",
            "rack1node3"});
    test("rack[0-1]node[1,3]",
        {"rack0node1", "rack0node3", "rack1node1", "rack1node3"});
    test("r[1,2]n[1-2,5]x",
        {"r1n1x", "r1n2x", "r1n5x", "r2n1x", "r2n2x", "r2n5x"});

    return hpx::util::report_errors();
}
