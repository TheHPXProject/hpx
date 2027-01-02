//  Copyright (c) 2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/command_line_handling_local/config/defines.hpp>

#include <hpx/config.hpp>

#if defined(HPX_COMMAND_LINE_HANDLING_HAVE_JSON_CONFIGURATION_FILES)

#include <hpx/command_line_handling_local/parse_command_line_local.hpp>
#include <hpx/modules/program_options.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::local::detail {

    // Reads the options from a JSON file. The given descriptions tell how an
    // option that is true or false in the file has to be spelled.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    read_json_config_file_options(std::string const& filename,
        hpx::program_options::options_description const& desc,
        util::commandline_error_mode error_mode);

}    // namespace hpx::local::detail

#endif
