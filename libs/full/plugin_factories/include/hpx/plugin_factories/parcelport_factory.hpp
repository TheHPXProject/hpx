//  Copyright (c)      2014 Thomas Heller
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2020 Google
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/preprocessor.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/string_util.hpp>
#include <hpx/plugin_factories/macros.hpp>
#include <hpx/plugin_factories/parcelport_factory_base.hpp>
#include <hpx/plugin_factories/plugin_factory_base.hpp>
#include <hpx/plugin_factories/unique_plugin_name.hpp>

#include <cctype>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::plugins {

    // Returns the name of the module (HPX_PLUGIN_STRING) that registers the
    // given parcelport. It is defined by HPX_REGISTER_PARCELPORT, which
    // expands in the module's own sources: HPX_PLUGIN_STRING used in a
    // template exported from a C++ module would have the value it had when
    // the module was compiled.
    HPX_CXX_EXPORT template <typename Parcelport>
    HPX_ALWAYS_EXPORT char const* get_parcelport_module_name() noexcept;

    ///////////////////////////////////////////////////////////////////////////
    /// The \a parcelport_factory provides a minimal implementation of a
    /// parcelport factory. If no additional functionality is required
    /// this type can be used to implement the full set of minimally required
    /// functions to be exposed by a parcelport factory instance.
    ///
    /// \tparam Parcelport The parcelport type this factory should be
    ///                        responsible for.
    HPX_CXX_EXPORT template <typename Parcelport>
    struct parcelport_factory : parcelport_factory_base
    {
        /// \brief Construct a new factory instance
        ///
        /// \note The contents of both sections has to be cloned in order to
        ///       save the configuration setting for later use.
        parcelport_factory()
        {
            add_parcelport_factory(this);
        }

        explicit parcelport_factory(
            std::vector<plugins::parcelport_factory_base*>& factories)
        {
            factories.push_back(this);
        }

        parcelport_factory(parcelport_factory const&) = delete;
        parcelport_factory(parcelport_factory&&) = delete;
        parcelport_factory& operator=(parcelport_factory const&) = delete;
        parcelport_factory& operator=(parcelport_factory&&) = delete;

        ~parcelport_factory() override
        {
            traits::plugin_config_data<Parcelport>::destroy();
        }

        /// \brief Return the ini-information for all contained components
        ///
        /// \param fillini  [in] The module is expected to fill this vector
        ///                 with the ini-information (one line per vector
        ///                 element) for all components implemented in this
        ///                 module.
        void get_plugin_info(std::vector<std::string>& fillini) override
        {
            std::string name = unique_plugin_name<parcelport_factory>::call();
            fillini.emplace_back(std::string("[hpx.parcel.") + name + "]");
            char const* module_name = get_parcelport_module_name<Parcelport>();
            fillini.emplace_back(std::string("name = ") + module_name);
            fillini.emplace_back(std::string("path = ") +
                util::find_prefixes("/hpx", module_name));
            fillini.emplace_back("enable = $[hpx.parcel.enable]");

            std::string name_uc;
            name_uc.reserve(name.size());
            std::transform(name.begin(), name.end(),
                std::back_inserter(name_uc),
                [](char c) { return std::toupper(c); });

            // basic parcelport configuration ...
            fillini.emplace_back("parcel_pool_size = ${HPX_PARCEL_" + name_uc +
                "_PARCEL_POOL_SIZE:"
                "$[hpx.threadpools.parcel_pool_size]}");
            fillini.emplace_back("max_connections =  ${HPX_PARCEL_" + name_uc +
                "_MAX_CONNECTIONS:"
                "$[hpx.parcel.max_connections]}");
            fillini.emplace_back(
                "max_connections_per_locality = ${HPX_PARCEL_" + name_uc +
                "_MAX_CONNECTIONS_PER_LOCALITY:"
                "$[hpx.parcel.max_connections_per_locality]}");
            fillini.emplace_back("max_message_size =  ${HPX_PARCEL_" + name_uc +
                "_MAX_MESSAGE_SIZE:$[hpx.parcel.max_message_size]}");
            fillini.emplace_back("max_outbound_message_size =  ${HPX_PARCEL_" +
                name_uc + "_MAX_OUTBOUND_MESSAGE_SIZE" +
                ":$[hpx.parcel.max_outbound_message_size]}");
            fillini.emplace_back("array_optimization = ${HPX_PARCEL_" +
                name_uc +
                "_ARRAY_OPTIMIZATION:$[hpx.parcel.array_optimization]}");
            fillini.emplace_back("zero_copy_optimization = ${HPX_PARCEL_" +
                name_uc +
                "_ZERO_COPY_OPTIMIZATION:"
                "$[hpx.parcel.zero_copy_optimization]}");
            fillini.emplace_back(
                "zero_copy_receive_optimization = ${HPX_PARCEL_" + name_uc +
                "_ZERO_COPY_RECEIVE_OPTIMIZATION:"
                "$[hpx.parcel.zero_copy_receive_optimization]}");
            // host chunks through the device conduit (see
            // parcelset::locality_capabilities::conduit_host_chunks)
            fillini.emplace_back("conduit_host_chunks = ${HPX_PARCEL_" +
                name_uc +
                "_CONDUIT_HOST_CHUNKS:$[hpx.parcel.conduit_host_chunks]}");
            fillini.emplace_back(
                "zero_copy_serialization_threshold = ${HPX_PARCEL_" + name_uc +
                "_ZERO_COPY_SERIALIZATION_THRESHOLD:"
                "$[hpx.parcel.zero_copy_serialization_threshold]}");
            fillini.emplace_back("max_background_threads = ${HPX_PARCEL_" +
                name_uc +
                "_MAX_BACKGROUND_THREADS:"
                "$[hpx.parcel.max_background_threads]}");
            fillini.emplace_back("flush_timeout = ${HPX_PARCEL_" + name_uc +
                "_FLUSH_TIMEOUT:"
                "$[hpx.parcel.flush_timeout]}");
            fillini.emplace_back("async_serialization = ${HPX_PARCEL_" +
                name_uc +
                "_ASYNC_SERIALIZATION:"
                "$[hpx.parcel.async_serialization]}");
            fillini.emplace_back("priority = ${HPX_PARCEL_" + name_uc +
                "_PRIORITY:" +
                traits::plugin_config_data<Parcelport>::priority() + "}");

            // get the parcelport specific information ...
            if (char const* more =
                    traits::plugin_config_data<Parcelport>::call();
                more != nullptr)    // -V547
            {
                std::vector<std::string> data;
                hpx::string_util::split(
                    data, more, hpx::string_util::is_any_of("\n"));
                std::copy(
                    data.begin(), data.end(), std::back_inserter(fillini));
            }

            // the settings per destination class, by default the
            // parcelport's (see parcelset::destination_class)
            for (char const* c : {"same_node", "other_nodes"})
            {
                std::string const c_uc = std::string_view(c) == "same_node" ?
                    "SAME_NODE" :
                    "OTHER_NODES";
                fillini.emplace_back(
                    "[hpx.parcel." + name + "." + std::string(c) + "]");
                fillini.emplace_back("conduit_host_chunks = ${HPX_PARCEL_" +
                    name_uc + "_" + c_uc +
                    "_CONDUIT_HOST_CHUNKS:$[hpx.parcel." + name +
                    ".conduit_host_chunks]}");
            }
        }

        void init(
            int* argc, char*** argv, util::command_line_handling& cfg) override
        {
            // initialize the parcelport with the parameters we got passed in at start
            traits::plugin_config_data<Parcelport>::init(argc, argv, cfg);
        }

        void init(hpx::resource::partitioner& rp) override
        {
            // initialize the parcelport with the parameters we got passed in at start
            traits::plugin_config_data<Parcelport>::init(rp);
        }

        /// Create a new instance of a message handler
        ///
        /// return Returns the newly created instance of the message handler
        ///        supported by this factory
        parcelset::parcelport* create(
            hpx::util::runtime_configuration const& cfg,
            threads::policies::callback_notifier const& notifier) override
        {
            return new Parcelport(cfg, notifier);
        }
    };
}    // namespace hpx::plugins

#endif
