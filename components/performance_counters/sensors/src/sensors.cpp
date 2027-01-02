//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/performance_counters/sensors/energy_reader.hpp>
#include <hpx/components/performance_counters/sensors/sensor.hpp>
#include <hpx/components/performance_counters/sensors/sensor_reader.hpp>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <unistd.h>

///////////////////////////////////////////////////////////////////////////////
// Add factory registration functionality, We register the module dynamically
// as no executable links against it.
HPX_REGISTER_COMPONENT_MODULE_DYNAMIC()

///////////////////////////////////////////////////////////////////////////////
namespace hpx::performance_counters::sensors {

    // Returns a path in the directory where Linux shows its devices. Another
    // one can be given, for tests or if it is mounted elsewhere.
    std::string get_path(std::string const& relative)
    {
        return hpx::get_config_entry("hpx.sensors.path", "/sys") + relative;
    }

    // The sensor for the power of a device.
    struct power_sensor
    {
        std::string file;
        std::string device;       // the name of the device
        std::string directory;    // the name of its directory
    };

    // Finds the sensor of the given device. Linux has a directory for each
    // device with sensors, in an order that can change with each start of the
    // machine. The file 'name' in it tells which device it is. For devices of
    // the same name the directory's name can be given.
    power_sensor find_power_sensor(std::string const& device, error_code& ec)
    {
        namespace fs = std::filesystem;

        std::string const top = get_path("/class/hwmon");

        power_sensor found;
        std::error_code fs_ec;
        for (fs::directory_iterator it(top, fs_ec), end; !fs_ec && it != end;
            it.increment(fs_ec))
        {
            std::string const directory = it->path().filename().string();
            std::string name;
            std::ifstream file(it->path() / "name");
            std::getline(file, name);
            if (directory != device && (name.empty() || name != device))
                continue;

            // Drivers have either the current power or an average of it. A
            // device without either isn't the one that is meant.
            for (char const* sensor : {"power1_input", "power1_average"})
            {
                std::error_code exists_ec;
                if (!fs::exists(it->path() / sensor, exists_ec))
                    continue;

                if (!found.file.empty())
                {
                    HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                        "sensors::find_power_sensor",
                        "more than one device is named '{}', use the name of "
                        "its directory in {} instead",
                        device, top);
                    return {};
                }
                found = {(it->path() / sensor).string(), name, directory};
                break;
            }
        }

