//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file checkpoint_file.hpp
/// \page hpx::util::save_checkpoint_to_file,
///       hpx::util::restore_checkpoint_from_file
/// \headerfile hpx/checkpoint.hpp
///
/// Writes the checkpoint of a client's component to a file on the locality
/// where the component lives, and restores a component from such a file on
/// a given locality. The checkpoint's bytes don't travel between the
/// localities.

#pragma once

#include <hpx/config.hpp>
#include <hpx/checkpoint/checkpoint.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <fstream>
#include <ios>
#include <string>
#include <utility>
#endif

namespace hpx::util {

    namespace detail {

        // Runs on the locality where the client's component lives: the
        // checkpoint is taken and written there. A path that isn't absolute
        // is taken relative to the working directory of that locality.
        HPX_CXX_EXPORT template <typename Client>
        void save_checkpoint_to_file_here(
            Client const& c, std::string const& path)
        {
            checkpoint const cp = save_checkpoint(hpx::launch::sync, c);

            std::ofstream out(path, std::ios::binary);
            out << cp;
            out.close();

            // close() flushes, a write error shows up only then
            if (!out)
            {
                HPX_THROW_EXCEPTION(hpx::error::filesystem_error,
                    "hpx::util::save_checkpoint_to_file",
                    "can't write the checkpoint to {}", path);
            }
        }

        // Not registered explicitly, like get_component_state_action: both
        // sides instantiate it for the same client type
        HPX_CXX_EXPORT template <typename Client>
        struct save_checkpoint_to_file_action
          : hpx::actions::action<void (*)(Client const&, std::string const&),
                &save_checkpoint_to_file_here<Client>,
                save_checkpoint_to_file_action<Client>>
        {
        };

        // Runs on the locality where the component is to be restored, which
        // reads the file: restore_checkpoint creates the component on the
        // locality it is called on
        HPX_CXX_EXPORT template <typename Client>
        Client restore_checkpoint_from_file_here(std::string const& path)
        {
            std::ifstream in(path, std::ios::binary);

            checkpoint cp;
            in >> cp;

            // also covers a file that doesn't exist (the stream isn't open)
            if (!in)
            {
                HPX_THROW_EXCEPTION(hpx::error::filesystem_error,
                    "hpx::util::restore_checkpoint_from_file",
                    "can't read a checkpoint from {}", path);
            }

            Client c;
            restore_checkpoint(cp, c);
            return c;
        }

        HPX_CXX_EXPORT template <typename Client>
        struct restore_checkpoint_from_file_action
          : hpx::actions::action<Client (*)(std::string const&),
                &restore_checkpoint_from_file_here<Client>,
                restore_checkpoint_from_file_action<Client>>
        {
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Writes the checkpoint of the client's component to a file on the
    /// locality where the component lives, as save_checkpoint(c) would
    /// return it (see save_component_state). The file is written with
    /// operator<< of checkpoint, which operator>> reads.
    ///
    /// \param c       The client of the component to save.
    ///
    /// \param path    The file to write, on the component's locality. A path
    ///                that isn't absolute is relative to the working
    ///                directory of that locality.
    ///
    /// \returns A future that becomes ready once the file is written. It
    ///          holds a filesystem_error if the file can't be written, or
    ///          the error of saving the component.
    HPX_CXX_EXPORT template <typename Client>
        requires(hpx::traits::is_client_v<Client>)
    hpx::future<void> save_checkpoint_to_file(Client const& c, std::string path)
    {
        using action_type = detail::save_checkpoint_to_file_action<Client>;
        return hpx::detail::async_colocated_impl<action_type, false>(
            c.get_id(), c, HPX_MOVE(path));
    }

    ///////////////////////////////////////////////////////////////////////////
    /// Restores a component from a file written by save_checkpoint_to_file
    /// (or by operator<< of a checkpoint holding just a client): the file is
    /// read on the given locality and the component is created there.
    ///
    /// \param where   The locality that reads the file and on which the
    ///                component is created.
    ///
    /// \param path    The file to read, on that locality. A path that isn't
    ///                absolute is relative to the working directory of that
    ///                locality.
    ///
    /// \returns A future of a client of the restored component. It holds a
    ///          filesystem_error if the file can't be read, or the error of
    ///          restoring the component.
    HPX_CXX_EXPORT template <typename Client>
        requires(hpx::traits::is_client_v<Client>)
    hpx::future<Client> restore_checkpoint_from_file(
        hpx::id_type const& where, std::string path)
    {
        using action_type = detail::restore_checkpoint_from_file_action<Client>;
        return hpx::async(action_type(), where, HPX_MOVE(path));
    }
}    // namespace hpx::util
