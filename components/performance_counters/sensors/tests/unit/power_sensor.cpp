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
#include <vector>

#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace pc = hpx::performance_counters;

fs::path top;    // stands in for /sys/class/hwmon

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

void set_limit(std::string const& device, std::string const& watts)
{
    hpx::set_config_entry("hpx.sensors.max_power." + device, watts);
}

std::string counter_name(std::string const& device)
{
    return "/sensors{locality#0/total}/power@" + device;
}

pc::counter_value query(pc::performance_counter const& counter)
{
    return counter.get_counter_value(hpx::launch::sync);
}

// On a busy machine a value can be late, and statistics counters have one only
// after the next interval. Not used where there must be none.
std::int64_t query_value(pc::performance_counter const& counter)
{
    pc::counter_value value = query(counter);
    for (int i = 0; i != 50 && !pc::status_is_valid(value.status_); ++i)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        value = query(counter);
    }
    HPX_TEST(pc::status_is_valid(value.status_));
    return value.value_;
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

    // The device answers again: the read that hangs gets its number, which is
    // too late to count, all others the one of the file. Opened for reading as
    // well, the pipe doesn't wait for the other side.
    write(file, "5000000");
    int const fd = ::open(pipe.c_str(), O_RDWR | O_NONBLOCK);
    HPX_TEST_NEQ(fd, -1);
    HPX_TEST_EQ(::write(fd, "4000000\n", 8), ssize_t(8));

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

// Counters on top of this one leave out values that are invalid, or are invalid
// themselves.
void test_statistics(std::string const& statistic, std::int64_t expected)
{
    fs::path const file = top / "hwmon0" / "power1_input";
    write(file, "none");

    pc::performance_counter const counter(
        "/statistics{" + counter_name("current") + "}/" + statistic);
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);

    write(file, "500");
    HPX_TEST_EQ(query_value(counter), 500);

    // invalid values would count as 0
    write(file, "none");
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    HPX_TEST_EQ(query_value(counter), expected);

    counter.stop(hpx::launch::sync);
}

// The scaling stays the same if the first of two counters with different ones
// becomes valid or invalid: statistics counters fail otherwise.
void test_scaling(std::string const& operation)
{
    fs::path const file = top / "hwmon0" / "power1_input";
    std::string const name = "/arithmetics/" + operation + "@" +
        counter_name("current") + ",/runtime{locality#0/total}/uptime";

    pc::performance_counter const counter(name);
    write(file, "none");
    pc::counter_value const expected = query(counter);
    HPX_TEST(pc::status_is_valid(expected.status_));

    // Whether the sensor's value is in the result: its number is much larger
    // than the uptime in seconds
    auto const has_sensor = [&](pc::counter_value const& value) {
        return value.get_value<double>() >= (operation == "count" ? 2.0 : 1e6);
    };

    for (bool const valid : {true, false, true})
    {
        write(file, valid ? "100000000" : "none");

        // on a busy machine the value can be late, and is left out then
        pc::counter_value value = query(counter);
        for (int i = 0; i != 50 && has_sensor(value) != valid; ++i)
            value = query(counter);

        HPX_TEST_EQ(has_sensor(value), valid);
        HPX_TEST(pc::status_is_valid(value.status_));
        HPX_TEST_EQ(value.scaling_, expected.scaling_);
        HPX_TEST_EQ(value.scale_inverse_, expected.scale_inverse_);
    }

    if (operation == "count")
    {
        HPX_TEST_EQ(expected.scaling_, std::int64_t(1));
        HPX_TEST(!expected.scale_inverse_);
        HPX_TEST_EQ(expected.value_, std::int64_t(1));
    }
    write(file, "none");
}

void test_arithmetics()
{
    fs::path const first = top / "hwmon0" / "power1_input";
    fs::path const second = top / "hwmon1" / "power1_average";
    std::string const names =
        counter_name("current") + "," + counter_name("average");

    pc::performance_counter const add("/arithmetics/add@" + names);
    pc::performance_counter const mean("/arithmetics/mean@" + names);
    pc::performance_counter const count("/arithmetics/count@" + names);

    write(first, "100");
    write(second, "300");
    HPX_TEST_EQ(query_value(add), 400);

    // valid with one of the two values as well, if the other one is late
    std::int64_t value = query_value(mean);
    for (int i = 0; i != 50 && value != 200; ++i)
    {
        value = query_value(mean);
    }
    HPX_TEST_EQ(value, 200);

    // a sum needs all of them, a mean doesn't
    write(first, "none");
    HPX_TEST(query(add).status_ == pc::counter_status::invalid_data);
    HPX_TEST_EQ(query_value(mean), 300);
    HPX_TEST_EQ(query_value(count), 1);

    write(second, "none");
    HPX_TEST(query(mean).status_ == pc::counter_status::invalid_data);

    test_scaling("mean");
    test_scaling("count");

    // a wildcard that matches nothing
    pc::performance_counter const none("/arithmetics/add@/nothing/*");
    HPX_TEST(query(none).status_ == pc::counter_status::invalid_data);
}

