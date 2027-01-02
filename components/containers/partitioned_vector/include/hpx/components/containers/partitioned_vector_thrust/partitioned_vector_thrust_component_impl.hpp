//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/components/containers/partitioned_vector/partitioned_vector_component_impl.hpp>
#include <hpx/components/containers/partitioned_vector_thrust/partitioned_vector_thrust_component_decl.hpp>
#include <hpx/modules/assertion.hpp>

#include <thrust/copy.h>
#include <thrust/device_vector.h>
#include <thrust/gather.h>
#include <thrust/scatter.h>

#include <cstddef>
#include <vector>

/// \cond NOINTERNAL

namespace hpx::server {

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    partitioned_vector<T,
        ::thrust::device_vector<T, Alloc>>::partitioned_vector()
    {
        HPX_ASSERT(false);    // shouldn't ever be called
    }

    template <typename T, typename Alloc>
    partitioned_vector<T,
        ::thrust::device_vector<T, Alloc>>::partitioned_vector(std::size_t
                                                                   partnum,
        std::vector<size_type> const& partition_sizes)
    {
        partitioned_vector_partition_.resize(partition_sizes[partnum]);
    }

    template <typename T, typename Alloc>
    partitioned_vector<T,
        ::thrust::device_vector<T, Alloc>>::partitioned_vector(std::size_t
                                                                   partnum,
        std::vector<size_type> const& partition_sizes, T const& val)
      : partitioned_vector_partition_(partition_sizes[partnum], val)
    {
    }

    template <typename T, typename Alloc>
    partitioned_vector<T,
        ::thrust::device_vector<T, Alloc>>::partitioned_vector(std::size_t
                                                                   partnum,
        std::vector<size_type> const& partition_sizes, T const& val,
        allocator_type const& alloc)
      : partitioned_vector_partition_(partition_sizes[partnum], val, alloc)
    {
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::get_data()
        -> data_type&
    {
        return partitioned_vector_partition_;
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::get_data()
        const -> data_type const&
    {
        return partitioned_vector_partition_;
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T,
        ::thrust::device_vector<T, Alloc>>::get_copied_data() const -> data_type
    {
        return partitioned_vector_partition_;
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::set_data(
        data_type&& other)
    {
        partitioned_vector_partition_ = HPX_MOVE(other);
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::begin()
        -> iterator_type
    {
        return partitioned_vector_partition_.begin();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::begin() const
        -> const_iterator_type
    {
        return partitioned_vector_partition_.begin();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::cbegin()
        const -> const_iterator_type
    {
        return partitioned_vector_partition_.cbegin();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::end()
        -> iterator_type
    {
        return partitioned_vector_partition_.end();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::end() const
        -> const_iterator_type
    {
        return partitioned_vector_partition_.end();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::cend() const
        -> const_iterator_type
    {
        return partitioned_vector_partition_.cend();
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::size() const
        -> size_type
    {
        return partitioned_vector_partition_.size();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::max_size()
        const -> size_type
    {
        return partitioned_vector_partition_.max_size();
    }

    template <typename T, typename Alloc>
    auto partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::capacity()
        const -> size_type
    {
        return partitioned_vector_partition_.capacity();
    }

    template <typename T, typename Alloc>
    bool partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::empty() const
    {
        return partitioned_vector_partition_.empty();
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::resize(
        size_type n, T const& val)
    {
        partitioned_vector_partition_.resize(n, val);
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::reserve(
        size_type n)
    {
        partitioned_vector_partition_.reserve(n);
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    T partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::get_value(
        size_type pos) const
    {
        return static_cast<T>(partitioned_vector_partition_[pos]);
    }

    template <typename T, typename Alloc>
    std::vector<T>
    partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::get_values(
        std::vector<size_type> const& pos) const
    {
        if (pos.empty())
        {
            std::vector<T> result(partitioned_vector_partition_.size());
            ::thrust::copy(partitioned_vector_partition_.begin(),
                partitioned_vector_partition_.end(), result.begin());
            return result;
        }

        ::thrust::device_vector<size_type> const indices(
            pos.begin(), pos.end());
        ::thrust::device_vector<T> values(pos.size());
        ::thrust::gather(indices.begin(), indices.end(),
            partitioned_vector_partition_.begin(), values.begin());

        std::vector<T> result(pos.size());
        ::thrust::copy(values.begin(), values.end(), result.begin());
        return result;
    }

    template <typename T, typename Alloc>
    T partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::front() const
    {
        return static_cast<T>(partitioned_vector_partition_.front());
    }

    template <typename T, typename Alloc>
    T partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::back() const
    {
        return static_cast<T>(partitioned_vector_partition_.back());
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::assign(
        size_type n, T const& val)
    {
        partitioned_vector_partition_.assign(n, val);
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::push_back(
        T const& val)
    {
        partitioned_vector_partition_.push_back(val);
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::pop_back()
    {
        partitioned_vector_partition_.pop_back();
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::set_value(
        size_type pos, T const& val)
    {
        partitioned_vector_partition_[pos] = val;
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::set_values(
        std::vector<size_type> const& pos, std::vector<T> val)
    {
        if (pos.empty())
        {
            HPX_ASSERT(val.size() == partitioned_vector_partition_.size());
            ::thrust::copy(
                val.begin(), val.end(), partitioned_vector_partition_.begin());
        }
        else
        {
            HPX_ASSERT(pos.size() == val.size());
            HPX_ASSERT(pos.size() <= partitioned_vector_partition_.size());

            ::thrust::device_vector<size_type> const indices(
                pos.begin(), pos.end());
            ::thrust::device_vector<T> const values(val.begin(), val.end());
            ::thrust::scatter(values.begin(), values.end(), indices.begin(),
                partitioned_vector_partition_.begin());
        }
    }

    template <typename T, typename Alloc>
    void partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::clear()
    {
        partitioned_vector_partition_.clear();
    }

    template <typename T, typename Alloc>
    template <typename F, typename... Ts>
    util::invoke_result_t<F, T, Ts...>
    partitioned_vector<T, ::thrust::device_vector<T, Alloc>>::apply(
        std::size_t pos, F f, Ts... ts)
    {
        return HPX_INVOKE(
            HPX_MOVE(f), partitioned_vector_partition_[pos], HPX_MOVE(ts)...);
    }
}    // namespace hpx::server

/// \endcond
