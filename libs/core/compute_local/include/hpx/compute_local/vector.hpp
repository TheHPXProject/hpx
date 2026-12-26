///////////////////////////////////////////////////////////////////////////////
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/compute_local/detail/iterator.hpp>
#include <hpx/compute_local/traits/access_target.hpp>
#include <hpx/compute_local/traits/allocator_traits.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#endif

namespace hpx::compute {

    HPX_CXX_CORE_EXPORT template <typename T,
        typename Allocator = std::allocator<T>>
    class vector
    {
        using alloc_traits = traits::allocator_traits<Allocator>;

    public:
        /// Member types (FIXME: add reference to std
        using value_type = T;
        using allocator_type = Allocator;
        using access_target = typename alloc_traits::access_target;
        using size_type = std::size_t;
        using difference_type = std::ptrdiff_t;
        using reference = typename alloc_traits::reference;
        using const_reference = typename alloc_traits::const_reference;
        using pointer = typename alloc_traits::pointer;
        using const_pointer = typename alloc_traits::const_pointer;
        using iterator = detail::iterator<T, Allocator>;
        using const_iterator = detail::iterator<T const, Allocator>;
        using reverse_iterator = std::reverse_iterator<iterator>;
        using const_reverse_iterator = std::reverse_iterator<const_iterator>;

        // Default constructor. Constructs an empty container
        explicit vector(Allocator const& alloc = Allocator())
          // C++-14, delegating ctor version:
          // vector() : vector(Allocator()) {}
          // explicit vector(Allocator const& alloc)
          : size_(0)
          , capacity_(0)
          , alloc_(alloc)
          , data_()
        {
        }

        // Constructs the container with count copies of elements with value
        vector(size_type count, T const& value,
            Allocator const& alloc = Allocator())
          : size_(count)
          , capacity_(count)
          , alloc_(alloc)
          , data_(alloc_traits::allocate(alloc_, count))
        {
            alloc_traits::bulk_construct(alloc_, data_, size_, value);
        }

        // Constructs the container with count default-inserted instances of T.
        // No copies are made.
        explicit vector(size_type count, Allocator const& alloc = Allocator())
          : size_(count)
          , capacity_(count)
          , alloc_(alloc)
          , data_(alloc_traits::allocate(alloc_, count))
        {
            alloc_traits::bulk_construct(alloc_, data_, size_);
        }

        template <typename InIter>
        vector(InIter first, InIter last, Allocator const& alloc = Allocator())
            requires(hpx::traits::is_input_iterator_v<InIter>)
          : size_(static_cast<size_type>(std::distance(first, last)))
          , capacity_(size_)
          , alloc_(alloc)
          , data_(allocate_copies(alloc_, size_, first, last))
        {
        }

        vector(vector const& other)
          : size_(other.size_)
          , capacity_(other.capacity_)
          , alloc_(other.alloc_)
          , data_(
                allocate_copies(alloc_, capacity_, other.begin(), other.end()))
        {
        }

        vector(vector const& other, Allocator const& alloc)
          : size_(other.size_)
          , capacity_(other.capacity_)
          , alloc_(alloc)
          , data_(
                allocate_copies(alloc_, capacity_, other.begin(), other.end()))
        {
        }

        vector(vector&& other) noexcept
          : size_(other.size_)
          , capacity_(other.capacity_)
          , alloc_(HPX_MOVE(other.alloc_))
          , data_(HPX_MOVE(other.data_))
        {
            other.data_ = pointer(nullptr);
            other.size_ = 0;
            other.capacity_ = 0;
        }

        vector(vector&& other, Allocator const& alloc)
          : size_(other.size_)
          , capacity_(other.capacity_)
          , alloc_(alloc)
          , data_(HPX_MOVE(other.data_))
        {
            other.data_ = pointer(nullptr);
            other.size_ = 0;
            other.capacity_ = 0;
        }

        vector(std::initializer_list<T> init, Allocator const& alloc)
          : size_(init.size())
          , capacity_(init.size())
          , alloc_(alloc)
          , data_(allocate_copies(alloc_, capacity_, init.begin(), init.end()))
        {
        }