// Values up to the limit are valid. On a busy machine one can be late, and then
// its device has no other, so there are several.
void test_within_limit(
    std::string const& directory, std::string const& name, std::int64_t limit)
{
    bool valid = false;
    for (int i = 0; i != 20 && !valid; ++i)
    {
        std::string const device = directory + std::to_string(i);
        add_device(device, name.empty() ? device : name);
        write(top / device / "power1_input", std::to_string(limit));

        pc::performance_counter const counter(counter_name(device));
        pc::counter_value const first = query(counter);
        pc::counter_value const second = query(counter);

        valid = pc::status_is_valid(first.status_) &&
            pc::status_is_valid(second.status_);
        if (valid)
        {
            HPX_TEST_EQ(first.value_, limit);
            HPX_TEST_EQ(second.value_, limit);

            // but not above it
            write(top / device / "power1_input", std::to_string(limit + 1));
            HPX_TEST(
                query(counter).status_ == pc::counter_status::invalid_data);
            write(top / device / "power1_input", "5");
            HPX_TEST(
                query(counter).status_ == pc::counter_status::invalid_data);
        }
    }
    HPX_TEST(valid);
}

// The limit is set for one of the two names of the device only, but holds for
// counters with the other one as well.
void test_limit(std::string const& device, std::string const& text,
    std::string const& limited)
{
    add_device(device, device + "-name");
    fs::path const file = top / device / "power1_input";
    write(file, "1000000000");

    set_limit(limited, "1000");
    pc::performance_counter const counter(counter_name(device + "-name"));
    pc::performance_counter const other(counter_name(device));
    other.get_id();    // waits until it exists
    pc::counter_value const value = query(counter);

    // on a busy machine this could have been late already
    if (pc::status_is_valid(value.status_))
    {
        HPX_TEST_EQ(value.value_, std::int64_t(1000000000));
    }

    if (text.empty())
    {
        // no answer
        fs::remove(file);
        HPX_TEST_EQ(::mkfifo(file.c_str(), 0600), 0);
    }
    else
    {
        write(file, text);
    }
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);

    // neither this counter nor one that names the device by its directory
    write(file, "5");
    HPX_TEST(query(other).status_ == pc::counter_status::invalid_data);
    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);
    }
}

// Nor is there another read if several queries come at the same time, for two
// counters that name the same device in different ways.
void test_limit_concurrent(int number)
{
    std::string const directory = "both" + std::to_string(number);
    add_device(directory, directory + "-name");
    fs::path const file = top / directory / "power1_input";
    write(file, "-1");

    set_limit(directory, "1000");
    pc::performance_counter const counters[] = {
        pc::performance_counter(counter_name(directory)),
        pc::performance_counter(counter_name(directory + "-name"))};
    for (auto const& counter : counters)
    {
        counter.get_id();    // waits until it exists
    }

    // the kernel tells how often the file is opened
    int const fd = ::inotify_init1(IN_NONBLOCK);
    if (fd == -1)
    {
        return;    // other programs may use all that a user can have
    }
    HPX_TEST_NEQ(::inotify_add_watch(fd, file.c_str(), IN_OPEN | IN_CLOSE), -1);

    std::vector<hpx::future<pc::counter_value>> values;
    for (int i = 0; i != 8; ++i)
    {
        values.push_back(counters[i % 2].get_counter_value());
    }
    for (auto& value : values)
    {
        HPX_TEST(value.get().status_ == pc::counter_status::invalid_data);
    }

    int opened = 0;
    alignas(inotify_event) char buffer[4096];
    for (ssize_t size; (size = ::read(fd, buffer, sizeof(buffer))) > 0;)
    {
        for (ssize_t pos = 0; pos < size;)
        {
            auto const* event =
                reinterpret_cast<inotify_event const*>(buffer + pos);
            opened += (event->mask & IN_OPEN) != 0;
            pos += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
        }
    }
    ::close(fd);

    // none yet if the machine is so busy that the only read is late
    HPX_TEST_LTE(opened, 1);
}

void test_wrong_limit()
{
    for (char const* limit : {"1000W", "-1", "", "1e3"})
    {
        set_limit("hwmon4", limit);
        test_error(counter_name("hwmon4"));
    }
    set_limit("hwmon4", "0");

    // not for a device
    hpx::set_config_entry("hpx.sensors.max_power", "1000");
    test_error(counter_name("hwmon4"));
    hpx::set_config_entry("hpx.sensors.max_power", "");
}

