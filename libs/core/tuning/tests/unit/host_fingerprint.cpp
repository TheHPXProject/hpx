//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>

#include <hpx/hpx_main.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

void test_add_and_find()
{
    tuning::host_fingerprint f;
    f.add("cpu_model", "a");
    f.add("host_name", "h", false);
    f.add("parcel_conduits", "ucx");
    HPX_TEST_EQ(f.entries.size(), std::size_t(3));

    // the same key replaces the value in place
    f.add("cpu_model", "b");
    HPX_TEST_EQ(f.entries.size(), std::size_t(3));
    HPX_TEST_EQ(f.entries[0].key, std::string("cpu_model"));
    HPX_TEST_EQ(f.entries[0].value, std::string("b"));

    HPX_TEST(f.find("host_name") != nullptr);
    HPX_TEST(!f.find("host_name")->compared);
    HPX_TEST(f.find("missing") == nullptr);
}

void test_describe_host()
{
    tuning::host_fingerprint const f =
        tuning::describe_host(hpx::threads::get_topology());

    // the core entries, each once
    std::set<std::string> keys;
    for (tuning::fingerprint_entry const& e : f.entries)
    {
        HPX_TEST_MSG(keys.insert(e.key).second, e.key.c_str());
        // keys are single words: no dot, no space
        HPX_TEST_EQ(e.key.find_first_of(". "), std::string::npos);
    }
    for (char const* key : {"host_name", "cpu_model", "architecture", "sockets",
             "numa_domains", "cores", "pus", "os_name", "os_release",
             "os_version", "hpx_version", "hpx_commit", "hpx_build_type",
             "compiler", "compiler_full", "stdlib",
             // the libraries every build registers (HPX is hpx_version)
             "library_boost", "library_hwloc"})
    {
        HPX_TEST_MSG(f.find(key) != nullptr, key);
    }
    HPX_TEST(f.find("library_hpx") == nullptr);

    // the compiler's name with its major and minor version only, as
    // "GNU C++ 14.2", "Clang 22.1" or "Microsoft Visual C++ 19.44"
    std::string const compiler = f.find("compiler")->value;
    std::string const version = compiler.substr(compiler.rfind(' ') + 1);
    HPX_TEST_MSG(version.find('.') != std::string::npos &&
            version.find('.') == version.rfind('.') &&
            version.find_first_not_of("0123456789.") == std::string::npos,
        compiler.c_str());
    HPX_TEST(!f.find("compiler_full")->value.empty());

    // a library is compared only where the profile has it too
    for (tuning::fingerprint_entry const& e : f.entries)
        HPX_TEST_EQ(e.required, e.key.rfind("library_", 0) != 0);

    // what every machine has
    HPX_TEST(!f.find("cores")->value.empty() && f.find("cores")->value != "0");
    HPX_TEST(!f.find("hpx_version")->value.empty());
    HPX_TEST(!f.find("compiler")->value.empty());
    // only the host's name isn't compared
    for (tuning::fingerprint_entry const& e : f.entries)
        HPX_TEST_EQ(e.compared, e.key != "host_name");
    // the commit and the build type of HPX are compared by hpx_tune only
    for (tuning::fingerprint_entry const& e : f.entries)
    {
        HPX_TEST_EQ(e.compared_at_startup,
            e.key != "host_name" && e.key != "hpx_commit" &&
                e.key != "hpx_build_type" && e.key != "compiler_full");
    }

    // an entry that isn't compared isn't compared at startup either
    tuning::host_fingerprint g;
    g.add("board", "b", false, true);
    HPX_TEST(!g.find("board")->compared_at_startup);
}

