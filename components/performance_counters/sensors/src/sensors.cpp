//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <hpx/components/performance_counters/sensors/power_sensor.hpp>

#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>

///////////////////////////////////////////////////////////////////////////////
// Add factory registration functionality, We register the module dynamically
// as no executable links against it.
HPX_REGISTER_COMPONENT_MODULE_DYNAMIC()

///////////////////////////////////////////////////////////////////////////////
namespace hpx::performance_counters::sensors {

    // Returns the file with the power of the given device. Linux has a
    // directory for each device with sensors, in an order that can change with
    // each start of the machine. The file 'name' in it tells which device it
    // is. For devices of the same name the directory's name can be given.
    std::string find_power_file(std::string const& device, error_code& ec)
    {
        namespace fs = std::filesystem;

        std::string const top =
            hpx::get_config_entry("hpx.sensors.path", "/sys/class/hwmon");

        std::string found;
        std::error_code fs_ec;
        for (fs::directory_iterator it(top, fs_ec), end; !fs_ec && it != end;
            it.increment(fs_ec))
        {
            std::string name;
            std::ifstream file(it->path() / "name");
            if (it->path().filename() != device &&
                (!std::getline(file, name) || name != device))
            {
                continue;
            }

            // Drivers have either the current power or an average of it. A
            // device without either isn't the one that is meant.
            for (char const* sensor : {"power1_input", "power1_average"})
            {
                std::error_code exists_ec;
                if (!fs::exists(it->path() / sensor, exists_ec))
                    continue;

                if (!found.empty())
                {
                    HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                        "sensors::find_power_file",
                        "more than one device is named '{}', use the name of "
                        "its directory in {} instead",
                        device, top);
                    return {};
                }
                found = (it->path() / sensor).string();
                break;
            }
        }

        if (found.empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::find_power_file",
                "no device named '{}' that tells its power in {}", device, top);
            return {};
        }
        return found;
    }

    // Returns the power above which a value can't be right, in microwatts, or
    // nothing if there is no such limit. A setting that isn't understood is an
    // error, a limit must not be missing without notice.
    std::optional<std::int64_t> get_power_limit(error_code& ec)
    {
        std::string const watts =
            hpx::get_config_entry("hpx.sensors.max_power", "0");

        std::int64_t limit = 0;
        char const* const end = watts.data() + watts.size();
        auto const [last, error] = std::from_chars(watts.data(), end, limit);
        if (error != std::errc() || last != end || limit < 0 || limit > 1000000)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::get_power_limit",
                "hpx.sensors.max_power has to be a number of watts: '{}'",
                watts);
            return std::nullopt;
        }

        if (&ec != &throws)
            ec = make_success_code();
        if (limit == 0)
            return std::nullopt;
        return limit * 1000000;
    }

    // Creates /sensors{locality#N/total}/power@<device>
    naming::gid_type power_sensor_creator(
        counter_info const& info, error_code& ec)
    {
        counter_path_elements paths;
        get_counter_path_elements(info.fullname_, paths, ec);
        if (ec)
            return naming::invalid_gid;

        if (paths.parentinstance_is_basename_ ||
            paths.instancename_ != "total" || paths.instanceindex_ != -1)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::power_sensor_creator",
                "invalid counter instance name: {}", info.fullname_);
            return naming::invalid_gid;
        }

        if (paths.parameters_.empty())
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "sensors::power_sensor_creator",
                "the name of the device is missing: {}, expected ...@<device>",
                info.fullname_);
            return naming::invalid_gid;
        }

        std::string const path = find_power_file(paths.parameters_, ec);
        if (ec)
            return naming::invalid_gid;

        std::optional<std::int64_t> const limit = get_power_limit(ec);
        if (ec)
            return naming::invalid_gid;

        counter_info complemented_info = info;
        complement_counter_info(complemented_info, info, ec);
        if (ec)
            return naming::invalid_gid;

        try
        {
            using counter_type = components::component<server::power_sensor>;
            naming::gid_type const id =
                components::server::construct<counter_type>(
                    complemented_info, path, limit);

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

    void register_counter_types()
    {
        generic_counter_type_data const counter_types[] = {
            {"/sensors/power", counter_type::raw,
                "returns the power a device of the referenced locality uses, "
                "from the sensors that Linux shows in /sys/class/hwmon; the "
                "parameter is the name of the device",
                HPX_PERFORMANCE_COUNTER_V1, &power_sensor_creator,
                &locality_counter_discoverer, "uW"}};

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
