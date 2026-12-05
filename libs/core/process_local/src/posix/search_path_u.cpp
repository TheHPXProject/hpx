// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/process_local/search_path.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

namespace hpx::process::posix {

    // As execvp(3) and posix_spawnp(3) look for a program: a name with a
    // slash is used as it is; otherwise the entries of the search path in
    // their order, an empty entry being the working directory. Without a
    // search path, the PATH environment variable, and the system's default
    // search path if PATH isn't set (an empty PATH is one empty entry).
    std::vector<std::string> search_path_candidates(
        std::string const& filename, std::string path)
    {
        if (filename.empty())
            return {};
        if (filename.find('/') != std::string::npos)
            return {filename};

        if (path.empty())
        {
            if (char const* const env_path = ::getenv("PATH"))
            {
                path = env_path;
            }
            else
            {
                std::size_t const size = ::confstr(_CS_PATH, nullptr, 0);
                if (size > 1)
                {
                    path.resize(size);
                    ::confstr(_CS_PATH, path.data(), size);
                    path.resize(size - 1);
                }
                else
                {
                    path = "/bin:/usr/bin";
                }
            }
        }

        std::vector<std::string> candidates;
        for (std::size_t begin = 0;;)
        {
            std::size_t const end = path.find(':', begin);
            // the last entry: npos - begin, the rest of the string
            std::string const dir = path.substr(begin, end - begin);
            // in the working directory: ./filename, so that execve(2) takes
            // it from there as well
            candidates.push_back(
                (dir.empty() ? std::string(".") : dir) + "/" + filename);
            if (end == std::string::npos)
                break;
            begin = end + 1;
        }
        return candidates;
    }

    // the first candidate that is an executable regular file (a symbolic
    // link counts as what it points to), not a directory
    std::string search_path(std::string const& filename, std::string path)
    {
        if (filename.find('/') != std::string::npos)
            return filename;    // as it is

        for (std::string const& candidate :
            search_path_candidates(filename, HPX_MOVE(path)))
        {
            struct stat info;
            if (::stat(candidate.c_str(), &info) == 0 &&
                S_ISREG(info.st_mode) && ::access(candidate.c_str(), X_OK) == 0)
            {
                return candidate;
            }
        }
        return {};
    }
}    // namespace hpx::process::posix

#endif
