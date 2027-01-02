//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2014 Thomas Heller
//  Copyright (c)      2015 Anton Bikineev
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/serialization/binary_filter.hpp>
#include <hpx/serialization/container.hpp>
#include <hpx/serialization/serialization_chunk.hpp>
#include <hpx/serialization/traits/serialization_access_data.hpp>

#include <cstddef>    // for size_t
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::serialization {

    namespace detail {

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT struct basic_chunker
        {
            explicit constexpr basic_chunker(
                std::vector<serialization_chunk>*) noexcept
            {
            }

            [[nodiscard]] static constexpr std::size_t get_chunk_size() noexcept
            {
                return 0;
            }

            static constexpr void set_chunk_size(std::size_t) noexcept {}

            [[nodiscard]] static constexpr chunk_type get_chunk_type() noexcept
            {
                return chunk_type::chunk_type_index;
            }

            [[nodiscard]] static constexpr std::size_t
            get_chunk_data_index() noexcept
            {
                return 0;
            }

            [[nodiscard]] static constexpr std::size_t get_num_chunks() noexcept
            {
                return 1;
            }

            static constexpr void push_back(
                serialization_chunk&& /*chunk*/) noexcept
            {
            }

            static constexpr void reset() noexcept {}
        };

        HPX_CXX_CORE_EXPORT struct vector_chunker
        {
            explicit constexpr vector_chunker(
                std::vector<serialization_chunk>* chunks) noexcept
              : chunks_(chunks)
            {
            }

            [[nodiscard]] std::size_t get_chunk_size() const noexcept
            {
                return chunks_->back().size_;
            }

            void set_chunk_size(std::size_t const size) const noexcept
            {
                chunks_->back().size_ = size;
            }

            [[nodiscard]] chunk_type get_chunk_type() const noexcept
            {
                return chunks_->back().type_;
            }

            [[nodiscard]] std::size_t get_chunk_data_index() const noexcept
            {
                return chunks_->back().data_.index_;
            }

            [[nodiscard]] std::size_t get_num_chunks() const noexcept
            {
                return chunks_->size();
            }

            void push_back(serialization_chunk&& chunk) const
            {
                chunks_->push_back(HPX_MOVE(chunk));
            }

            void reset() const
            {
                chunks_->clear();
                chunks_->push_back(create_index_chunk(0, 0));
            }

            std::vector<serialization_chunk>* chunks_;
        };

        HPX_CXX_CORE_EXPORT struct counting_chunker
        {
            explicit constexpr counting_chunker(
                std::vector<serialization_chunk>*) noexcept
              : chunk_()
              , num_chunks_(0)
            {
            }

            [[nodiscard]] constexpr std::size_t get_chunk_size() const noexcept
            {
                return chunk_.size_;
            }

            void set_chunk_size(std::size_t const size) noexcept
            {
                chunk_.size_ = size;
            }

            [[nodiscard]] constexpr chunk_type get_chunk_type() const noexcept
            {
                return chunk_.type_;
            }

            [[nodiscard]] constexpr std::size_t get_chunk_data_index()
                const noexcept
            {
                return chunk_.data_.index_;
            }

            [[nodiscard]] constexpr std::size_t get_num_chunks() const noexcept
            {
                return num_chunks_;
            }

            void push_back(serialization_chunk&& chunk) noexcept
            {
                chunk_ = HPX_MOVE(chunk);
                ++num_chunks_;
            }

            void reset() noexcept
            {
                chunk_ = create_index_chunk(0, 0);
                num_chunks_ = 1;
            }

            serialization_chunk chunk_;
            std::size_t num_chunks_;
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Container, typename Chunker>
    struct output_container : erased_output_container
    {
        using access_traits = traits::serialization_access_data<Container>;

        explicit output_container(Container& cont,
            std::vector<serialization_chunk>* chunks = nullptr,
            std::size_t const zero_copy_serialization_threshold = 0) noexcept
          : cont_(cont)
          , chunker_(chunks)
          , zero_copy_serialization_threshold_(
                zero_copy_serialization_threshold)
        {
            if (zero_copy_serialization_threshold_ == 0)
            {
                zero_copy_serialization_threshold_ =
                    HPX_ZERO_COPY_SERIALIZATION_THRESHOLD;
            }
            chunker_.reset();
            update_window();
        }

        void flush() override
        {
            HPX_ASSERT(
                chunker_.get_chunk_type() == chunk_type::chunk_type_index ||
                chunker_.get_chunk_size() != 0);

            // complement current serialization_chunk by setting its length
            if (chunker_.get_chunk_type() == chunk_type::chunk_type_index)
            {
                HPX_ASSERT(chunker_.get_chunk_size() == 0);

                chunker_.set_chunk_size(
                    window_.current_ - chunker_.get_chunk_data_index());
            }

            // The container may have been sized beforehand for what is
            // written (see encode_parcels): it keeps only the bytes written
            // if that was too much
            if constexpr (requires { cont_.resize(window_.current_); })
            {
                if (access_traits::size(cont_) > window_.current_)
                {
                    cont_.resize(window_.current_);
                }
            }
            update_window();
        }

        [[nodiscard]] std::size_t get_num_chunks() const noexcept override
        {
            return chunker_.get_num_chunks();
        }

        [[nodiscard]] std::size_t get_zero_copy_serialization_threshold()
            const noexcept override
        {
            return zero_copy_serialization_threshold_;
        }

        void reset() override
        {
            chunker_.reset();
            access_traits::reset(cont_);
            update_window();
        }

        void set_filter(binary_filter* /* filter */) override
        {
            HPX_ASSERT(chunker_.get_num_chunks() == 1 &&
                chunker_.get_chunk_size() == 0);
            chunker_.reset();
            update_window();
        }

        std::size_t save_binary(detail::fundamental_types t,
            void const* address, std::size_t count) override
        {
            HPX_ASSERT(address != nullptr || count == 0);

            // store type information if needed
            std::size_t type_info_size = 0;
            if (t != detail::fundamental_types::none)
            {
                type_info_size = sizeof(t);
            }

            // make sure there is a current serialization_chunk descriptor
            // available
            if ((chunker_.get_chunk_type() == chunk_type::chunk_type_pointer ||
                    chunker_.get_chunk_type() ==
                        chunk_type::chunk_type_const_pointer) ||
                chunker_.get_chunk_size() != 0)
            {
                // add a new serialization_chunk, the chunk size will be set at
                // the end
                chunker_.push_back(create_index_chunk(window_.current_, 0));
            }

            std::size_t new_current = window_.current_ + count + type_info_size;
            if (access_traits::size(cont_) < new_current)
            {
                access_traits::resize(cont_, count + type_info_size);
            }

            if (t != detail::fundamental_types::none)
            {
                access_traits::write(cont_, sizeof(t), window_.current_, &t);
            }

            if (address)
            {
                access_traits::write(
                    cont_, count, window_.current_ + type_info_size, address);
            }

            window_.current_ = new_current;
            update_window();

            return count + type_info_size;
        }

        std::size_t save_binary_chunk(detail::fundamental_types const t,
            void const* address, std::size_t const count,
            chunk_memory const memory) override
        {
            if (count < zero_copy_serialization_threshold_)
            {
                // device memory must not be copied on the host
                HPX_ASSERT(memory == chunk_memory::host);
                // fall back to serialization_chunk-less archive, return the
                // number of bytes the container has grown
                return this->output_container::save_binary(t, address, count);
            }

            // store type information if needed
            std::size_t type_info_size = 0;
            if (t != detail::fundamental_types::none)
            {
                type_info_size =
                    this->output_container::save_binary(t, nullptr, 0);
            }

            HPX_ASSERT(
                chunker_.get_chunk_type() == chunk_type::chunk_type_index ||
                chunker_.get_chunk_size() != 0);

            // complement current serialization_chunk by setting its length
            if (chunker_.get_chunk_type() == chunk_type::chunk_type_index)
            {
                HPX_ASSERT(chunker_.get_chunk_size() == 0);

                chunker_.set_chunk_size(
                    window_.current_ - chunker_.get_chunk_data_index());
            }

            // add a new serialization_chunk referring to the external buffer
            // (immutable on the save path; see #812)
            chunker_.push_back(
                create_const_pointer_chunk(address, count, memory));
            update_window();

            // the container did grow only if the type information needed to
            // be stored
            return type_info_size;
        }

        [[nodiscard]] bool is_preprocessing() const noexcept override
        {
            return access_traits::is_preprocessing();
        }

    protected:
        // Whether the current chunk is an index chunk that is still open
        // (save_binary would add a new one otherwise)
        [[nodiscard]] bool is_chunk_open() const noexcept
        {
            return chunker_.get_chunk_type() == chunk_type::chunk_type_index &&
                chunker_.get_chunk_size() == 0;
        }

        // The window caches where the memory of the container is and how
        // large it is, so the container must not be changed other than
        // through the archive while values are written into the archive (see
        // the constructor of output_archive).
        [[nodiscard]] bool window_fits_container() const noexcept override
        {
            if constexpr (requires { access_traits::direct_write_data(cont_); })
            {
                return window_.fits(access_traits::direct_write_data(cont_),
                    access_traits::size(cont_));
            }
            else
            {
                return true;
            }
        }

        // The archive writes directly into the memory of the container (if
        // its access traits give it), or adds the bytes to the count of a
        // container of the preprocessing step, while the current chunk is
        // open.
        void update_window() noexcept
        {
            if constexpr (requires { access_traits::direct_write_data(cont_); })
            {
                if (is_chunk_open())
                {
                    window_.write_to(access_traits::direct_write_data(cont_),
                        access_traits::size(cont_));
                }
                else
                {
                    window_.close();
                }
            }
            else if constexpr (requires { access_traits::count_data(cont_); })
            {
                // save_binary grows the container by the size of each value
                // as long as it isn't larger than the write position
                if (is_chunk_open() &&
                    access_traits::size(cont_) <= window_.current_)
                {
                    window_.count_into(access_traits::count_data(cont_));
                }
                else
                {
                    window_.close();
                }
            }
        }

        Container& cont_;
        Chunker chunker_;
        std::size_t zero_copy_serialization_threshold_;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Container, typename Chunker>
    struct filtered_output_container final
      : output_container<Container, Chunker>
    {
        using access_traits = traits::serialization_access_data<Container>;
        using base_type = output_container<Container, Chunker>;

        explicit filtered_output_container(Container& cont,
            std::vector<serialization_chunk>* chunks = nullptr,
            std::size_t zero_copy_serialization_threshold = 0) noexcept
          : base_type(cont, chunks, zero_copy_serialization_threshold)
          , start_compressing_at_(0)
          , filter_(nullptr)
        {
        }

        void flush() override
        {
            // a filter is set only if the archive enables compression
            if (filter_ == nullptr)
            {
                this->base_type::flush();
                return;
            }

            std::size_t written = 0;

            // access_traits::resize grows the container by the given amount
            if (std::size_t const size = access_traits::size(this->cont_);
                size < this->window_.current_)
            {
                access_traits::resize(
                    this->cont_, this->window_.current_ - size);
            }

            this->window_.current_ = start_compressing_at_;

            do
            {
                bool const flushed = access_traits::flush(filter_, this->cont_,
                    this->window_.current_,
                    access_traits::size(this->cont_) - this->window_.current_,
                    written);

                this->window_.current_ += written;
                if (flushed)
                    break;

                // double the size of the container
                access_traits::resize(
                    this->cont_, access_traits::size(this->cont_));

            } while (true);

            // truncate the container to the filtered data
            if constexpr (requires {
                              this->cont_.resize(this->window_.current_);
                          })
            {
                this->cont_.resize(this->window_.current_);
            }
        }

        void set_filter(binary_filter* filter) override
        {
            HPX_ASSERT(nullptr == filter_ && filter != nullptr);
            filter_ = filter;
            start_compressing_at_ = this->window_.current_;

            this->base_type::set_filter(nullptr);

            // from here on all data goes through the filter
            this->window_.close();
        }

        void reset() override
        {
            // the base class opens the window on the emptied container again;
            // with a filter set, all data has to go through the filter, as
            // after set_filter
            this->base_type::reset();
            if (filter_ != nullptr)
            {
                this->window_.close();
            }
        }

        std::size_t save_binary(detail::fundamental_types t,
            void const* address, std::size_t count) override
        {
            HPX_ASSERT(count != 0);

            // During construction the filter is not set yet: the archive
            // header (which tells the reader about the filter) is stored
            // unfiltered.
            if (filter_ == nullptr)
            {
                return this->base_type::save_binary(t, address, count);
            }

            std::size_t type_info_size = 0;
            if (t != detail::fundamental_types::none)
            {
                filter_->save(&t, sizeof(t));
                type_info_size = sizeof(t);
            }

            filter_->save(address, count);

            count += type_info_size;
            this->window_.current_ += count;

            return count;
        }

        std::size_t save_binary_chunk(detail::fundamental_types t,
            void const* address, std::size_t count,
            chunk_memory memory) override
        {
            // Once the filter is set, the data goes through it: the reader
            // reads it from the filtered stream (input_container::
            // load_binary_chunk), a chunk would bypass the filter.
            if (filter_ != nullptr ||
                count < this->zero_copy_serialization_threshold_)
            {
                // fall back to serialization_chunk-less archive; device
                // memory must not be copied on the host
                HPX_ASSERT(memory == chunk_memory::host);
                return this->filtered_output_container::save_binary(
                    t, address, count);
            }
            return this->base_type::save_binary_chunk(
                t, address, count, memory);
        }

    protected:
        std::size_t start_compressing_at_;
        binary_filter* filter_;
    };
}    // namespace hpx::serialization
