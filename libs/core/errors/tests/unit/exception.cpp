//  Copyright (c) 2019 Thomas Heller
//  Copyright (c) 2017 Agustin Berge
//  Copyright (c) 2017 Google
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <exception>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

void throw_always()
{
    HPX_THROW_EXCEPTION(
        hpx::error::no_success, "throw_always", "simulated error");
}

std::exception_ptr test_transport()
{
    std::exception_ptr ptr;
    try
    {
        throw_always();
    }
    catch (...)
    {
        ptr = std::current_exception();
        HPX_TEST_EQ(
            hpx::get_error_what(ptr), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(ptr), "throw_always");
    }

    return ptr;
}

int main()
{
    bool exception_caught = false;

    try
    {
        throw_always();
    }
    catch (...)
    {
        exception_caught = true;
        auto ptr = std::current_exception();
        HPX_TEST_EQ(
            hpx::get_error_what(ptr), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(ptr), "throw_always");
    }
    HPX_TEST(exception_caught);

    exception_caught = false;
    try
    {
        throw_always();
    }
    catch (hpx::exception& e)
    {
        exception_caught = true;
        HPX_TEST_EQ(hpx::get_error_what(e), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(e), "throw_always");
    }
    HPX_TEST(exception_caught);

    exception_caught = false;
    try
    {
        throw_always();
    }
    catch (hpx::exception_info& e)
    {
        exception_caught = true;
        HPX_TEST_EQ(hpx::get_error_what(e), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(e), "throw_always");
    }
    HPX_TEST(exception_caught);

    {
        std::exception_ptr ptr = test_transport();
        HPX_TEST(ptr);
        HPX_TEST_EQ(
            hpx::get_error_what(ptr), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(ptr), "throw_always");
    }

    {
        std::exception_ptr ptr;
        std::thread t([&ptr]() { ptr = test_transport(); });
        t.join();
        HPX_TEST(ptr);
        HPX_TEST_EQ(
            hpx::get_error_what(ptr), "simulated error: HPX(no_success)");
        HPX_TEST_EQ(hpx::get_error_function_name(ptr), "throw_always");
    }

    // an error embedding the message of another one with the same code shows
    // the code once, a different code is kept
    {
        std::exception_ptr const inner = test_transport();

        exception_caught = false;
        try
        {
            HPX_THROW_EXCEPTION(hpx::error::no_success, "wrap_same",
                "wrapped: {}", hpx::get_error_what(inner));
        }
        catch (hpx::exception const& e)
        {
            exception_caught = true;
            HPX_TEST_EQ(hpx::get_error_what(e),
                "wrapped: simulated error: HPX(no_success)");
        }
        HPX_TEST(exception_caught);

        exception_caught = false;
        try
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, "wrap_other",
                "wrapped: {}", hpx::get_error_what(inner));
        }
        catch (hpx::exception const& e)
        {
            exception_caught = true;
            HPX_TEST_EQ(hpx::get_error_what(e),
                "wrapped: simulated error: HPX(no_success): "
                "HPX(bad_parameter)");
        }
        HPX_TEST(exception_caught);

        // the same code elsewhere in the message is the caller's and is kept
        exception_caught = false;
        try
        {
            HPX_THROW_EXCEPTION(hpx::error::no_success, "interior",
                "remote status: HPX(no_success); local status: ok");
        }
        catch (hpx::exception const& e)
        {
            exception_caught = true;
            HPX_TEST_EQ(hpx::get_error_what(e),
                "remote status: HPX(no_success); local status: ok: "
                "HPX(no_success)");
        }
        HPX_TEST(exception_caught);
    }

    {
        // HPX_GET_EXCEPTION records the function, file and line as
        // HPX_THROW_EXCEPTION does
        // (compilers differ in which line of a macro call that spans
        // several lines __LINE__ names)
        long const first = __LINE__ + 1;
        std::exception_ptr const e = HPX_GET_EXCEPTION(
            hpx::error::no_success, "get_exception_function", "made");
        long const last = __LINE__ - 1;
        HPX_TEST_EQ(hpx::get_error_function_name(e),
            std::string("get_exception_function"));
        HPX_TEST_LTE(first, hpx::get_error_line_number(e));
        HPX_TEST_LTE(hpx::get_error_line_number(e), last);
        HPX_TEST(hpx::get_error_file_name(e).find("exception.cpp") !=
            std::string::npos);
    }

    {
        // the std::error_code overload of get_exception forwards its
        // message instead of dropping it
        std::error_code const ec = hpx::make_error_code(hpx::error::no_success);

        hpx::exception const ex(ec, "simulated error_code error");
        HPX_TEST_EQ(ex.code(), ec);
        HPX_TEST_EQ(std::string(ex.what()),
            std::string("simulated error_code error: HPX(no_success)"));

        std::exception_ptr const ptr = hpx::detail::get_exception(ec,
            "simulated error_code error", hpx::throwmode::plain,
            "get_exception_error_code", __FILE__, __LINE__);
        HPX_TEST_EQ(hpx::get_error_what(ptr),
            std::string("simulated error_code error: HPX(no_success)"));
        HPX_TEST_EQ(
            hpx::get_error_function_name(ptr), "get_exception_error_code");

        // an empty message keeps the previous behavior: what() is just
        // the message of the error code
        std::exception_ptr const empty_ptr =
            hpx::detail::get_exception(ec, "", hpx::throwmode::plain,
                "get_exception_empty_msg", __FILE__, __LINE__);
        HPX_TEST_EQ(
            hpx::get_error_what(empty_ptr), std::string("HPX(no_success)"));
        HPX_TEST_EQ(hpx::get_error_function_name(empty_ptr),
            std::string("get_exception_empty_msg"));
    }

    // The last line of the multi-line exception must be indented
    // even if we have no trailing new-line
    {
        hpx::exception_list errors;
        errors.add(std::make_exception_ptr(
            std::runtime_error("first\nsecond\nthird")));
        errors.add(std::make_exception_ptr(std::runtime_error("fourth")));

        HPX_TEST_EQ(
            errors.get_message(), "\n  first\n  second\n  third\n  fourth\n");
    }

    return hpx::util::report_errors();
}
