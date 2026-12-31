//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <hpx/hpx_main.hpp>

#include <cstddef>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace tuning = hpx::tuning;

void test_section_name()
{
    tuning::tuning_row row;
    row.scheduler = "local-priority-fifo";
    row.pool_size = 20;
    HPX_TEST_EQ(tuning::section_name(row),
        std::string("hpx.idle_tuning.local-priority-fifo.none.20"));

    row.scheduler = "local-priority-tuned-fifo";
    row.tuner = "adaptive-spin";
    row.pool_size = 40;
    HPX_TEST_EQ(tuning::section_name(row),
        std::string(
            "hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin.40"));

    // a row for pools of every size has no size in its name
    row.pool_size = tuning::any_pool_size;
    HPX_TEST_EQ(tuning::section_name(row),
        std::string("hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin"));
}

void test_to_ini()
{
    tuning::tuning_row row;
    row.scheduler = "local-priority-fifo";
    row.pool_size = 20;
    row.settings.push_back(tuning::tuned_setting{
        "hpx.min_idle_backoff_time", "55", "shortest sleep 55.2 us", false});
    row.settings.push_back(tuning::tuned_setting{
        "hpx.max_idle_backoff_time", "1000", "shortest sleep 55.2 us", true});

    std::string const ini = tuning::to_ini({row}, {"written by a test"}, 2026);

    auto const has = [&](char const* text) {
        bool const found = ini.find(text) != std::string::npos;
        HPX_TEST_MSG(found, text);
    };
    // the header of the written file, not of this one
    // REUSE-IgnoreStart
    has("# Copyright (c) 2026 TheHPXProject\n");
    has("# SPDX-License-Identifier: BSL-1.0\n");
    has("# Distributed under the Boost Software License, Version 1.0.");
    // REUSE-IgnoreEnd
    has("# written by a test\n");
    has("\n[hpx.idle_tuning.local-priority-fifo.none.20]\n");
    has("# shortest sleep 55.2 us\nmin_idle_backoff_time = 55\n");
    has("# shortest sleep 55.2 us (HPX's default)\n"
        "max_idle_backoff_time = 1000\n");

    // the file's version, before the tables
    has("\n[hpx.tuning]\n# the version of this file's format\n"
        "file_version = 2\n");
    HPX_TEST_EQ(tuning::file_version, 2);
    HPX_TEST(ini.find("[hpx.tuning]") < ini.find("[hpx.idle_tuning."));

    // the license header comes first
    HPX_TEST_EQ(ini.find("# Copyright"), std::string::size_type(0));
    // keys are written without "hpx."
    HPX_TEST_EQ(ini.find("hpx.min_idle_backoff_time"), std::string::npos);

    // the table is written as its sections
    std::vector<tuning::ini_section> const sections =
        tuning::to_sections({row});
    HPX_TEST_EQ(sections.size(), std::size_t(1));
    HPX_TEST_EQ(sections[0].name, tuning::section_name(row));
    HPX_TEST_EQ(sections[0].settings.size(), row.settings.size());
    // the idle settings under the row's section, where the runtime reads
    // them
    HPX_TEST_EQ(sections[0].settings[0].key,
        tuning::section_name(row) + ".min_idle_backoff_time");
    HPX_TEST_EQ(tuning::to_ini(sections, {"written by a test"}, 2026), ini);
}

// a tuner's setting (hpx.scheduler_tuner.<key>) goes into the row's section
// as <key>, where the runtime gives it to the tuner; a key with a further dot
// stays as it is
void test_tuner_setting()
{
    tuning::tuning_row const row{"local-priority-tuned-fifo", "adaptive-spin",
        tuning::any_pool_size,
        {tuning::tuned_setting{"hpx.min_idle_backoff_time", "50", "", true},
            tuning::tuned_setting{"hpx.scheduler_tuner.adaptive-spin.wake_cost",
                "75.7", "", false},
            tuning::tuned_setting{
                "hpx.scheduler_tuner.a.b.c", "1", "", false}}};
    std::vector<tuning::ini_section> const sections =
        tuning::to_sections({row});
    HPX_TEST_EQ(sections.size(), std::size_t(1));
    std::string const name = tuning::section_name(row);
    HPX_TEST_EQ(name,
        std::string("hpx.idle_tuning.local-priority-tuned-fifo.adaptive-spin"));
    HPX_TEST_EQ(sections[0].settings[0].key, name + ".min_idle_backoff_time");
    HPX_TEST_EQ(sections[0].settings[1].key, name + ".adaptive-spin.wake_cost");
    HPX_TEST_EQ(
        sections[0].settings[2].key, std::string("hpx.scheduler_tuner.a.b.c"));
}

