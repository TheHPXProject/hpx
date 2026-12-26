//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <atomic>

namespace {
    std::atomic<bool> ready{false};
}    // namespace

bool token_drop_ready()
{
    return ready.load();
}
HPX_PLAIN_ACTION(token_drop_ready, token_drop_ready_action)

int hpx_main()
{
    hpx::components::server::detail::dijkstra_drop_token_for_testing(true);
    ready.store(true);
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;
    return hpx::init(argc, argv, init_args);
}
