//  Copyright (c) 2020-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
//  This code is based on boost::iterators::generator_iterator
//  Copyright Jens Maurer 2001.

#pragma once

#include <hpx/config.hpp>
#include <hpx/iterator_support/iterator_facade.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT template <typename Generator>
    class generator_iterator
      : public iterator_facade<generator_iterator<Generator>,
            typename Generator::result_type, std::forward_iterator_tag,
            typename Generator::result_type const&>
    {
        using base_type = iterator_facade<generator_iterator<Generator>,
            typename Generator::result_type, std::forward_iterator_tag,
            typename Generator::result_type const&>;

    public:
        generator_iterator() = default;

        explicit generator_iterator(Generator* g)
          : m_g(g)
          , m_value(
                m_g != nullptr ? (*m_g)() : typename Generator::result_type{})
        {
        }

        void increment()
        {
            m_value = (*m_g)();
        }

        constexpr typename Generator::result_type const& dereference()
            const noexcept
        {
            return m_value;
        }

        constexpr bool equal(generator_iterator const& y) const
        {
            if (m_g == nullptr || y.m_g == nullptr)
            {
                return m_g == y.m_g;
            }
            return m_g == y.m_g && m_value == y.m_value;
        }

    private:
        Generator* m_g = nullptr;
        typename Generator::result_type m_value{};
    };

    template <typename Generator>
    HPX_DEPRECATED_V(1, 9,
        "hpx::util::make_generator_iterator is deprecated, use "
        "hpx::util::generator_iterator instead")
    generator_iterator<Generator> make_generator_iterator(Generator& gen)
    {
        using result_type = generator_iterator<Generator>;
        return result_type(&gen);
    }

    // clang-format produces inconsistent result between different versions
    // clang-format off
    HPX_CXX_CORE_EXPORT template <typename Generator>
    generator_iterator(Generator*)->generator_iterator<Generator>;
    // clang-format on
}    // namespace hpx::util
