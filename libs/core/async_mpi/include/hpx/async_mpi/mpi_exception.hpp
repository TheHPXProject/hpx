//  Copyright (c) 2020 John Biddiscombe
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/mpi_base.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <string>
#endif

namespace hpx::mpi::experimental {

    namespace detail {

        // extract MPI error message
        HPX_CXX_CORE_EXPORT inline std::string error_message(int code)
        {
            int N = 1023;
            std::unique_ptr<char[]> err_buff =
                std::make_unique<char[]>(std::size_t(N) + 1);
            err_buff[0] = '\0';

            MPI_Error_string(code, err_buff.get(), &N);

            return err_buff.get();
        }
    }    // namespace detail

    // -------------------------------------------------------------------------
    // exception type for failed launch of MPI functions
    HPX_CXX_CORE_EXPORT struct HPX_ALWAYS_EXPORT mpi_exception : hpx::exception
    {
        explicit mpi_exception(int err_code, std::string const& msg = "")
          : hpx::exception(hpx::error::bad_function_call,
                msg + std::string("MPI returned with error: ") +
                    detail::error_message(err_code))
          , err_code_(err_code)
        {    //-V1067
        }

        int get_mpi_errorcode()
        {
            return err_code_;
        }

    protected:
        int err_code_;
    };
}    // namespace hpx::mpi::experimental
