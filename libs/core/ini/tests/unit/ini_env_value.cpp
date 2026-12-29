//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An environment value inserted by "${...}" is literal text, like the value
// inserted by "$[...]": it must not be expanded a second time. It used to be
// inserted without escaping, so a value containing "$[" or "${" was expanded
// again, and a self-referential value ("${VAR}") grew without bound.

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
#define ENV4 "HPX_INI_ENV_VALUE_TEST_4"
#define ENV5 "HPX_INI_ENV_VALUE_TEST_5"
#define ENV6 "HPX_INI_ENV_VALUE_TEST_6"
#define ENV_LOOP "HPX_INI_ENV_VALUE_TEST_LOOP"
#define ENV_LOOP_PREFIXED "HPX_INI_ENV_VALUE_TEST_LOOP_PREFIXED"
#define ENV_UNSET "HPX_INI_ENV_VALUE_TEST_UNSET"

void test_env_value_is_literal()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    set_env(ENV1, "x$[x.value]");
    set_env(ENV2, "x${HOME}");
    set_env(ENV3, "x$${HOME}");
    set_env(ENV4, "$[x.value]");
    set_env(ENV5, "${HOME}");
    set_env(ENV6, "$${HOME}");

    // expanding "${VAR}" gives the environment value as it reads
    HPX_TEST_EQ(sec.expand("${" ENV1 "}"), std::string("x$[x.value]"));
    HPX_TEST_EQ(sec.expand("${" ENV2 "}"), std::string("x${HOME}"));
    HPX_TEST_EQ(sec.expand("${" ENV3 "}"), std::string("x$${HOME}"));
    HPX_TEST_EQ(sec.expand("${" ENV4 "}"), std::string("$[x.value]"));
    HPX_TEST_EQ(sec.expand("${" ENV5 "}"), std::string("${HOME}"));
    HPX_TEST_EQ(sec.expand("${" ENV6 "}"), std::string("$${HOME}"));

    // the same through add_entry (what --hpx:ini and config files use)
    sec.add_entry("a.env", "${" ENV1 "}");
    HPX_TEST_EQ(sec.get_entry("a.env"), std::string("x$[x.value]"));

    sec.add_entry("a.env.bracket", "${" ENV4 "}");
    HPX_TEST_EQ(sec.get_entry("a.env.bracket"), std::string("$[x.value]"));

    sec.add_entry("a.env.brace", "${" ENV5 "}");
    HPX_TEST_EQ(sec.get_entry("a.env.brace"), std::string("${HOME}"));

    sec.add_entry("a.env.escaped", "${" ENV6 "}");
    HPX_TEST_EQ(sec.get_entry("a.env.escaped"), std::string("$${HOME}"));

    sec.parse("test.ini", "a.parsed=${" ENV2 "}", false);
    HPX_TEST_EQ(sec.get_entry("a.parsed"), std::string("x${HOME}"));

    sec.parse("test.ini", "a.parsed.bracket=${" ENV4 "}", false);
    HPX_TEST_EQ(sec.get_entry("a.parsed.bracket"), std::string("$[x.value]"));

    sec.parse("test.ini", "a.parsed.brace=${" ENV5 "}", false);
    HPX_TEST_EQ(sec.get_entry("a.parsed.brace"), std::string("${HOME}"));

    // a set variable wins over its default, without expanding its value
    HPX_TEST_EQ(sec.expand("${" ENV1 ":fallback}"), std::string("x$[x.value]"));
    HPX_TEST_EQ(sec.expand("${" ENV4 ":fallback}"), std::string("$[x.value]"));
    sec.add_entry("a.env.fallback", "${" ENV4 ":fallback}");
    HPX_TEST_EQ(sec.get_entry("a.env.fallback"), std::string("$[x.value]"));

    unset_env(ENV1);
    unset_env(ENV2);
    unset_env(ENV3);
    unset_env(ENV4);
    unset_env(ENV5);
    unset_env(ENV6);
}

void test_self_referential_env_value()
{
    hpx::util::section sec;
    sec.add_entry("x.value", "value");

    // must terminate with the literal text instead of growing forever
    set_env(ENV_LOOP, "${" ENV_LOOP "}");
    set_env(ENV_LOOP_PREFIXED, "x${" ENV_LOOP_PREFIXED "}");

    HPX_TEST_EQ(sec.expand("${" ENV_LOOP "}"), std::string("${" ENV_LOOP "}"));
    HPX_TEST_EQ(sec.expand("${" ENV_LOOP_PREFIXED "}"),
        std::string("x${" ENV_LOOP_PREFIXED "}"));

    sec.add_entry("a.loop", "${" ENV_LOOP "}");
    HPX_TEST_EQ(sec.get_entry("a.loop"), std::string("${" ENV_LOOP "}"));

    sec.parse("test.ini", "a.parsed=${" ENV_LOOP "}", false);
    HPX_TEST_EQ(sec.get_entry("a.parsed"), std::string("${" ENV_LOOP "}"));

    unset_env(ENV_LOOP);
    unset_env(ENV_LOOP_PREFIXED);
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

    // fallback branches skip inserted text the same way
    HPX_TEST_EQ(
        sec.expand("${" ENV_UNSET ":$[x.value]}"), std::string("value"));
    HPX_TEST_EQ(
        sec.expand("${" ENV_UNSET ":$$[x.value]}"), std::string("$[x.value]"));
    sec.add_entry("a.fallback", "${" ENV_UNSET ":$[x.value]}");
    HPX_TEST_EQ(sec.get_entry("a.fallback"), std::string("value"));
    sec.add_entry("a.fallback.escaped", "${" ENV_UNSET ":$$[x.value]}");
    HPX_TEST_EQ(sec.get_entry("a.fallback.escaped"), std::string("$[x.value]"));

    unset_env(ENV1);
}

int main()
{
    test_env_value_is_literal();
    test_self_referential_env_value();
    test_plain_env_value();
    return hpx::util::report_errors();
}