// long comments (a reason, a comment line, one word longer than a line) are
// broken into lines of at most max_comment_line characters, every word kept
void test_long_comments()
{
    std::string reason;
    for (int i = 0; i != 40; ++i)
        reason += "word" + std::to_string(i) + " ";
    std::string const long_word(250, 'x');

    tuning::ini_section section{"hpx.parcel", {}};
    section.settings.push_back(
        tuning::tuned_setting{"hpx.parcel.enable", "1", reason, true});
    std::string const ini =
        tuning::to_ini({section}, {reason, long_word}, 2026);

    std::size_t begin = 0;
    std::size_t lines = 0;
    std::string comments;
    // the pieces of the long word: comment lines of nothing but 'x'
    std::size_t long_word_pieces = 0;
    while (begin < ini.size())
    {
        std::size_t const end = ini.find('\n', begin);
        std::string const line = ini.substr(begin, end - begin);
        HPX_TEST_LTE(line.size(), tuning::max_comment_line);
        if (line.size() > 2 && line[0] == '#')
        {
            std::string const text = line.substr(line.find_first_not_of("# "));
            comments += text + " ";
            if (text.find_first_not_of('x') == std::string::npos)
                long_word_pieces += text.size();
        }
        ++lines;
        begin = end + 1;
    }
    HPX_TEST_LT(std::size_t(12), lines);

    // every word is still there, the long word in pieces
    for (int i = 0; i != 40; ++i)
    {
        HPX_TEST(comments.find("word" + std::to_string(i) + " ") !=
            std::string::npos);
    }
    HPX_TEST(comments.find("(HPX's default)") != std::string::npos);
    HPX_TEST_EQ(long_word_pieces, long_word.size());
    HPX_TEST(ini.find("\nenable = 1\n") != std::string::npos);
}

void test_plain_sections()
{
    // sections of another area, in one file with an idle tuning section
    tuning::ini_section parcel{"hpx.parcel.tcp", {}};
    parcel.settings.push_back(tuning::tuned_setting{
        "hpx.parcel.tcp.enable", "1", "fastest for large messages", true});
    parcel.settings.push_back(tuning::tuned_setting{
        "hpx.parcel.bootstrap", "tcp", "the only parcelport", false});
    // hpx.<name> in a section that isn't an idle tuning one stays in full
    parcel.settings.push_back(
        tuning::tuned_setting{"hpx.os_threads", "4", "one per core", false});
    // a reason over several lines
    parcel.settings.push_back(
        tuning::tuned_setting{"hpx.parcel.tcp.array_optimization", "0",
            "first line\nsecond line\r\nthird line\n", false});

    tuning::tuning_row row;
    row.scheduler = "local-priority-fifo";
    row.pool_size = 4;
    row.settings.push_back(tuning::tuned_setting{
        "hpx.min_idle_backoff_time", "55", "shortest sleep 55.2 us", false});

    std::vector<tuning::ini_section> sections = tuning::to_sections({row});
    sections.push_back(parcel);
    std::string const ini = tuning::to_ini(sections, {}, 2027);

    auto const has = [&](char const* text) {
        bool const found = ini.find(text) != std::string::npos;
        HPX_TEST_MSG(found, text);
    };
    has("# Copyright (c) 2027 TheHPXProject\n");
    has("\n[hpx.idle_tuning.local-priority-fifo.none.4]\n"
        "# shortest sleep 55.2 us\nmin_idle_backoff_time = 55\n");
    // a key in its own section is written relative to it
    has("\n[hpx.parcel.tcp]\n"
        "# fastest for large messages (HPX's default)\nenable = 1\n");
    // a key of another section is written in full (the reader takes a
    // key with dots from the root)
    has("# the only parcelport\nhpx.parcel.bootstrap = tcp\n");
    has("# one per core\nhpx.os_threads = 4\n");
    // every line of a reason is a comment line
    has("# first line\n# second line\n# third line\narray_optimization = 0\n");
    // without comment lines the header isn't followed by an empty comment
    HPX_TEST_EQ(ini.find("#\n\n"), std::string::npos);
    // the sections in the given order
    HPX_TEST(ini.find("[hpx.idle_tuning.") < ini.find("[hpx.parcel.tcp]"));

    // what HPX's ini reader makes of the file: every setting under its key
    std::string const file = "tuning_table_plain_sections.ini";
    {
        std::ofstream out(file);
        out << ini;
    }
    hpx::util::section read;
    read.read(file);
    std::remove(file.c_str());
    HPX_TEST_EQ(read.get_entry("hpx.parcel.bootstrap", ""), std::string("tcp"));
    HPX_TEST_EQ(read.get_entry("hpx.parcel.tcp.enable", ""), std::string("1"));
    HPX_TEST_EQ(read.get_entry("hpx.parcel.tcp.array_optimization", ""),
        std::string("0"));
    HPX_TEST_EQ(read.get_entry("hpx.idle_tuning.local-priority-fifo.none.4."
                               "min_idle_backoff_time",
                    ""),
        std::string("55"));
    HPX_TEST_EQ(read.get_entry("hpx.os_threads", ""), std::string("4"));
    HPX_TEST_EQ(read.get_entry(tuning::file_version_entry, ""),
        std::to_string(tuning::file_version));
    HPX_TEST_EQ(read.get_entry("hpx.parcel.tcp.os_threads", ""), std::string());
    HPX_TEST(!read.has_section("parcel"));
}

int main()
{
    test_section_name();
    test_to_ini();
    test_long_comments();
    test_plain_sections();
    test_tuner_setting();
    return hpx::util::report_errors();
}