        ~vector()
        {
            if (data_ == nullptr)
            {
                return;
            }

#if !defined(__CUDA_ARCH__)
            try
#endif
            {
                alloc_traits::bulk_destroy(alloc_, data_, size_);
                alloc_traits::deallocate(alloc_, data_, capacity_);
                data_ = nullptr;
                size_ = 0;
                capacity_ = 0;
            }
#if !defined(__CUDA_ARCH__)
            catch (...)
            {
                // make sure no exception escapes this destructor
                hpx::report_error(std::current_exception());
            }
#endif
        }

        vector& operator=(vector const& other)
        {
            if (this == &other)
                return *this;

            allocator_type tmp_alloc = other.alloc_;

            pointer data = allocate_copies(
                tmp_alloc, other.capacity_, other.begin(), other.end());

            if (data_ != nullptr)
            {
                alloc_traits::bulk_destroy(alloc_, data_, size_);
                alloc_traits::deallocate(alloc_, data_, capacity_);
            }

            size_ = other.size_;
            capacity_ = other.capacity_;
            alloc_ = HPX_MOVE(tmp_alloc);
            data_ = HPX_MOVE(data);

            return *this;
        }

        vector& operator=(vector&& other) noexcept
        {
            if (this == &other)
                return *this;

            if (data_ != nullptr)
            {
                alloc_traits::bulk_destroy(alloc_, data_, size_);
                alloc_traits::deallocate(alloc_, data_, capacity_);
            }

            size_ = other.size_;
            capacity_ = other.capacity_;
            alloc_ = HPX_MOVE(other.alloc_);
            data_ = HPX_MOVE(other.data_);

            other.data_ = pointer(nullptr);
            other.size_ = 0;
            other.capacity_ = 0;

            return *this;
        }

        void assign(size_type count, T const& value)
        {
            clear();
            if (capacity_ < count)
            {
                alloc_traits::deallocate(alloc_, data_, capacity_);
                data_ = nullptr;
                size_ = 0;
                capacity_ = 0;

                pointer new_data = alloc_traits::allocate(alloc_, count);
                data_ = new_data;
                capacity_ = count;
            }
            alloc_traits::bulk_construct(alloc_, data_, count, value);
            size_ = count;
        }

        template <typename InIter>
        void assign(InIter first, InIter last)
            requires(hpx::traits::is_input_iterator_v<InIter>)
        {
            clear();
            size_type count =
                static_cast<size_type>(std::distance(first, last));
            if (capacity_ < count)
            {
                alloc_traits::deallocate(alloc_, data_, capacity_);
                data_ = nullptr;
                size_ = 0;
                capacity_ = 0;

                pointer new_data = alloc_traits::allocate(alloc_, count);
                data_ = new_data;
                capacity_ = count;
            }
            construct_copies(alloc_, data_, first, last);
            size_ = count;
        }

        void assign(std::initializer_list<T> ilist)
        {
            assign(ilist.begin(), ilist.end());
        }
        /// Returns the allocator associated with the container
        allocator_type get_allocator() const noexcept
        {
            return alloc_;
        }

        ///////////////////////////////////////////////////////////////////////
        // Element access

        reference at(size_type pos)
        {
            if (pos >= size_)
            {
                throw std::out_of_range("vector::at");
            }
            return *(data_ + pos);
        }

        const_reference at(size_type pos) const
        {
            if (pos >= size_)
            {
                throw std::out_of_range("vector::at");
            }
            return *(data_ + pos);
        }

        HPX_HOST_DEVICE
        reference operator[](size_type pos)
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(pos < size_);
#endif
            return *(data_ + pos);
        }

