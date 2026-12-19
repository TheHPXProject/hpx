//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx_init.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <vector>

int hpx_main()
{
    hpx::id_type const old_id = hpx::find_here();
    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), std::size_t(1));
    if (remote.empty())
    {
        hpx::finalize();
        return hpx::util::report_errors();
    }
    hpx::id_type const new_id = remote.front();

    HPX_TEST(!hpx::agas::unregister_name(
        "/tests/conditional_symbolic_unbind/missing", hpx::invalid_id)
            .get());

    hpx::id_type const zero_gid(
        hpx::naming::invalid_gid, hpx::id_type::management_type::unmanaged);
    for (int i = 0; i != 2; ++i)
    {
        std::string const name = "/" + std::to_string(i) +
            "/tests/conditional_symbolic_unbind/zero_gid";
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, zero_gid));
        HPX_TEST(hpx::agas::unregister_name(name, zero_gid).get());
        HPX_TEST(!hpx::agas::unregister_name(name, zero_gid).get());
    }

    for (int i = 0; i != 16; ++i)
    {
        std::string const name = "/" + std::to_string(i % 2) +
            "/tests/conditional_symbolic_unbind/" + std::to_string(i);

        HPX_TEST(!hpx::agas::unregister_name(name, old_id).get());
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, old_id));
        HPX_TEST(hpx::agas::unregister_name(name, old_id).get());
        HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, new_id));

        // A late removal for the old binding must leave the new one intact.
        HPX_TEST(!hpx::agas::unregister_name(name, old_id).get());
        HPX_TEST_EQ(hpx::agas::resolve_name(hpx::launch::sync, name), new_id);
        HPX_TEST(hpx::agas::unregister_name(name, new_id).get());
        HPX_TEST(!hpx::agas::unregister_name(name, new_id).get());
    }

    hpx::finalize();
    return hpx::util::report_errors();
}

int main(int argc, char* argv[])
{
    return hpx::init(argc, argv);
}
