//  Copyright (c) 2026 Nick Derise
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/include/partitioned_vector.hpp>
#include <hpx/modules/testing.hpp>

#include <contracts>
#include <cstdlib>
#include <string_view>

void handle_contract_violation(std::contracts::contract_violation const& v)
{
    std::string_view const predicate = v.comment();

    HPX_TEST(v.kind() == std::contracts::assertion_kind::pre);
    HPX_TEST(predicate.find("pos < size()") != std::string_view::npos);

    std::_Exit(hpx::util::report_errors() == 0 ? 0 : 2);
}

int main()
{
    hpx::partitioned_vector<int> const values;
    [[maybe_unused]] auto element = values[0];

    return 1;
}
