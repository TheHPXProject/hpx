//  Copyright (c) 2026 adhithyaragavan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Test: HPX_PRE rejects update <= 0 in hpx::barrier::arrive.
// Requires the implementation to report the predicate text through comment()
// (as GCC does), so unrelated assertions cannot make this test pass.
// Exit: 0 for the expected violation, 2 for another, 1 if the call returns.

#include <hpx/barrier.hpp>
#include <hpx/modules/testing.hpp>

#include <contracts>
#include <cstdlib>
#include <string_view>

void handle_contract_violation(std::contracts::contract_violation const& v)
{
    std::string_view const predicate = v.comment();

    HPX_TEST(v.kind() == std::contracts::assertion_kind::pre);
    HPX_TEST(predicate.find("update > 0") != std::string_view::npos);

    std::_Exit(hpx::util::report_errors() == 0 ? 0 : 2);
}

int main()
{
    hpx::barrier<> b(2);

    [[maybe_unused]] auto token = b.arrive(0);

    return 1;
}
