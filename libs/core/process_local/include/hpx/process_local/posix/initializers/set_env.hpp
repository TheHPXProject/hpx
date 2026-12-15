// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/serialization.hpp>
#include <hpx/process_local/posix/initializers/initializer_base.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::process::posix::initializers {

    HPX_CXX_CORE_EXPORT template <class Range>
    class set_env_ : public initializer_base
    {
    public:
        set_env_()
        {
            env_.resize(1);
            env_[0] = nullptr;
        }

        explicit set_env_(Range const& envs)
        {
            string_env_.resize(envs.size());
            env_.resize(envs.size() + 1);
            for (std::size_t i = 0; i != envs.size(); ++i)
            {
                string_env_[i] = envs[i];
                env_[i] = const_cast<char*>(string_env_[i].c_str());
            }
            env_[envs.size()] = nullptr;
        }

        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor& e) const
        {
            e.env = const_cast<char**>(env_.data());
        }

    private:
        friend class hpx::serialization::access;

        template <typename Archive>
        void save(Archive& ar, unsigned const) const
        {
            ar & string_env_;
        }

        template <typename Archive>
        void load(Archive& ar, unsigned const)
        {
            ar & string_env_;

            env_.resize(string_env_.size() + 1);
            for (std::size_t i = 0; i != string_env_.size(); ++i)
            {
                env_[i] = const_cast<char*>(string_env_[i].c_str());
            }
            env_[string_env_.size()] = nullptr;
        }

        HPX_SERIALIZATION_SPLIT_MEMBER()

        std::vector<std::string> string_env_;
        std::vector<char*> env_;
    };

    HPX_CXX_CORE_EXPORT template <class Range>
    set_env_<Range> set_env(Range const& envs)
    {
        return set_env_<Range>(envs);
    }

}    // namespace hpx::process::posix::initializers

#endif
