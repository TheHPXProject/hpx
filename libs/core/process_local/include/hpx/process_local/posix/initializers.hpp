// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/process_local/posix/initializers/bind_fd.hpp>
#include <hpx/process_local/posix/initializers/bind_stderr.hpp>
#include <hpx/process_local/posix/initializers/bind_stdin.hpp>
#include <hpx/process_local/posix/initializers/bind_stdout.hpp>
#include <hpx/process_local/posix/initializers/close_fd.hpp>
#include <hpx/process_local/posix/initializers/close_fds.hpp>
#include <hpx/process_local/posix/initializers/close_fds_if.hpp>
#include <hpx/process_local/posix/initializers/close_stderr.hpp>
#include <hpx/process_local/posix/initializers/close_stdin.hpp>
#include <hpx/process_local/posix/initializers/close_stdout.hpp>
#include <hpx/process_local/posix/initializers/hide_console.hpp>
#include <hpx/process_local/posix/initializers/inherit_env.hpp>
#include <hpx/process_local/posix/initializers/notify_io_service.hpp>
#include <hpx/process_local/posix/initializers/on_exec_error.hpp>
#include <hpx/process_local/posix/initializers/on_exec_setup.hpp>
#include <hpx/process_local/posix/initializers/on_fork_error.hpp>
#include <hpx/process_local/posix/initializers/on_fork_setup.hpp>
#include <hpx/process_local/posix/initializers/on_fork_success.hpp>
#include <hpx/process_local/posix/initializers/on_host.hpp>
#include <hpx/process_local/posix/initializers/run_exe.hpp>
#include <hpx/process_local/posix/initializers/run_exe_from_path.hpp>
#include <hpx/process_local/posix/initializers/set_args.hpp>
#include <hpx/process_local/posix/initializers/set_cmd_line.hpp>
#include <hpx/process_local/posix/initializers/set_env.hpp>
#include <hpx/process_local/posix/initializers/start_in_dir.hpp>
#include <hpx/process_local/posix/initializers/throw_on_error.hpp>
