//  Copyright (c) 2026 Jun Wu Wang
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/contracts.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace {

    std::vector<std::string> comments;

    void capturing_handler(hpx::contracts::contract_violation const& info)
    {
        char const* comment = info.comment();
        HPX_TEST(comment != nullptr);
        if (comment != nullptr)
        {
            comments.emplace_back(comment);
        }
    }

    void trigger_violation()
    {
        HPX_CONTRACT_ASSERT(1 == 2);    // NOLINT: intentional false assertion
    }
}    // namespace

int main()
{
    auto const prev_handler{
        hpx::contracts::set_violation_handler(capturing_handler)};

    // Trigger from the same source location so both comments must match
    trigger_violation();
    trigger_violation();

    hpx::contracts::set_violation_handler(prev_handler);

    HPX_TEST_EQ(comments.size(), std::size_t(2));
    if (comments.size() == 2)
    {
        HPX_TEST(comments[0].find("1 == 2") != std::string::npos);
        HPX_TEST_EQ(comments[0], comments[1]);
    }

    return hpx::util::report_errors();
}
