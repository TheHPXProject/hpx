//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The counter /sensors/energy with a description of events in place of the
// kernel's. The clock of a core stands for its energy: one joule per second.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace pc = hpx::performance_counters;

fs::path top;       // stands in for /sys
fs::path source;    // of the events

void write(std::string const& name, std::string const& text)
{
    std::ofstream(source / name) << text << '\n';
}

void describe_clock()
{
    static_assert(PERF_TYPE_SOFTWARE == 1 && PERF_COUNT_SW_CPU_CLOCK == 0);

    write("type", "1");
    write("cpumask", "0");
    write("events/energy-pkg", "event=0x00");
    write("events/energy-pkg.scale", "1e-9");    // it counts nanoseconds
    write("events/energy-pkg.unit", "Joules");
}

// whether this process may count something on this core for all processes
bool is_allowed(int const core)
{
    perf_event_attr attr;
    std::memset(&attr, 0, sizeof(attr));
    attr.size = sizeof(attr);
    attr.type = PERF_TYPE_SOFTWARE;
    attr.config = PERF_COUNT_SW_CPU_CLOCK;

    long const fd = ::syscall(
        SYS_perf_event_open, &attr, -1, core, -1, PERF_FLAG_FD_CLOEXEC);
    if (fd < 0)
        return false;
    ::close(static_cast<int>(fd));
    return true;
}

// Returns a new counter, which exists already, so that the description may
// change. HPX keeps a counter under its name and would return that one again.
pc::performance_counter counter(std::string const& parameter)
{
    std::string const name = "/sensors{locality#0/total}/energy" + parameter;
    hpx::agas::unregister_name(hpx::launch::sync, "/counters" + name);

    pc::performance_counter c(name);
    HPX_TEST(c.get_id());
    return c;
}

pc::counter_value query(pc::performance_counter const& c, bool reset = false)
{
    return c.get_counter_value(hpx::launch::sync, reset);
}

// the counter exists, but has no value
void test_no_value(std::string const& parameter)
{
    pc::performance_counter const c = counter(parameter);
    HPX_TEST(query(c).status_ == pc::counter_status::invalid_data);
    c.reset(hpx::launch::sync);
    HPX_TEST(query(c).status_ == pc::counter_status::invalid_data);
}

void test_wrong_description(std::string const& file, std::string const& text)
{
    write(file, text);
    test_no_value("@pkg");
    describe_clock();
}

void test_unknown_part()
{
    bool caught = false;
    try
    {
        query(counter("@pgk"));
    }
    catch (hpx::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
}

void test_value(std::string const& parameter)
{
    using clock = std::chrono::steady_clock;
    auto const microseconds_since = [](clock::time_point const t) {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            clock::now() - t)
            .count();
    };

    // It counts from its creation on, or from the last reset. What it can't
    // have counted is certain, whatever the machine is doing.
    clock::time_point const before = clock::now();
    pc::performance_counter const c = counter(parameter);
    clock::time_point const created = clock::now();

    std::int64_t last = 0;
    for (int i = 0; i != 5; ++i)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::int64_t const at_least = microseconds_since(created);
        pc::counter_value const value = query(c);
        HPX_TEST(pc::status_is_valid(value.status_));
        HPX_TEST_LT(last, value.value_);
        HPX_TEST_LT(at_least / 2, value.value_);    // the clock may be coarse
        HPX_TEST_LTE(value.value_, microseconds_since(before) + 1000);
        last = value.value_;
    }

    // the value returned with a reset is the one before it
    clock::time_point const reset = clock::now();
    HPX_TEST_LTE(last, query(c, true).value_);
    std::int64_t value = query(c).value_;    // before the time is taken
    HPX_TEST_LTE(value, microseconds_since(reset) + 1000);

    clock::time_point const again = clock::now();
    c.reset(hpx::launch::sync);
    value = query(c).value_;
    HPX_TEST_LTE(value, microseconds_since(again) + 1000);
}

// all processors are added up
void test_two_cores()
{
    // the test describes these two cores, not all machines have both online
    if (!is_allowed(0) || !is_allowed(1))
        return;

    for (char const* cores : {"0-1", "0,1"})
    {
        write("cpumask", cores);
        pc::performance_counter const two = counter("@pkg");
        write("cpumask", "0");
        pc::performance_counter const one = counter("@pkg");

        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));

        // started and asked first, so what one has counted is less than half
        std::int64_t const energy = query(one).value_;
        HPX_TEST_LT(energy + energy / 2, query(two).value_);
    }
}

int hpx_main()
{
    // no such source of events
    test_no_value("@pkg");
    test_no_value("");

    fs::create_directories(source / "events");
    describe_clock();

    test_unknown_part();
    test_no_value("@ram");    // known, but this machine doesn't count it

    test_wrong_description("type", "none");
    test_wrong_description("type", "4294967295");    // no such source
    test_wrong_description("cpumask", "");
    test_wrong_description("cpumask", "0,");
    test_wrong_description("cpumask", "1-0");
    test_wrong_description("cpumask", "1000000");    // no such core
    test_wrong_description("events/energy-pkg", "event=2");
    test_wrong_description("events/energy-pkg", "event=0x02,umask=0x1");
    test_wrong_description("events/energy-pkg.scale", "0");
    test_wrong_description("events/energy-pkg.scale", "1e-9x");
    test_wrong_description("events/energy-pkg.unit", "Watts");

    if (is_allowed(0))
    {
        test_value("");
        test_value("@pkg");
        test_two_cores();
    }
    else
    {
        std::cout << "perf events aren't allowed, only tested without values\n";
        test_no_value("@pkg");
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    top = fs::temp_directory_path() /
        ("hpx_energy_sensor_" + std::to_string(::getpid()));
    fs::remove_all(top);
    source = top / "bus" / "event_source" / "devices" / "power";

    hpx::init_params params;
    // != as HPX doesn't know the entry before it loads the component
    params.cfg = {"hpx.sensors.path!=" + top.string()};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    fs::remove_all(top);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
