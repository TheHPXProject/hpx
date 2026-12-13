//  Copyright (c) 2026 Apoorv Shah
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Note: Since CTest runs the same executable on both localities, the action is
// already implicitly registered on both sides. This test verifies that the
// HPX_REGISTER_FENCED_ACTION* macros compile cleanly and do not conflict with
// standard action registration.

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <cstdint>
#include <vector>

// 1-argument form: plain_add_action is already defined by HPX_PLAIN_ACTION,
// so only its fenced wrapper needs to be declared and registered.
int plain_add(int a, int b)
{
    return a + b;
}
HPX_PLAIN_ACTION(plain_add, plain_add_action)

HPX_REGISTER_FENCED_ACTION_DECLARATION(plain_add_action)
HPX_REGISTER_FENCED_ACTION(plain_add_action)

// 2-argument combined form: ns::mul_action is namespace-qualified, so both
// the action and its fenced wrapper are declared and registered together with
// an explicit serialization identifier.
namespace ns {

    int mul(int a, int b)
    {
        return a * b;
    }
    HPX_DEFINE_PLAIN_ACTION(mul, mul_action);
}    // namespace ns

HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(ns::mul_action, ns_mul_action)
HPX_REGISTER_ACTION_AND_FENCED(ns::mul_action, ns_mul_action)

int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST(!remotes.empty());

    if (!remotes.empty())
    {
        hpx::id_type const& remote = remotes.front();
        hpx::supervision::registry const r(remote);
        hpx::supervision::joined_peer const peer =
            r.join(hpx::launch::sync, remote);

        HPX_TEST_NEQ(peer.target, hpx::invalid_id);

        constexpr std::uint64_t epoch = 0;

        int const sum = hpx::supervision::dispatch_work<plain_add_action>(
            peer.target, epoch, 3, 4)
                            .get();
        HPX_TEST_EQ(sum, 7);

        int const prod = hpx::supervision::dispatch_work<ns::mul_action>(
            peer.target, epoch, 3, 4)
                             .get();
        HPX_TEST_EQ(prod, 12);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#endif
