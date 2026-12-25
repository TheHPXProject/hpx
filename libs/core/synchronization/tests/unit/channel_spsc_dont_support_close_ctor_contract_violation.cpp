//  Copyright (c) 2026 Jun Wu Wang
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/testing.hpp>
#include <hpx/synchronization/channel_spsc.hpp>

#include <contracts>
#include <cstdlib>
#include <string_view>

///////////////////////////////////////////////////////////////////////////////
// Tests that constructing channel_spsc in dont_support_close mode with
// size == 0 triggers the HPX_PRE contract violation. Exits with 0 when the
// expected precondition fires, 2 if an unexpected violation is reported, and 1
// if the constructor returns.
void handle_contract_violation(std::contracts::contract_violation const& v)
{
    std::string_view const predicate{v.comment()};

    HPX_TEST(v.kind() == std::contracts::assertion_kind::pre);
    HPX_TEST(predicate.find("size != 0") != std::string_view::npos);

    std::_Exit(hpx::util::report_errors() == 0 ? 0 : 2);
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    hpx::lcos::local::channel_spsc<int,
        hpx::lcos::local::channel_mode::dont_support_close>
        ch{0};

    return 1;
}