void test_comments_and_section()
{
    tuning::host_fingerprint f;
    f.add("host_name", "node01", false);
    f.add("cpu_model", "Some CPU ${not} $[expanded] $$ costs 5$", true, true);

    std::vector<std::string> const comments = tuning::to_comments(f);
    HPX_TEST_EQ(comments.size(), std::size_t(2));
    HPX_TEST_EQ(comments[0], std::string("fingerprint: host_name = node01"));
    // the comment lines keep the value as it is
    HPX_TEST_EQ(comments[1],
        std::string("fingerprint: cpu_model = Some CPU ${not} $[expanded] $$ "
                    "costs 5$"));

    tuning::ini_section const section = tuning::to_section(f);
    HPX_TEST_EQ(section.name, std::string("hpx.tuning.fingerprint"));
    HPX_TEST_EQ(section.settings.size(), std::size_t(2));
    // the reason says who compares an entry, if it isn't compared at
    // startup (as most are, which have no reason)
    HPX_TEST_EQ(section.settings[0].reason,
        std::string("for information, not compared"));
    HPX_TEST(section.settings[1].reason.empty());
    // an area's entry, compared by hpx_tune only
    tuning::host_fingerprint by_tool;
    by_tool.add("parcel_conduits", "ucx");
    HPX_TEST(!by_tool.find("parcel_conduits")->compared_at_startup);
    HPX_TEST_EQ(tuning::to_section(by_tool).settings[0].reason,
        std::string("compared with the host by hpx_tune --check only"));
    HPX_TEST_EQ(section.settings[1].key,
        std::string("hpx.tuning.fingerprint.cpu_model"));
    // a '$' before '{' or '[' doubled, any other '$' as it is
    HPX_TEST_EQ(section.settings[1].value,
        std::string("Some CPU $${not} $$[expanded] $$ costs 5$"));

    std::string const ini = tuning::to_ini({section}, {}, 2026);
    // the section's comment, after its name
    HPX_TEST(ini.find("\n[hpx.tuning.fingerprint]\n# every entry is compared "
                      "with the host at startup, unless its comment says "
                      "otherwise\n") != std::string::npos);
    HPX_TEST(
        ini.find("# for information, not compared\nhost_name = node01\n") !=
        std::string::npos);
    // no comment line before an entry compared at startup
    HPX_TEST(ini.find("node01\ncpu_model = Some CPU $${not} $$[expanded] $$ "
                      "costs 5$\n") != std::string::npos);
}

// a value with '#' (where the ini reader's comments start) and white space
// around it: stored as the reader gives it back from the written section, so
// that the profile read from the file and this host compare equal
void test_values_read_back()
{
    tuning::host_fingerprint f;
    f.add("os_version", "  #1 SMP PREEMPT_DYNAMIC Tue Aug 26 2025 ");
    f.add("cpu_model", "CPU #2");
    // a line break inside a value (the reader reads a value to the end of
    // its line) becomes a blank
    f.add("board", "Model A\nstepping B\r\nrev C");
    HPX_TEST_EQ(f.entries[0].value,
        std::string("%231 SMP PREEMPT_DYNAMIC Tue Aug 26 2025"));
    HPX_TEST_EQ(f.entries[1].value, std::string("CPU %232"));
    HPX_TEST_EQ(f.entries[2].value, std::string("Model A stepping B  rev C"));

    std::string const file = "host_fingerprint_read_back.ini";
    {
        std::ofstream out(file);
        out << tuning::to_ini({tuning::to_section(f)}, {}, 2026);
    }
    hpx::util::section ini;
    ini.read(file);
    std::remove(file.c_str());

    hpx::util::section const* const read =
        ini.get_section(tuning::fingerprint_section);
    HPX_TEST(read != nullptr);
    if (read == nullptr)
        return;

    tuning::host_fingerprint profile;
    for (tuning::fingerprint_entry const& e : f.entries)
    {
        HPX_TEST_EQ(read->get_entry(e.key, ""), e.value);
        profile.add(e.key, read->get_entry(e.key, ""));
    }
    HPX_TEST(tuning::mismatches(profile, f).empty());
}

