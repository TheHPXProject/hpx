//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::parcelset::is_locality_lost_error accepts
// hpx::error::locality_was_disconnected in all of HPX's error categories,
// as an hpx::exception and in an exception_ptr, and nothing else: no other
// HPX error, no system error with the same value (also not wrapped in an
// hpx::exception), no other exception.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>

#include <exception>
#include <stdexcept>
#include <system_error>

using hpx::parcelset::is_locality_lost_error;

namespace {

    constexpr int lost_value =
        static_cast<int>(hpx::error::locality_was_disconnected);

    void test_error_codes()
    {
        // all four categories, as make_system_error_code produces them
        for (auto const mode :
            {hpx::throwmode::plain, hpx::throwmode::lightweight,
                hpx::throwmode::rethrow, hpx::throwmode::lightweight_rethrow})
        {
            HPX_TEST(is_locality_lost_error(hpx::make_system_error_code(
                hpx::error::locality_was_disconnected, mode)));
            HPX_TEST(!is_locality_lost_error(
                hpx::make_system_error_code(hpx::error::network_error, mode)));
        }

        // an hpx::error_code is a std::error_code
        hpx::error_code const ec(hpx::error::locality_was_disconnected, "lost",
            hpx::throwmode::lightweight);
        HPX_TEST(is_locality_lost_error(ec));

        // success, and the same value in other categories
        HPX_TEST(!is_locality_lost_error(std::error_code()));
        HPX_TEST(!is_locality_lost_error(
            std::error_code(lost_value, std::generic_category())));
        HPX_TEST(!is_locality_lost_error(
            std::error_code(lost_value, std::system_category())));
    }

    void test_exceptions()
    {
        hpx::exception const lost(
            hpx::error::locality_was_disconnected, "lost");
        HPX_TEST(is_locality_lost_error(lost));
        HPX_TEST(is_locality_lost_error(std::make_exception_ptr(lost)));

        hpx::exception const other(hpx::error::bad_parameter, "other");
        HPX_TEST(!is_locality_lost_error(other));
        HPX_TEST(!is_locality_lost_error(std::make_exception_ptr(other)));

        // an hpx::exception made from a system error with the same value
        hpx::exception const wrapped(
            std::error_code(lost_value, std::generic_category()));
        HPX_TEST(!is_locality_lost_error(wrapped));
        HPX_TEST(!is_locality_lost_error(std::make_exception_ptr(wrapped)));

        // as thrown by HPX_THROW_EXCEPTION, i.e. with exception info
        std::exception_ptr thrown;
        try
        {
            HPX_THROW_EXCEPTION(hpx::error::locality_was_disconnected,
                "test_exceptions", "lost");
        }
        catch (...)
        {
            thrown = std::current_exception();
        }
        HPX_TEST(is_locality_lost_error(thrown));

        HPX_TEST(!is_locality_lost_error(
            std::make_exception_ptr(std::runtime_error("other"))));
        HPX_TEST(!is_locality_lost_error(std::make_exception_ptr(42)));
        HPX_TEST(!is_locality_lost_error(std::exception_ptr()));
    }
}    // namespace

int main()
{
    test_error_codes();
    test_exceptions();

    return hpx::util::report_errors();
}
