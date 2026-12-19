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
//
// An exception sent to another locality loses the category of its error: an
// hpx::exception arrives with an HPX error of the same value. The round trip
// through the serialization of exceptions is checked as well.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <exception>
#include <stdexcept>
#include <system_error>
#include <vector>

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

    // Sends an exception the way it is sent to another locality (e.g. as the
    // result of a remote action) and returns what arrives there.
    std::exception_ptr round_trip(std::exception_ptr const& e)
    {
        std::vector<char> buffer;
        {
            hpx::serialization::output_archive oarchive(buffer);
            oarchive << e;
        }

        std::exception_ptr result;
        hpx::serialization::input_archive iarchive(buffer);
        iarchive >> result;
        return result;
    }

    void test_round_trip()
    {
        // The runtime installs the serialization of HPX's exceptions when it
        // starts; this test doesn't start one.
        hpx::serialization::detail::set_save_custom_exception_handler(
            &hpx::runtime_local::detail::save_custom_exception);
        hpx::serialization::detail::set_load_custom_exception_handler(
            &hpx::runtime_local::detail::load_custom_exception);

        // a lost locality stays one, also as thrown by HPX_THROW_EXCEPTION
        hpx::exception const lost(
            hpx::error::locality_was_disconnected, "lost");
        HPX_TEST(
            is_locality_lost_error(round_trip(std::make_exception_ptr(lost))));

        std::exception_ptr thrown;
        try
        {
            HPX_THROW_EXCEPTION(hpx::error::locality_was_disconnected,
                "test_round_trip", "lost");
        }
        catch (...)
        {
            thrown = std::current_exception();
        }
        HPX_TEST(is_locality_lost_error(round_trip(thrown)));

        // other errors don't become one
        hpx::exception const other(hpx::error::network_error, "other");
        HPX_TEST(!is_locality_lost_error(
            round_trip(std::make_exception_ptr(other))));

        // An hpx::exception made from a system error with the same value is
        // not a lost locality where it is thrown. It is one on arrival: only
        // the value of its error is sent, and it arrives as an HPX error.
        hpx::exception const wrapped(
            std::error_code(lost_value, std::generic_category()));
        HPX_TEST(!is_locality_lost_error(wrapped));
        HPX_TEST(is_locality_lost_error(
            round_trip(std::make_exception_ptr(wrapped))));

        // a std::system_error stays one, and is never a lost locality
        HPX_TEST(!is_locality_lost_error(
            round_trip(std::make_exception_ptr(std::system_error(
                std::error_code(lost_value, std::system_category()))))));
    }
}    // namespace

int main()
{
    test_error_codes();
    test_exceptions();
    test_round_trip();

    return hpx::util::report_errors();
}