        HPX_HOST_DEVICE
        const_reference operator[](size_type pos) const
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(pos < size_);
#endif
            return *(data_ + pos);
        }

        /// Returns a reference to the first element in the container.
        /// Calling front on an empty container is undefined.
        HPX_HOST_DEVICE
        reference front()
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(!empty());
#endif
            return *data_;
        }

        /// \copydoc front()
        HPX_HOST_DEVICE
        const_reference front() const
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(!empty());
#endif
            return *data_;
        }

        /// Returns a reference to the last element in the container.
        /// Calling back on an empty container is undefined.
        HPX_HOST_DEVICE
        reference back()
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(!empty());
#endif
            return *(data_ + size_ - 1);
        }

        /// \copydoc back()
        HPX_HOST_DEVICE
        const_reference back() const
        {
#if !defined(__CUDA_ARCH__)
            HPX_ASSERT(!empty());
#endif
            return *(data_ + size_ - 1);
        }

        /// Returns pointer to the underlying array serving as element storage.
        /// The pointer is such that range [data(); data() + size()) is always a
        /// valid range, even if the container is empty (data() is not
        /// dereference-able in that case).
        pointer data() noexcept
        {
            return data_;
        }

        /// \copydoc data()
        const_pointer data() const noexcept
        {
            return data_;
        }

        /// Returns a raw pointer corresponding to the address of the data
        /// allocated on the device.
        T* device_data() const noexcept
        {
#if defined(__NVCC__) || defined(__CUDACC__)
            return data_.device_ptr();
#else
            return data_;
#endif
        }

        std::size_t size() const noexcept
        {
            return size_;
        }

        std::size_t capacity() const noexcept
        {
            return capacity_;
        }

        /// Returns: size() == 0
        bool empty() const noexcept
        {
            return size_ == 0;
        }

        /// Effects: If size <= size(), equivalent to calling pop_back() size()
        /// - size times. If size() < size, appends size - size()
        /// default-inserted elements to the sequence.
        ///
        /// Requires: T shall be MoveInsertable and DefaultInsertable into
        /// *this.
        ///
        /// Remarks: If an exception is thrown other than by the move
        /// constructor of a non-CopyInsertable T there are no effects.
        ///
        void resize(size_type size)
        {
            resize_impl(size);
        }

        /// Effects: If size <= size(), equivalent to calling pop_back()
        /// size() - size times. If size() < size, appends size - size()
        /// copies of val to the sequence.
        ///
        /// Requires: T shall be CopyInsertable into *this.
        ///
        /// Remarks: If an exception is thrown there are no effects.
        ///
        void resize(size_type size, T const& val)
        {
            resize_impl(size, val);
        }

        ///////////////////////////////////////////////////////////////////////
        // Iterators
        // TODO: debug support
        iterator begin() noexcept
        {
            return iterator(data_, 0, alloc_traits::target(alloc_));
        }

        iterator end() noexcept
        {
            return iterator(data_, size_, alloc_traits::target(alloc_));
        }

        const_iterator cbegin() const noexcept
        {
            return const_iterator(data_, 0, alloc_traits::target(alloc_));
        }

        const_iterator cend() const noexcept
        {
            return const_iterator(data_, size_, alloc_traits::target(alloc_));
        }

        const_iterator begin() const noexcept
        {
            return const_iterator(data_, 0, alloc_traits::target(alloc_));
        }

        const_iterator end() const noexcept
        {
            return const_iterator(data_, size_, alloc_traits::target(alloc_));
        }

        reverse_iterator rbegin() noexcept
        {
            return reverse_iterator(end());
        }

        reverse_iterator rend() noexcept
        {
            return reverse_iterator(begin());
        }

        const_reverse_iterator crbegin() const noexcept
        {
            return const_reverse_iterator(cend());
        }

        const_reverse_iterator crend() const noexcept
        {
            return const_reverse_iterator(cbegin());
        }

        const_reverse_iterator rbegin() const noexcept
        {
            return crbegin();
        }

        const_reverse_iterator rend() const noexcept
        {
            return crend();
        }

        /// Effects: Exchanges the contents and capacity() of *this with that
        /// of x.
        ///
        /// Complexity: Constant time.
        ///
        void swap(vector& other) noexcept
        {
            vector tmp = HPX_MOVE(other);
            other = HPX_MOVE(*this);
            *this = HPX_MOVE(tmp);
        }

        /// Effects: Erases all elements in the range [begin(),end()).
        /// Destroys all elements in 'a'. Invalidates all references, pointers,
        /// and iterators referring to the elements of a and may invalidate the
        /// past-the-end iterator.
        ///
        /// Post: a.empty() returns true.
        ///
        /// Complexity: Linear.
        ///
        void clear() noexcept
        {
            alloc_traits::bulk_destroy(alloc_, data_, size_);
            size_ = 0;
        }

    private:
        // Copy-constructs the elements of [first, last) in the uninitialized
        // storage at p. If a copy throws, the ones already constructed are
        // destroyed.
        template <typename InIter>
        static void construct_copies(
            allocator_type& alloc, pointer p, InIter first, InIter last)
        {
            pointer it = p;
            try
            {
                for (/**/; first != last; ++first, ++it)
                {
                    alloc_traits::construct(alloc, it, *first);
                }
            }
            catch (...)
            {
                alloc_traits::bulk_destroy(
                    alloc, p, static_cast<size_type>(it - p));
                throw;
            }
        }

        // Allocates storage for count elements and copies [first, last) into
        // it. The storage is released again if a copy throws.
        template <typename InIter>
        static pointer allocate_copies(
            allocator_type& alloc, size_type count, InIter first, InIter last)
        {
            pointer p = alloc_traits::allocate(alloc, count);
            try
            {
                construct_copies(alloc, p, first, last);
            }
            catch (...)
            {
                alloc_traits::deallocate(alloc, p, count);
                throw;
            }
            return p;
        }

        // vs is empty (default-inserted elements) or the value to copy
        template <typename... Ts>
        void resize_impl(size_type count, Ts const&... vs)
        {
            if (count <= size_)
            {
                alloc_traits::bulk_destroy(
                    alloc_, data_ + count, size_ - count);
                size_ = count;
                return;
            }

            if (count <= capacity_)
            {
                alloc_traits::bulk_construct(
                    alloc_, data_ + size_, count - size_, vs...);
                size_ = count;
                return;
            }

            // The new elements are constructed before the old ones are
            // touched, as vs may refer to one of them. The old elements are
            // copied if moving them could throw, so that an exception leaves
            // *this unchanged (as for std::vector).
            pointer new_data = alloc_traits::allocate(alloc_, count);
            try
            {
                alloc_traits::bulk_construct(
                    alloc_, new_data + size_, count - size_, vs...);
            }
            catch (...)
            {
                alloc_traits::deallocate(alloc_, new_data, count);
                throw;
            }

            try
            {
                if constexpr (std::is_nothrow_move_constructible_v<T> ||
                    !std::is_copy_constructible_v<T>)
                {
                    std::uninitialized_move(data_, data_ + size_, new_data);
                }
                else
                {
                    std::uninitialized_copy(data_, data_ + size_, new_data);
                }
            }
            catch (...)
            {
                alloc_traits::bulk_destroy(
                    alloc_, new_data + size_, count - size_);
                alloc_traits::deallocate(alloc_, new_data, count);
                throw;
            }

            if (data_ != nullptr)
            {
                alloc_traits::bulk_destroy(alloc_, data_, size_);
                alloc_traits::deallocate(alloc_, data_, capacity_);
            }

            data_ = new_data;
            size_ = count;
            capacity_ = count;
        }

        size_type size_;
        size_type capacity_;
        allocator_type alloc_;
        pointer data_;
    };

    /// Effects: x.swap(y);
    HPX_CXX_CORE_EXPORT template <typename T, typename Allocator>
    HPX_FORCEINLINE void swap(
        vector<T, Allocator>& x, vector<T, Allocator>& y) noexcept
    {
        x.swap(y);
    }
}    // namespace hpx::compute

namespace hpx::traits {

    template <typename T, typename Allocator>
    struct is_contiguous_iterator<hpx::compute::detail::iterator<T, Allocator>>
      : std::true_type
    {
    };
}    // namespace hpx::traits