// Whether the sensor is still read after an impossible value.
bool goes_on(std::string const& directory, std::string const& name,
    std::string const& device)
{
    add_device(directory, name);
    fs::path const file = top / directory / "power1_input";
    write(file, "4293967296");

    pc::performance_counter const counter(counter_name(device));
    query(counter);

    write(file, "5");
    pc::counter_value value = query(counter);
    for (int i = 0; i != 10 && !pc::status_is_valid(value.status_); ++i)
        value = query(counter);
    return pc::status_is_valid(value.status_);
}

void test_known_limit()
{
    // HPX knows the limit of this device, nothing has to be set
    HPX_TEST(!goes_on("card1", "blackhole", "blackhole"));
    fs::remove_all(top / "card1");
    test_within_limit("card1-", "blackhole", 600000000);

    // another device doesn't get it
    HPX_TEST(goes_on("card2", "other", "card2"));

    // a setting for the directory can't remove or raise it
    set_limit("card3", "0");
    HPX_TEST(!goes_on("card3", "blackhole", "card3"));
    set_limit("card4", "10000");
    HPX_TEST(!goes_on("card4", "blackhole", "card4"));

    // the lower one of two limits counts, and 0 isn't one
    set_limit("name5", "1000");
    set_limit("card5", "0");
    HPX_TEST(!goes_on("card5", "name5", "card5"));
    set_limit("name6", "1000");
    set_limit("card6", "10000");
    HPX_TEST(!goes_on("card6", "name6", "card6"));
    set_limit("name7", "10000");
    set_limit("card7", "1000");
    HPX_TEST(!goes_on("card7", "name7", "card7"));

    // if the name isn't known, neither is the limit
    add_device("card8", "");
    write(top / "card8" / "power1_input", "5");
    test_error(counter_name("card8"));
    fs::remove(top / "card8" / "name");
    test_error(counter_name("card8"));

    // this stays set, so it comes last
    set_limit("blackhole", "0");
    HPX_TEST(goes_on("card9", "blackhole", "card9"));
}

// The counter exists, but has no value.
void test_not_allowed()
{
    if (::geteuid() == 0)
        return;    // root may read everything

    add_device("locked", "locked");
    fs::path const file = top / "locked" / "power1_input";
    write(file, "5");
    fs::permissions(file, fs::perms::none);

    pc::performance_counter const counter(counter_name("locked"));
    HPX_TEST(query(counter).status_ == pc::counter_status::invalid_data);
    fs::permissions(file, fs::perms::owner_read);
    HPX_TEST_EQ(query_value(counter), 5);
}

// Power isn't counted up.
void test_no_reset()
{
    bool caught = false;
    try
    {
        pc::performance_counter const counter(counter_name("current"));
        counter.reset(hpx::launch::sync);
    }
    catch (hpx::exception const&)
    {
        caught = true;
    }
    HPX_TEST(caught);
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
    // only one of them tells its power, whatever the order
    add_device("hwmon7", "mixed");
    add_device("hwmon8", "mixed");
    add_device("hwmon9", "mixed");
    write(top / "hwmon0" / "power1_input", "1");
    write(top / "hwmon1" / "power1_average", "1");
    write(top / "hwmon3" / "power1_input", "1");
    write(top / "hwmon4" / "power1_input", "1");
    write(top / "hwmon8" / "power1_input", "1");

    test_value("current", top / "hwmon0" / "power1_input");
    test_value("average", top / "hwmon1" / "power1_average");

    test_value("hwmon3", top / "hwmon3" / "power1_input");

    test_value("mixed", top / "hwmon8" / "power1_input");

    test_error(counter_name("twice"));
    test_error(counter_name("without"));
    test_error(counter_name("unknown"));
    test_error("/sensors{locality#0/total}/power");

    test_statistics("average@5", 500);
    test_statistics("min@5", 500);
    test_statistics("rolling_average@5,3", 500);
    test_arithmetics();

    for (int i = 0; i != 20; ++i)
        set_limit("within" + std::to_string(i), "1000");
    test_within_limit("within", "", 1000000000);
    test_limit("limit1", "1000000001", "limit1");
    test_limit("limit2", "4293967296",
        "limit2-name");    // all bits set, times 1000000
    test_limit("limit3", "-1", "limit3");
    test_limit("limit4", "none", "limit4-name");
    test_limit("limit5", "", "limit5");
    for (int i = 0; i != 10; ++i)
    {
        test_limit_concurrent(i);
    }
    test_wrong_limit();
    test_known_limit();
    test_not_allowed();
    test_no_reset();

    test_no_answer();
    test_still_hanging();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // stands in for /sys
    fs::path const root = fs::temp_directory_path() /
        ("hpx_power_sensor_" + std::to_string(::getpid()));
    top = root / "class" / "hwmon";
    fs::create_directories(top);

    hpx::init_params params;
    // != as HPX doesn't know the entry before it loads the component
    params.cfg = {"hpx.sensors.path!=" + root.string()};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);

    fs::remove_all(root);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
