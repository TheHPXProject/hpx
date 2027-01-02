# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# launching and controlling child processes (the platform's implementation is
# included by the headers in hpx/process)
set(process_local_headers
    hpx/process_local/child.hpp
    hpx/process_local/create_pipe.hpp
    hpx/process_local/detail/remote_command.hpp
    hpx/process_local/execute.hpp
    hpx/process_local/executor.hpp
    hpx/process_local/initializers.hpp
    hpx/process_local/mitigate.hpp
    hpx/process_local/pipe.hpp
    hpx/process_local/process_group.hpp
    hpx/process_local/process_handle.hpp
    hpx/process_local/read_pipe.hpp
    hpx/process_local/remote_launcher.hpp
    hpx/process_local/search_path.hpp
    hpx/process_local/shell_path.hpp
    hpx/process_local/terminate.hpp
    hpx/process_local/time_limit.hpp
    hpx/process_local/wait_for_exit.hpp
)

if(WIN32)
  set(process_local_headers
      ${process_local_headers}
      hpx/process_local/windows/child.hpp
      hpx/process_local/windows/create_pipe.hpp
      hpx/process_local/windows/execute.hpp
      hpx/process_local/windows/executor.hpp
      hpx/process_local/windows/initializers.hpp
      hpx/process_local/windows/initializers/bind_stderr.hpp
      hpx/process_local/windows/initializers/bind_stdin.hpp
      hpx/process_local/windows/initializers/bind_stdout.hpp
      hpx/process_local/windows/initializers/close_stderr.hpp
      hpx/process_local/windows/initializers/close_stdin.hpp
      hpx/process_local/windows/initializers/close_stdout.hpp
      hpx/process_local/windows/initializers/hide_console.hpp
      hpx/process_local/windows/initializers/inherit_env.hpp
      hpx/process_local/windows/initializers/initializer_base.hpp
      hpx/process_local/windows/initializers/on_CreateProcess_error.hpp
      hpx/process_local/windows/initializers/on_CreateProcess_setup.hpp
      hpx/process_local/windows/initializers/on_CreateProcess_success.hpp
      hpx/process_local/windows/initializers/on_host.hpp
      hpx/process_local/windows/initializers/run_exe.hpp
      hpx/process_local/windows/initializers/run_exe_from_path.hpp
      hpx/process_local/windows/initializers/set_args.hpp
      hpx/process_local/windows/initializers/set_cmd_line.hpp
      hpx/process_local/windows/initializers/set_env.hpp
      hpx/process_local/windows/initializers/show_window.hpp
      hpx/process_local/windows/initializers/start_in_dir.hpp
      hpx/process_local/windows/initializers/throw_on_error.hpp
      hpx/process_local/windows/pipe.hpp
      hpx/process_local/windows/process_group.hpp
      hpx/process_local/windows/process_handle.hpp
      hpx/process_local/windows/search_path.hpp
      hpx/process_local/windows/shell_path.hpp
      hpx/process_local/windows/terminate.hpp
      hpx/process_local/windows/wait_for_exit.hpp
  )
  set(process_local_sources
      windows/create_pipe_w.cpp windows/process_group_w.cpp
      windows/read_pipe_w.cpp windows/search_path_w.cpp
      windows/shell_path_w.cpp
  )
else()
  set(process_local_headers
      ${process_local_headers}
      hpx/process_local/posix/child.hpp
      hpx/process_local/posix/create_pipe.hpp
      hpx/process_local/posix/execute.hpp
      hpx/process_local/posix/executor.hpp
      hpx/process_local/posix/initializers.hpp
      hpx/process_local/posix/initializers/bind_fd.hpp
      hpx/process_local/posix/initializers/bind_stderr.hpp
      hpx/process_local/posix/initializers/bind_stdin.hpp
      hpx/process_local/posix/initializers/bind_stdout.hpp
      hpx/process_local/posix/initializers/close_fd.hpp
      hpx/process_local/posix/initializers/close_fds.hpp
      hpx/process_local/posix/initializers/close_fds_if.hpp
      hpx/process_local/posix/initializers/close_stderr.hpp
      hpx/process_local/posix/initializers/close_stdin.hpp
      hpx/process_local/posix/initializers/close_stdout.hpp
      hpx/process_local/posix/initializers/hide_console.hpp
      hpx/process_local/posix/initializers/inherit_env.hpp
      hpx/process_local/posix/initializers/initializer_base.hpp
      hpx/process_local/posix/initializers/notify_io_service.hpp
      hpx/process_local/posix/initializers/on_exec_error.hpp
      hpx/process_local/posix/initializers/on_exec_setup.hpp
      hpx/process_local/posix/initializers/on_fork_error.hpp
      hpx/process_local/posix/initializers/on_fork_setup.hpp
      hpx/process_local/posix/initializers/on_fork_success.hpp
      hpx/process_local/posix/initializers/on_host.hpp
      hpx/process_local/posix/initializers/run_exe.hpp
      hpx/process_local/posix/initializers/run_exe_from_path.hpp
      hpx/process_local/posix/initializers/set_args.hpp
      hpx/process_local/posix/initializers/set_cmd_line.hpp
      hpx/process_local/posix/initializers/set_env.hpp
      hpx/process_local/posix/initializers/start_in_dir.hpp
      hpx/process_local/posix/initializers/throw_on_error.hpp
      hpx/process_local/posix/pipe.hpp
      hpx/process_local/posix/process_group.hpp
      hpx/process_local/posix/process_handle.hpp
      hpx/process_local/posix/search_path.hpp
      hpx/process_local/posix/shell_path.hpp
      hpx/process_local/posix/terminate.hpp
      hpx/process_local/posix/wait_for_exit.hpp
  )
  set(process_local_sources
      posix/child_u.cpp posix/create_pipe_u.cpp posix/process_group_u.cpp
      posix/read_pipe_u.cpp posix/search_path_u.cpp posix/shell_path_u.cpp
  )
