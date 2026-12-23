//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcelhandler has to know each of the configured parcelports, enabled or
// not. By default, several of them have the same priority (e.g. MPI, GASNet and
// OpenSHMEM): none may replace another one.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <sstream>
#include <string>
#include <vector>

// Every parcelport has a section [hpx.parcel.<name>] with its priority.
std::vector<std::string> get_configured_parcelports()
{
    std::vector<std::string> names;

    hpx::util::section const* parcel =
        hpx::get_runtime().get_config().get_section("hpx.parcel");
    HPX_TEST(parcel != nullptr);
    if (parcel != nullptr)
    {
        for (auto const& [name, section] : parcel->get_sections())
        {
            if (section.has_entry("priority"))
                names.push_back(name);
        }
    }
    return names;
}

std::size_t count(std::string const& text, std::string const& what)
{
    std::size_t n = 0;
    for (auto pos = text.find(what); pos != std::string::npos;
        pos = text.find(what, pos + 1))
    {
        ++n;
    }
    return n;
}

int main()
{
    std::vector<std::string> const names = get_configured_parcelports();
    HPX_TEST(!names.empty());

    std::ostringstream strm;
    hpx::get_runtime_distributed().get_parcel_handler().list_parcelports(strm);
    std::string const list = strm.str();

    for (std::string const& name : names)
    {
        HPX_TEST_EQ_MSG(count(list, "parcel port: " + name + ","),
            static_cast<std::size_t>(1), name + " is missing in:\n" + list);
    }
    HPX_TEST_EQ(count(list, "parcel port: "), names.size());

    return hpx::util::report_errors();
}
#endif
