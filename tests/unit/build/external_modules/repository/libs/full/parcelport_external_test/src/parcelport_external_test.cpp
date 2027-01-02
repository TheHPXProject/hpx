//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcelport that can't send anything: it only shows that HPX finds and
// creates a parcelport from outside of its source tree.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_EXTERNAL_TEST)
#include <hpx/assert.hpp>
#include <hpx/modules/command_line_handling.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parcelport_external_test/parcelport.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <iostream>
#include <string>
#include <vector>
#endif

namespace hpx::parcelset::policies::external_test {

    static std::atomic<int> created(0);

    int created_parcelports() noexcept
    {
        return created;
    }

    class locality
    {
    public:
        static constexpr char const* type() noexcept
        {
            return "external_test";
        }

        explicit constexpr operator bool() const noexcept
        {
            return true;
        }

        void save(serialization::output_archive&) const {}
        void load(serialization::input_archive&) {}

    private:
        friend bool operator==(locality const&, locality const&) noexcept
        {
            return true;
        }
        friend bool operator<(locality const&, locality const&) noexcept
        {
            return false;
        }
        friend std::ostream& operator<<(std::ostream& os, locality const&)
        {
            return os << "external_test";
        }
    };

    class parcelport final : public parcelset::parcelport
    {
    public:
        parcelport(util::runtime_configuration const& ini,
            threads::policies::callback_notifier const&)
          : parcelset::parcelport(
                ini, parcelset::locality(locality()), "external_test", 0)
        {
            ++created;
        }

        bool can_bootstrap() const override
        {
            return false;
        }
        bool run(bool) override
        {
            return true;
        }
        void flush_parcels() override {}
        void stop(bool) override {}
        bool can_connect(parcelset::locality const&, bool) override
        {
            return false;
        }

        // These don't throw (see parcelset::parcelport::put_parcel): the
        // handlers get the error.
        void put_parcel(parcelset::locality const&, parcel p,
            write_handler_type f) noexcept override
        {
            cannot_send(p, f);
        }
        void put_parcels(parcelset::locality const&, std::vector<parcel> ps,
            std::vector<write_handler_type> fs) noexcept override
        {
            for (std::size_t i = 0; i != ps.size(); ++i)
            {
                cannot_send(ps[i], fs[i]);
            }
        }
        void send_early_parcel(parcelset::locality const&, parcel) override
        {
            cannot_send();
        }

        void remove_from_connection_cache(
            parcelset::locality const&, bool) override
        {
        }
        util::io_service_pool* get_thread_pool(char const*) override
        {
            return nullptr;
        }
        bool do_background_work(
            std::size_t, parcelport_background_mode) override
        {
            return false;
        }
        std::int64_t get_connection_cache_statistics(
            connection_cache_statistics_type, bool) override
        {
            return 0;
        }

        std::string get_locality_name() const override
        {
            return "external_test";
        }
        parcelset::locality create_locality() const override
        {
            return parcelset::locality(locality());
        }
        parcelset::locality agas_locality(
            util::runtime_configuration const&) const override
        {
            return parcelset::locality(locality());
        }

    private:
        static void cannot_send(
            parcel const& p, write_handler_type const& f) noexcept
        {
            if (!f)
            {
                return;
            }

            // nothing can be done about a handler that throws
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    f(hpx::make_system_error_code(hpx::error::network_error),
                        p);
                },
                [](std::exception_ptr const&) {});
        }

        [[noreturn]] static void cannot_send()
        {
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "external_test::parcelport", "this parcelport can't send");
        }
    };
}    // namespace hpx::parcelset::policies::external_test

template <>
struct hpx::traits::plugin_config_data<
    hpx::parcelset::policies::external_test::parcelport>
{
    // each parcelport needs a priority of its own
    static constexpr char const* priority() noexcept
    {
        return "2";
    }

    static constexpr void init(
        int*, char***, util::command_line_handling&) noexcept
    {
    }
    static constexpr void init(hpx::resource::partitioner&) noexcept {}
    static constexpr void destroy() noexcept {}

    static constexpr char const* call() noexcept
    {
        return "";
    }
};

HPX_REGISTER_PARCELPORT(
    hpx::parcelset::policies::external_test::parcelport, external_test)

#endif
