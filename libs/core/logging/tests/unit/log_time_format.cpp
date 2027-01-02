//  Copyright (c) 2027 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The formatter %time% has to write the whole fraction of the second for $micro
// and $nano, and has to use its default format if no other one is given.

#include <hpx/config.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <sstream>
#include <string>
#include <utility>

// keeps the last message in the given string
struct store_message : hpx::util::logging::destination::manipulator
{
    explicit store_message(std::string& text)
      : text_(text)
    {
    }

    void operator()(hpx::util::logging::message const& msg) override
    {
        text_ = msg.full_string();
    }

    std::string& text_;
};

std::string write_message(std::string const& format)
{
    std::string text;

    hpx::util::logging::writer::named_write writer;
    writer.set_destination("store", store_message(text));
    writer.write(format, "store");

    std::stringstream strm;
    strm << "message";
    writer(hpx::util::logging::message(std::move(strm)));

    return text;
}

void test_fractions()
{
    // the three values come from the same point in time
    for (int i = 0; i != 100; ++i)
    {
        std::string const text = write_message("%time%($mili $micro $nano)");

        HPX_TEST_EQ(text.size(), static_cast<std::size_t>(20));
        if (text.size() == 20)
        {
            std::string const mili = text.substr(0, 3);
            std::string const micro = text.substr(4, 6);
            std::string const nano = text.substr(11, 9);

            HPX_TEST_EQ(micro.substr(0, 3), mili);
            HPX_TEST_EQ(nano.substr(0, 6), micro);
        }
    }
}

void test_default_format()
{
    // $hh:$mm:$ss
    std::string const text = write_message("%time% |");

    HPX_TEST_EQ(text.size(), std::string("00:00:00 message").size());
    HPX_TEST_EQ(text.find(':'), static_cast<std::size_t>(2));
    HPX_TEST_EQ(text.rfind(':'), static_cast<std::size_t>(5));
}

int main()
{
    test_fractions();
    test_default_format();

    return hpx::util::report_errors();
}
