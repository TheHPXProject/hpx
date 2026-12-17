//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An environment value inserted by "${...}" is literal text, like the value
// inserted by "$[...]": it must not be expanded a second time. It used to be
// inserted without escaping, so a value containing "$[" or "${" was expanded
// again, and a self-referential value ("x${VAR}") grew without bound.

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdlib>
#include <string>

namespace {

    void set_env(char const* name, char const* value)
    {
#if defined(_WIN32)
        _putenv_s(name, value);
#else
        ::setenv(name, value, 1);
#endif
    }

    void unset_env(char const* name)
    {
#if defined(_WIN32)
        _putenv_s(name, "");
#else
        ::unsetenv(name);
#endif
    }

}    // namespace

#define ENV1 "HPX_INI_ENV_VALUE_TEST_1"
#define ENV2 "HPX_INI_ENV_VALUE_TEST_2"
#define ENV3 "HPX_INI_ENV_VALUE_TEST_3"
#define ENV_LOOP "HPX_INI_ENV_VALUE_TEST_LOOP"
#define ENV_UNSET "HPX_INI_ENV_VALUE_TEST_UNSET"

void test_env_value_is_literal()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    set_env(ENV1, "x$[x.value]");
    set_env(ENV2, "x${HOME}");
    set_env(ENV3, "x$${HOME}");

    // expanding "${VAR}" gives the environment value as it reads
    HPX_TEST_EQ(sec.expand("${" ENV1 "}"), std::string("x$[x.value]"));
    HPX_TEST_EQ(sec.expand("${" ENV2 "}"), std::string("x${HOME}"));
    HPX_TEST_EQ(sec.expand("${" ENV3 "}"), std::string("x$${HOME}"));

    // the same through add_entry (what --hpx:ini and config files use)
    sec.add_entry("a.env", "${" ENV1 "}");
    HPX_TEST_EQ(sec.get_entry("a.env"), std::string("x$[x.value]"));

    sec.parse("test.ini", "a.parsed=${" ENV2 "}", false);
    HPX_TEST_EQ(sec.get_entry("a.parsed"), std::string("x${HOME}"));

    // a set variable wins over its default, without expanding its value
    HPX_TEST_EQ(sec.expand("${" ENV1 ":fallback}"), std::string("x$[x.value]"));

    unset_env(ENV1);
    unset_env(ENV2);
    unset_env(ENV3);
}

void test_self_referential_env_value()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    // must terminate with the literal text instead of growing forever
    set_env(ENV_LOOP, "x${" ENV_LOOP "}");
    HPX_TEST_EQ(sec.expand("${" ENV_LOOP "}"), std::string("x${" ENV_LOOP "}"));

    sec.parse("test.ini", "a.loop=${" ENV_LOOP "}", false);
    HPX_TEST_EQ(sec.get_entry("a.loop"), std::string("x${" ENV_LOOP "}"));

    unset_env(ENV_LOOP);
}

void test_plain_env_value()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    set_env(ENV1, "plain");
    unset_env(ENV_UNSET);

    HPX_TEST_EQ(sec.expand("${" ENV1 "}"), std::string("plain"));
    HPX_TEST_EQ(sec.expand("${" ENV1 ":fallback}"), std::string("plain"));
    HPX_TEST_EQ(
        sec.expand("${" ENV_UNSET ":fallback}"), std::string("fallback"));
    HPX_TEST_EQ(sec.expand("$[x.value]"), std::string("value"));

    unset_env(ENV1);
}

int main()
{
    test_env_value_is_literal();
    test_self_referential_env_value();
    test_plain_env_value();
    return hpx::util::report_errors();
}
