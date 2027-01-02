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
//
// hpx::parcelset::with_lost_locality adds the lost locality to such an
// error, and is_locality_lost_error(e, locality_id) is true only for an error
// that names that locality. The locality is not sent with the exception: an
// error that came back from another locality names none.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

using hpx::parcelset::is_locality_lost_error;
using hpx::parcelset::with_lost_locality;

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

    // the error of a lost locality as HPX makes it, for the given mode
    std::exception_ptr make_lost(hpx::throwmode const mode)
    {
        return HPX_GET_EXCEPTION(
            hpx::error_code(hpx::error::locality_was_disconnected, mode),
            "make_lost", "lost");
    }

    std::error_code code_of(std::exception_ptr const& e)
    {
        try
        {
            std::rethrow_exception(e);
        }
        catch (hpx::exception const& he)
        {
            return he.code();
        }
        catch (...)
        {
            // HPX makes these errors as hpx::exception only
            HPX_TEST_MSG(false, "the error isn't an hpx::exception");
        }
        return {};
    }

    // whether the error names a lost locality at all, whichever it is
    bool names_a_locality(std::exception_ptr const& e)
    {
        try
        {
            std::rethrow_exception(e);
        }
        catch (hpx::exception const& he)
        {
            hpx::exception_info const* xi = hpx::get_exception_info(he);
            return xi != nullptr &&
                xi->get<hpx::parcelset::detail::lost_locality>() != nullptr;
        }
        catch (...)
        {
            // HPX makes these errors as hpx::exception only
            HPX_TEST_MSG(false, "the error isn't an hpx::exception");
        }
        return false;
    }

    void test_named_locality()
    {
        constexpr std::uint32_t lost_id = 3;
        constexpr std::uint32_t other_id = 4;

        for (auto const mode :
            {hpx::throwmode::plain, hpx::throwmode::lightweight})
        {
            std::exception_ptr const made = make_lost(mode);
            std::exception_ptr const named = with_lost_locality(made, lost_id);

            // it names the locality, and only that one
            HPX_TEST(is_locality_lost_error(named));
            HPX_TEST(names_a_locality(named));
            HPX_TEST(is_locality_lost_error(named, lost_id));
            HPX_TEST(!is_locality_lost_error(named, other_id));

            // an error that names no locality is no one's loss
            HPX_TEST(is_locality_lost_error(made));
            HPX_TEST(!is_locality_lost_error(made, lost_id));

            // as an hpx::exception
            try
            {
                std::rethrow_exception(named);
            }
            catch (hpx::exception const& he)
            {
                HPX_TEST(is_locality_lost_error(he, lost_id));
                HPX_TEST(!is_locality_lost_error(he, other_id));
            }

            // the error keeps its category and where it was reported
            HPX_TEST(code_of(named) == code_of(made));
            HPX_TEST_EQ(hpx::get_error_function_name(named),
                hpx::get_error_function_name(made));
            HPX_TEST_EQ(hpx::get_error_file_name(named),
                hpx::get_error_file_name(made));
            HPX_TEST_EQ(hpx::get_error_line_number(named),
                hpx::get_error_line_number(made));

            // naming it again names the last locality
            std::exception_ptr const renamed =
                with_lost_locality(named, other_id);
            HPX_TEST(is_locality_lost_error(renamed, other_id));
        }

        // anything else is returned as it is, and names no locality
        std::exception_ptr const other = HPX_GET_EXCEPTION(
            hpx::error::network_error, "test_named_locality", "other");
        HPX_TEST(with_lost_locality(other, lost_id) == other);
        HPX_TEST(!is_locality_lost_error(
            with_lost_locality(other, lost_id), lost_id));

        std::exception_ptr const runtime =
            std::make_exception_ptr(std::runtime_error("other"));
        HPX_TEST(with_lost_locality(runtime, lost_id) == runtime);
        HPX_TEST(!is_locality_lost_error(runtime, lost_id));

        HPX_TEST(!with_lost_locality(std::exception_ptr(), lost_id));
        HPX_TEST(!is_locality_lost_error(std::exception_ptr(), lost_id));
    }

    void test_named_locality_round_trip()
    {
        // installed by test_round_trip(), which runs first

        // An error that came back from another locality is still the error
        // of a lost locality, but it names none: the locality it came from
        // is not the one that is lost.
        constexpr std::uint32_t lost_id = 3;
        std::exception_ptr const arrived = round_trip(
            with_lost_locality(make_lost(hpx::throwmode::plain), lost_id));
        HPX_TEST(is_locality_lost_error(arrived));
        HPX_TEST(!is_locality_lost_error(arrived, lost_id));
        HPX_TEST(!names_a_locality(arrived));
    }
}    // namespace

int main()
{
    test_error_codes();
    test_exceptions();
    test_round_trip();
    test_named_locality();
    test_named_locality_round_trip();

    return hpx::util::report_errors();
}
