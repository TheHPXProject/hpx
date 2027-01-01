//  Copyright (c) 2026 The HPX Project
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>

template <typename Channel>
void test_close()
{
    Channel channel(1);
    HPX_TEST_EQ(channel.close(), std::size_t(0));

    bool threw = false;
    try
    {
        channel.close();
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::invalid_status);
        threw = true;
    }
    HPX_TEST(threw);
}

template <typename Channel>
concept supports_close = requires(Channel& channel) { channel.close(); };

using no_close_mpsc_channel = hpx::lcos::local::channel_mpsc<int,
    hpx::lcos::local::channel_mode::dont_support_close>;

static_assert(!supports_close<no_close_mpsc_channel>);

int hpx_main()
{
    test_close<hpx::lcos::local::channel_spsc<int>>();
    test_close<hpx::lcos::local::channel_mpsc<int>>();

    hpx::local::finalize();
    return hpx::util::report_errors();
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}