        if (found.file.empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::find_power_sensor",
                "missing: no device named '{}' that tells its power in {}",
                device, top);
            return {};
        }

        // The device may have a limit that nobody would notice is missing.
        if (found.device.empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::find_power_sensor",
                "not readable: the name of the device '{}' in {}, so its limit "
                "isn't known",
                device, top);
            return {};
        }

        // This doesn't read the sensor. The counter exists nevertheless, but
        // has no valid value.
        if (::access(found.file.c_str(), R_OK) != 0)
        {
            int const error = errno;
            LPCS_(warning).format(
                "/sensors/power@{} has no valid values: {} is not readable: {}",
                device, found.file, std::generic_category().message(error));
        }

        if (&ec != &throws)
            ec = make_success_code();
        return found;
    }

    // Returns the number of watts set for a device or a directory, 0 if there
    // is no limit. A setting that isn't understood is an error, a limit must
    // not be missing without notice.
    std::int64_t get_power_setting(
        std::string const& name, std::string const& default_, error_code& ec)
    {
        std::string const key = "hpx.sensors.max_power." + name;
        std::string const watts = hpx::get_config_entry(key, default_);

        std::int64_t limit = 0;
        char const* const end = watts.data() + watts.size();
        auto const [last, error] = std::from_chars(watts.data(), end, limit);
        if (error != std::errc() || last != end || limit < 0 || limit > 1000000)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::get_power_setting",
                "{} has to be a number of watts: '{}'", key, watts);
            return 0;
        }

        if (&ec != &throws)
            ec = make_success_code();
        return limit;
    }

    // Returns the power above which a value of the device can't be right, in
    // microwatts, or nothing if there is no such limit.
    //
    // It protects a device whichever name the counter uses, so both the name of
    // the device and that of its directory are looked up, and the lower limit
    // counts.
    std::optional<std::int64_t> get_power_limit(
        power_sensor const& sensor, error_code& ec)
    {
        if (!hpx::get_config_entry("hpx.sensors.max_power", "").empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::get_power_limit",
                "hpx.sensors.max_power is set, but the limit belongs to a "
                "device: use hpx.sensors.max_power.{}",
                sensor.device);
            return std::nullopt;
        }

        // Reading the sensor of this device after it has failed is known to be
        // harmful, so nobody has to set its limit. Only a setting for its name
        // replaces it: the directory can belong to another device after the
        // next start of the machine.
        std::int64_t const of_device = get_power_setting(
            sensor.device, sensor.device == "blackhole" ? "600" : "0", ec);
        if (ec)
            return std::nullopt;

        std::int64_t const of_directory =
            get_power_setting(sensor.directory, "0", ec);
        if (ec)
            return std::nullopt;

        std::int64_t const limit = of_device == 0 || of_directory == 0 ?
            (std::max) (of_device, of_directory) :
            (std::min) (of_device, of_directory);
        if (limit == 0)
            return std::nullopt;
        return limit * 1000000;
    }

    // Returns what is given after the @ in the name of a counter for the whole
    // locality.
    std::string get_parameter(counter_info const& info, error_code& ec)
    {
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
            return {};

        if (paths.parentinstance_is_basename_ ||
            paths.instancename_ != "total" || paths.instanceindex_ != -1)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::get_parameter", "invalid counter instance name: {}",
                info.fullname_);
            return {};
        }
        return paths.parameters_;
    }

    // Creates a counter with the given source, ts are its arguments.
    template <typename Source, typename... Ts>
    naming::gid_type create_counter(
        counter_info const& info, error_code& ec, Ts const&... ts)
    {
        counter_info complemented_info = info;
        complement_counter_info(complemented_info, info, ec);
        if (ec)
            return naming::invalid_gid;

        try
        {
            using counter_type = components::component<server::sensor>;
            naming::gid_type const id =
                components::server::construct<counter_type>(
                    complemented_info, std::in_place_type<Source>, ts...);

            if (&ec != &throws)
                ec = make_success_code();
            return id;
        }
        catch (hpx::exception const& e)
        {
            if (&ec == &throws)
                throw;
            ec = make_error_code(e.get_error(), e.what());
            return naming::invalid_gid;
        }
        catch (std::exception const& e)
        {
            // for instance, if there can't be another thread
            if (&ec == &throws)
                throw;
            ec = make_error_code(hpx::error::kernel_error, e.what());
            return naming::invalid_gid;
        }
    }

    // Creates /sensors{locality#N/total}/power@<device>
    naming::gid_type power_sensor_creator(
        counter_info const& info, error_code& ec)
    {
        std::string const device = get_parameter(info, ec);
        if (ec)
            return naming::invalid_gid;

        if (device.empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::power_sensor_creator",
                "the name of the device is missing: {}, expected ...@<device>",
                info.fullname_);
            return naming::invalid_gid;
        }

        power_sensor const sensor = find_power_sensor(device, ec);
        if (ec)
            return naming::invalid_gid;

        std::optional<std::int64_t> const limit = get_power_limit(sensor, ec);
        if (ec)
            return naming::invalid_gid;

        return create_counter<sensor_reader>(info, ec, sensor.file, limit);
    }

    // Creates /sensors{locality#N/total}/energy@<part>
    naming::gid_type energy_sensor_creator(
        counter_info const& info, error_code& ec)
    {
        std::string part = get_parameter(info, ec);
        if (ec)
            return naming::invalid_gid;

        if (part.empty())
            part = "pkg";

        // The parts Linux knows. Not all processors have all of them, that
        // isn't an error, but a misspelt name is.
        constexpr std::string_view parts[] = {
            "pkg", "ram", "cores", "gpu", "psys"};
        if (std::find(std::begin(parts), std::end(parts), part) ==
            std::end(parts))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::energy_sensor_creator",
                "unknown part of a processor: '{}', expected pkg, ram, cores, "
                "gpu or psys",
                part);
            return naming::invalid_gid;
        }

        return create_counter<energy_reader>(
            info, ec, get_path("/bus/event_source/devices/power"), part);
    }

    void register_counter_types()
    {
        generic_counter_type_data const counter_types[] = {
            {"/sensors/power", counter_type::raw,
                "returns the power a device of the referenced locality uses, "
                "from the sensors that Linux shows in /sys/class/hwmon; the "
                "parameter is the name of the device",
                HPX_PERFORMANCE_COUNTER_V1, &power_sensor_creator,
                &locality_counter_discoverer, "uW"},
            {"/sensors/energy", counter_type::monotonically_increasing,
                "returns the energy the processors of the machine the "
                "referenced locality runs on have used since the counter was "
                "created or reset; the parameter is the part of the "
                "processors: pkg (all of it, the default), ram, cores, gpu, or "
                "psys",
                HPX_PERFORMANCE_COUNTER_V1, &energy_sensor_creator,
                &locality_counter_discoverer, "uJ"}};

        install_counter_types(counter_types, std::size(counter_types));
    }

    bool get_startup(
        hpx::startup_function_type& startup_func, bool& pre_startup)
    {
        startup_func = register_counter_types;
        pre_startup = true;    // run it as a pre-startup function
        return true;
    }
}    // namespace hpx::performance_counters::sensors

///////////////////////////////////////////////////////////////////////////////
// Register a startup function which will be called as a HPX-thread during
// runtime startup. We use this function to register our performance counter
// type.
//
// Note that this macro can be used not more than once in one module.
HPX_REGISTER_STARTUP_MODULE_DYNAMIC(
    hpx::performance_counters::sensors::get_startup)
