//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.stacks.keep_resident as runtime_configuration reads it: the setting is
// parsed from the configuration, not assigned to the coroutines' global, so
// this covers what HPX_STACKS_KEEP_RESIDENT and --hpx:ini values become.

#include <hpx/config.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
namespace {

    char const* argv0 = "";

    // The value stack_keep_resident() returns for
    // --hpx:ini=hpx.stacks.keep_resident=<value>. Command line definitions
    // are applied after the built-in defaults, which would overwrite a
    // static definition of the same entry.
    std::size_t keep_resident(std::string const& value)
    {
        hpx::util::runtime_configuration cfg(argv0, hpx::runtime_mode::local);
        cfg.reconfigure(
            std::vector<std::string>{"hpx.stacks.keep_resident=" + value});
        return cfg.stack_keep_resident();
    }
}    // namespace
#endif

int main(int argc, char** argv)
{
#if defined(__linux) || defined(linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
    if (argc > 0)
        argv0 = argv[0];

    // The ini prefix falls back to this pointer when the loader cannot find
    // libhpx. It stays null until something sets it, which hpx::init does.
    hpx::util::set_hpx_prefix("/");

    // The built-in default reads HPX_STACKS_KEEP_RESIDENT. An exported value
    // is a valid override but would change the default checked below, so
    // this process removes it; nothing else runs here afterwards.
    unsetenv("HPX_STACKS_KEEP_RESIDENT");

    // Not set: the default, 0 (one page).
    {
        hpx::util::runtime_configuration const cfg(
            argv0, hpx::runtime_mode::local);
        HPX_TEST_EQ(cfg.stack_keep_resident(), std::size_t(0));
    }

    HPX_TEST_EQ(keep_resident("0"), std::size_t(0));
    HPX_TEST_EQ(keep_resident("32768"), std::size_t(32768));

    // Negative values and text that is no number mean the default; a
    // negative value must not wrap into a huge byte count.
    HPX_TEST_EQ(keep_resident("-1"), std::size_t(0));
    HPX_TEST_EQ(keep_resident("-32768"), std::size_t(0));
    HPX_TEST_EQ(keep_resident("abc"), std::size_t(0));

    // The largest std::size_t is kept as it is (it keeps the whole stack),
    // including values above the largest signed 64-bit integer.
    std::size_t const max = (std::numeric_limits<std::size_t>::max)();
    HPX_TEST_EQ(keep_resident(std::to_string(max)), max);
    if constexpr (sizeof(std::size_t) == 8)
    {
        HPX_TEST_EQ(keep_resident("9223372036854775808"),
            std::size_t(9223372036854775808ull));
    }
#else
    (void) argc;
    (void) argv;
#endif

    return hpx::util::report_errors();
}
