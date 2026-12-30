//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The counter /sensors/power with files in place of the kernel's. A named pipe
// without a writer stands for a device that doesn't answer: opening it hangs in
// the kernel.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace pc = hpx::performance_counters;

fs::path top;

// Writes a file as a whole, so that a read never finds a part of it, and
// without opening the old one, which may be a pipe.
void write(fs::path const& path, std::string const& text)
{
    fs::path const next = path.string() + ".new";
    std::ofstream(next) << text << '\n';
    fs::rename(next, path);
}

void add_device(std::string const& directory, std::string const& name)
{
    fs::create_directories(top / directory);
    write(top / directory / "name", name);
}

std::string counter_name(std::string const& device)
{
    return "/sensors{locality#0/total}/power@" + device;
}

pc::counter_value query(pc::performance_counter const& counter)
{
    return counter.get_counter_value(hpx::launch::sync);
}

// On a busy machine a value can be late. Not used where there must be none.
std::int64_t query_value(pc::performance_counter const& counter)
{
    pc::counter_value value = query(counter);
    for (int i = 0; i != 50 && !pc::status_is_valid(value.status_); ++i)
    {
        value = query(counter);
    }
    HPX_TEST(pc::status_is_valid(value.status_));
    return value.value_;
}

void test_value(std::string const& device, fs::path const& file)
{
    pc::performance_counter const counter(counter_name(device));

    // neither the value nor a query before changes what is read
    for (std::int64_t expected : {42000000, 0, 43000000})
    {
        write(file, std::to_string(expected));

        HPX_TEST_EQ(query_value(counter), expected);
    }

    // no number in it, and no file: no value, but the counter goes on
    write(file, "none");
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);

    fs::remove(file);
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);

    write(file, "7");
    HPX_TEST_EQ(query_value(counter), 7);
}

void test_no_answer()
{
    fs::path const file = top / "hwmon2" / "power1_input";
    fs::path const pipe = top / "pipe";

    HPX_TEST_EQ(::mkfifo(pipe.c_str(), 0600), 0);
    fs::create_hard_link(pipe, file);

    pc::performance_counter const counter(counter_name("silent"));

    // each query ends, although the first read hangs all the time
    auto const start = std::chrono::steady_clock::now();
    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);
    }
    HPX_TEST(
        std::chrono::steady_clock::now() - start < std::chrono::seconds(5));

    // The device answers again: the read that hangs gets its number, all others
    // the one of the file. Opened for reading as well, the pipe doesn't wait
    // for the other side.
    write(file, "5000000");
    int const fd = ::open(pipe.c_str(), O_RDWR | O_NONBLOCK);
    HPX_TEST_NEQ(fd, -1);
    HPX_TEST_EQ(::write(fd, "4000000\n", 8), ssize_t(8));

    // the first one can still be that of the pipe
    query_value(counter);
    HPX_TEST_EQ(query_value(counter), 5000000);
    ::close(fd);
}

// A counter whose read still hangs doesn't keep the program from ending.
void test_still_hanging()
{
    add_device("hwmon5", "gone");
    HPX_TEST_EQ(::mkfifo((top / "hwmon5" / "power1_input").c_str(), 0600), 0);

    pc::performance_counter const counter(counter_name("gone"));
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);
}

void test_error(std::string const& name)
{
    bool caught = false;
    try
    {
        pc::performance_counter const counter(name);
        query(counter);
    }
    catch (hpx::exception const&)
    {
        caught = true;
    }
    HPX_TEST_MSG(caught, name.c_str());
}

int hpx_main()
{
    // the device of the same name as another one, and one without a sensor
    add_device("hwmon0", "current");
    add_device("hwmon1", "average");
    add_device("hwmon2", "silent");
    add_device("hwmon3", "twice");
    add_device("hwmon4", "twice");
    add_device("hwmon6", "without");
    write(top / "hwmon0" / "power1_input", "1");
    write(top / "hwmon1" / "power1_average", "1");
    write(top / "hwmon3" / "power1_input", "1");
    write(top / "hwmon4" / "power1_input", "1");

    test_value("current", top / "hwmon0" / "power1_input");
    test_value("average", top / "hwmon1" / "power1_average");

    test_value("hwmon3", top / "hwmon3" / "power1_input");

    test_error(counter_name("twice"));
    test_error(counter_name("without"));
    test_error(counter_name("unknown"));
    test_error("/sensors{locality#0/total}/power");

    test_no_answer();
    test_still_hanging();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    top = fs::temp_directory_path() /
        ("hpx_power_sensor_" + std::to_string(::getpid()));
    fs::create_directories(top);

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