void test_mismatches()
{
    tuning::host_fingerprint profile;
    profile.add("host_name", "node01", false);
    profile.add("cpu_model", "a");
    profile.add("cores", "64");
    profile.add("parcel_conduits", "ucx");

    tuning::host_fingerprint here = profile;
    here.add("host_name", "node02", false);
    HPX_TEST(tuning::mismatches(profile, here).empty());

    here.add("cores", "32");
    here.add("hpx_commit", "abc");
    here.entries.erase(here.entries.begin() + 3);    // parcel_conduits

    std::vector<std::string> const m = tuning::mismatches(profile, here);
    HPX_TEST_EQ(m.size(), std::size_t(3));
    HPX_TEST_EQ(m[0], std::string("cores: 64, here 32"));
    HPX_TEST_EQ(m[1], std::string("hpx_commit: not in the profile, here abc"));
    HPX_TEST_EQ(m[2], std::string("parcel_conduits: ucx, not here"));

    // an entry that isn't required (a library's version) is compared only
    // where the profile has it too
    tuning::host_fingerprint with_library = here;
    with_library.add("library_mpi", "Open MPI v5.0.10", true, true);
    with_library.entries.back().required = false;
    HPX_TEST_EQ(tuning::mismatches(profile, with_library).size(), m.size());
    tuning::host_fingerprint profile_with_library = profile;
    profile_with_library.add("library_mpi", "Open MPI v5.0.9");
    std::vector<std::string> const lm =
        tuning::mismatches(profile_with_library, with_library);
    HPX_TEST_EQ(lm.size(), m.size() + 1);
    HPX_TEST(std::find(lm.begin(), lm.end(),
                 std::string("library_mpi: Open MPI v5.0.9, here Open MPI "
                             "v5.0.10")) != lm.end());

    // its comment in the file says so
    HPX_TEST_EQ(tuning::to_section(with_library).settings.back().reason,
        std::string("compared only where the host has it too"));
}

// the fingerprint of a configuration, and the warning the runtime prints
// at startup when it isn't this host's
void test_startup_check()
{
    hpx::threads::topology const& topo = hpx::threads::get_topology();

    // a configuration without a fingerprint: nothing to compare
    hpx::util::section plain;
    plain.parse(
        "test", std::vector<std::string>{"[hpx]", "os_threads = 4"}, false);
    HPX_TEST(tuning::read_fingerprint(plain).entries.empty());
    HPX_TEST(tuning::fingerprint_warning(plain, topo).empty());

    // a file written on this host, read as the runtime reads it
    tuning::host_fingerprint here = tuning::describe_host(topo);
    here.add("parcel_conduits", "ucx");    // an area's entry
    std::string const file = "host_fingerprint_startup_check.ini";
    {
        std::ofstream out(file);
        out << tuning::to_ini({tuning::to_section(here)}, {}, 2026);
    }
    hpx::util::section config;
    config.read(file);
    std::remove(file.c_str());

    tuning::host_fingerprint const profile = tuning::read_fingerprint(config);
    HPX_TEST_EQ(profile.entries.size(), here.entries.size());
    // the area's entry, which the runtime can't describe, isn't compared
    HPX_TEST(tuning::mismatches_with_host(profile, tuning::describe_host(topo))
            .empty());
    std::vector<std::string> const all =
        tuning::mismatches(profile, tuning::describe_host(topo));
    HPX_TEST_EQ(all.size(), std::size_t(1));
    if (!all.empty())
        HPX_TEST_EQ(all[0], std::string("parcel_conduits: ucx, not here"));
    HPX_TEST(tuning::fingerprint_warning(config, topo).empty());

    // another commit and build type of HPX: compared by hpx_tune only
    config.parse("test",
        std::vector<std::string>{"[hpx.tuning.fingerprint]",
            "hpx_commit = 0123456789", "hpx_build_type = another type"},
        false);
    HPX_TEST_MSG(tuning::fingerprint_warning(config, topo).empty(),
        tuning::fingerprint_warning(config, topo).c_str());
    HPX_TEST_EQ(tuning::mismatches_with_host(tuning::read_fingerprint(config),
                    tuning::describe_host(topo))
                    .size(),
        std::size_t(2));

    // another version of HPX
    std::string const version =
        tuning::read_fingerprint(config).find("hpx_version")->value;
    config.parse("test",
        std::vector<std::string>{
            "[hpx.tuning.fingerprint]", "hpx_version = 0.0.1"},
        false);
    HPX_TEST(tuning::fingerprint_warning(config, topo)
                 .find("\n  hpx_version: 0.0.1, here ") != std::string::npos);
    config.parse("test",
        std::vector<std::string>{
            "[hpx.tuning.fingerprint]", "hpx_version = " + version},
        false);
    HPX_TEST(tuning::fingerprint_warning(config, topo).empty());

    // the same file measured on another processor
    config.parse("test",
        std::vector<std::string>{
            "[hpx.tuning.fingerprint]", "cpu_model = another CPU"},
        false);
    std::string const warning = tuning::fingerprint_warning(config, topo);
    HPX_TEST_EQ(warning.find("hpx: warning: "), std::string::size_type(0));
    HPX_TEST_MSG(
        warning.find("\n  cpu_model: another CPU, here ") != std::string::npos,
        warning.c_str());
    HPX_TEST(warning.find("parcel_conduits") == std::string::npos);
    HPX_TEST(
        warning.find("hpx.tuning.check_fingerprint=0") != std::string::npos);

    // with the check turned off
    config.parse("test",
        std::vector<std::string>{"[hpx.tuning]", "check_fingerprint = 0"},
        false);
    HPX_TEST(tuning::fingerprint_warning(config, topo).empty());
}