endif()

set(process_local_sources ${process_local_sources} remote_launcher.cpp
                          time_limit.cpp
)

include(HPX_AddModule)
add_hpx_module(
  core process_local
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  EXCLUDE_FROM_GLOBAL_HEADER
    "hpx/process_local/detail/remote_command.hpp"
    "hpx/process_local/windows/child.hpp"
    "hpx/process_local/windows/create_pipe.hpp"
    "hpx/process_local/windows/execute.hpp"
    "hpx/process_local/windows/executor.hpp"
    "hpx/process_local/windows/initializers.hpp"
    "hpx/process_local/windows/initializers/bind_stderr.hpp"
    "hpx/process_local/windows/initializers/bind_stdin.hpp"
    "hpx/process_local/windows/initializers/bind_stdout.hpp"
    "hpx/process_local/windows/initializers/close_stderr.hpp"
    "hpx/process_local/windows/initializers/close_stdin.hpp"
    "hpx/process_local/windows/initializers/close_stdout.hpp"
    "hpx/process_local/windows/initializers/hide_console.hpp"
    "hpx/process_local/windows/initializers/inherit_env.hpp"
    "hpx/process_local/windows/initializers/initializer_base.hpp"
    "hpx/process_local/windows/initializers/on_CreateProcess_error.hpp"
    "hpx/process_local/windows/initializers/on_CreateProcess_setup.hpp"
    "hpx/process_local/windows/initializers/on_CreateProcess_success.hpp"
    "hpx/process_local/windows/initializers/on_host.hpp"
    "hpx/process_local/windows/initializers/run_exe.hpp"
    "hpx/process_local/windows/initializers/run_exe_from_path.hpp"
    "hpx/process_local/windows/initializers/set_args.hpp"
    "hpx/process_local/windows/initializers/set_cmd_line.hpp"
    "hpx/process_local/windows/initializers/set_env.hpp"
    "hpx/process_local/windows/initializers/show_window.hpp"
    "hpx/process_local/windows/initializers/start_in_dir.hpp"
    "hpx/process_local/windows/initializers/throw_on_error.hpp"
    "hpx/process_local/windows/pipe.hpp"
    "hpx/process_local/windows/process_group.hpp"
    "hpx/process_local/windows/process_handle.hpp"
    "hpx/process_local/windows/search_path.hpp"
    "hpx/process_local/windows/shell_path.hpp"
    "hpx/process_local/windows/terminate.hpp"
    "hpx/process_local/windows/wait_for_exit.hpp"
    "hpx/process_local/posix/child.hpp"
    "hpx/process_local/posix/create_pipe.hpp"
    "hpx/process_local/posix/execute.hpp"
    "hpx/process_local/posix/executor.hpp"
    "hpx/process_local/posix/initializers.hpp"
    "hpx/process_local/posix/initializers/bind_fd.hpp"
    "hpx/process_local/posix/initializers/bind_stderr.hpp"
    "hpx/process_local/posix/initializers/bind_stdin.hpp"
    "hpx/process_local/posix/initializers/bind_stdout.hpp"
    "hpx/process_local/posix/initializers/close_fd.hpp"
    "hpx/process_local/posix/initializers/close_fds.hpp"
    "hpx/process_local/posix/initializers/close_fds_if.hpp"
    "hpx/process_local/posix/initializers/close_stderr.hpp"
    "hpx/process_local/posix/initializers/close_stdin.hpp"
    "hpx/process_local/posix/initializers/close_stdout.hpp"
    "hpx/process_local/posix/initializers/hide_console.hpp"
    "hpx/process_local/posix/initializers/inherit_env.hpp"
    "hpx/process_local/posix/initializers/initializer_base.hpp"
    "hpx/process_local/posix/initializers/notify_io_service.hpp"
    "hpx/process_local/posix/initializers/on_exec_error.hpp"
    "hpx/process_local/posix/initializers/on_exec_setup.hpp"
    "hpx/process_local/posix/initializers/on_fork_error.hpp"
    "hpx/process_local/posix/initializers/on_fork_setup.hpp"
    "hpx/process_local/posix/initializers/on_fork_success.hpp"
    "hpx/process_local/posix/initializers/on_host.hpp"
    "hpx/process_local/posix/initializers/run_exe.hpp"
    "hpx/process_local/posix/initializers/run_exe_from_path.hpp"
    "hpx/process_local/posix/initializers/set_args.hpp"
    "hpx/process_local/posix/initializers/set_cmd_line.hpp"
    "hpx/process_local/posix/initializers/set_env.hpp"
    "hpx/process_local/posix/initializers/start_in_dir.hpp"
    "hpx/process_local/posix/initializers/throw_on_error.hpp"
    "hpx/process_local/posix/pipe.hpp"
    "hpx/process_local/posix/process_group.hpp"
    "hpx/process_local/posix/process_handle.hpp"
    "hpx/process_local/posix/search_path.hpp"
    "hpx/process_local/posix/shell_path.hpp"
    "hpx/process_local/posix/terminate.hpp"
    "hpx/process_local/posix/wait_for_exit.hpp"
  SOURCES ${process_local_sources}
  HEADERS ${process_local_headers}
  MODULE_DEPENDENCIES
    hpx_config
    hpx_debugging
    hpx_errors
    hpx_filesystem
    hpx_iostream
    hpx_program_options
    hpx_serialization
    hpx_string_util
  CMAKE_SUBDIRS tests
)