// the version of a file of tuned settings, as the runtime checks it
void test_file_version()
{
    auto const warning = [](std::string const& version) {
        hpx::util::section config;
        if (!version.empty())
        {
            config.parse("test",
                std::vector<std::string>{
                    "[hpx.tuning]", "file_version = " + version},
                false);
        }
        return tuning::file_version_warning(config);
    };

    // no version (no file, or one from before files had one), this
    // version: nothing to say
    HPX_TEST(warning("").empty());
    HPX_TEST(warning(std::to_string(tuning::file_version)).empty());

    // an older version (1: the tuner's settings outside their part's
    // section)
    for (std::string const older : {"0", "1"})
    {
        std::string const text = warning(older);
        HPX_TEST_EQ(text.find("hpx: warning: "), std::string::size_type(0));
        HPX_TEST_MSG(
            text.find("has version " + older + ", older than this HPX's " +
                std::to_string(tuning::file_version)) != std::string::npos,
            text.c_str());
    }

    // a newer version than this HPX knows
    std::string const newer = warning(std::to_string(tuning::file_version + 1));
    HPX_TEST_EQ(newer.find("hpx: warning: "), std::string::size_type(0));
    HPX_TEST_MSG(
        newer.find("has version " + std::to_string(tuning::file_version + 1) +
            ", this HPX knows the versions up to " +
            std::to_string(tuning::file_version)) != std::string::npos,
        newer.c_str());

    // not a number
    HPX_TEST(warning("one").find("isn't a number") != std::string::npos);
    HPX_TEST(warning("1x").find("isn't a number") != std::string::npos);

    // a file written by to_ini has this version
    std::string const file = "host_fingerprint_file_version.ini";
    {
        std::ofstream out(file);
        out << tuning::to_ini(std::vector<tuning::ini_section>{}, {}, 2026);
    }
    hpx::util::section config;
    config.read(file);
    std::remove(file.c_str());
    HPX_TEST_EQ(config.get_entry(tuning::file_version_entry, ""),
        std::to_string(tuning::file_version));
    HPX_TEST(tuning::file_version_warning(config).empty());
}

int main()
{
    test_add_and_find();
    test_describe_host();
    test_comments_and_section();
    test_values_read_back();
    test_mismatches();
    test_startup_check();
    test_file_version();
    return hpx::util::report_errors();
}
