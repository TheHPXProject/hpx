//  Copyright (c) 2014 Thomas Heller
//  Copyright (c) 2015 Anton Bikineev
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/config/defines.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/serialization/access.hpp>
#include <hpx/serialization/basic_archive.hpp>
#include <hpx/serialization/detail/archive_header.hpp>
#include <hpx/serialization/detail/container_holder.hpp>
#include <hpx/serialization/detail/device_chunk_transport.hpp>
#include <hpx/serialization/detail/polymorphic_nonintrusive_factory.hpp>
#include <hpx/serialization/detail/post_receive_actions.hpp>
#include <hpx/serialization/detail/raw_ptr.hpp>
#include <hpx/serialization/detail/to_size.hpp>
#include <hpx/serialization/input_container.hpp>
#include <hpx/serialization/traits/is_serialization_supported.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <limits>
#include <memory>
#include <type_traits>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::serialization {

    namespace detail {

        // The container of an input archive refers to the buffer it reads
        // from: its size doesn't depend on the type of the buffer.
        HPX_CXX_CORE_EXPORT using input_container_holder =
            container_holder<erased_input_container,
                sizeof(input_container<std::vector<char>>)>;
    }    // namespace detail

    /// Reads serialized objects from an input buffer.
    HPX_CXX_CORE_EXPORT struct input_archive : basic_archive<input_archive>
    {
        using base_type = basic_archive<input_archive>;

        template <typename Container>
        explicit input_archive(Container& buffer,
            std::size_t inbound_data_size = 0,
            std::vector<serialization_chunk>* chunks = nullptr)
          : base_type(0U)
        {
            buffer_.emplace<input_container<Container>>(
                buffer, chunks, inbound_data_size);

            // the version of the archive format, the byte order, the flags of
            // the other end (to make sure both ends have the same assumptions
            // about the archive format), its zero-copy limit and whether a
            // filter follows, in one block
            std::byte data[detail::archive_header::size];
            load_binary(detail::fundamental_types::none, data, sizeof(data));
            detail::archive_header header;
            header.read(data);

            if (header.version != detail::archive_header::current_version)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "hpx::serialization::input_archive::input_archive",
                    "unsupported version of the archive format: {} (this "
                    "build reads version {})",
                    static_cast<unsigned>(header.version),
                    static_cast<unsigned>(
                        detail::archive_header::current_version));
            }

#if !defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
            if ((header.endian_big && (endian::native == endian::little)) ||
                (!header.endian_big && (endian::native == endian::big)))
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_request,
                    "hpx::serialization::input_archive::input_archive",
                    "Converting endianness is not supported by the "
                    "serialization library, please reconfigure HPX with "
                    "-DHPX_SERIALIZATION_WITH_SUPPORTS_ENDIANESS=On");
            }
#endif

            // The header's byte order is that of the data (see
            // output_archive), set as either flag, so that
            // endianess_differs() sees a different one on either kind of
            // machine. The flags of the other end may name no byte order (an
            // archive made without hpx.parcel.endian_out).
            constexpr auto endian_flags = static_cast<std::uint32_t>(
                hpx::serialization::archive_flags::endian_big |
                hpx::serialization::archive_flags::endian_little);
            // Whether the data of zero-copy chunks arrives after the
            // de-serialization is decided by this end (see
            // detail::allow_zero_copy_receive), not by the sender.
            constexpr auto receive_flag =
                static_cast<std::uint32_t>(hpx::serialization::archive_flags::
                        disable_receive_data_chunking);
            flags_ = (header.flags & ~(endian_flags | receive_flag)) |
                static_cast<std::uint32_t>(header.endian_big ?
                        hpx::serialization::archive_flags::endian_big :
                        hpx::serialization::archive_flags::endian_little);
            buffer_->set_zero_copy_serialization_threshold(
                detail::clamp_to_size(
                    header.zero_copy_serialization_threshold));

            if (header.has_filter && enable_compression())
            {
                serialization::binary_filter* filter = nullptr;
                *this >> detail::raw_ptr(filter);
                buffer_->set_filter(filter);
                filtered_ = true;
            }
        }

        // The archive holds its container inside itself: it is neither
        // copied nor moved.
        input_archive(input_archive const&) = delete;
        input_archive(input_archive&&) = delete;
        input_archive& operator=(input_archive const&) = delete;
        input_archive& operator=(input_archive&&) = delete;

        template <typename T>
        HPX_FORCEINLINE void invoke(T& t)
        {
            load(t);
        }

        template <typename T>
        HPX_FORCEINLINE void invoke_impl(T& t)
        {
            load(t);
        }

        // NOLINTBEGIN(bugprone-multi-level-implicit-pointer-conversion)
        template <typename T>
        void load(T& t)
        {
#if !defined(HPX_SERIALIZATION_HAVE_ALLOW_RAW_POINTER_SERIALIZATION)
            static_assert(!std::is_pointer_v<T>,
                "HPX does not support serialization of raw pointers. "
                "Please use smart pointers instead.");
#endif
            if constexpr (!std::is_integral_v<T> && !std::is_enum_v<T>)
            {
                if constexpr (traits::is_nonintrusive_polymorphic_v<T>)
                {
                    // non-bitwise polymorphic serialization
                    detail::polymorphic_nonintrusive_factory::instance().load(
                        *this, t);
                }
                else if constexpr (hpx::traits::is_serialization_supported<
                                       T>::has_serialize ||
                    access::has_serialize_v<T>)
                {
                    // non-bitwise normal serialization
                    access::serialize(*this, t, 0);
                }
                else if constexpr (hpx::traits::is_serialization_supported<
                                       T>::has_optimized)
                {
                    // bitwise serialization
                    static_assert(!std::is_abstract_v<T>,
                        "Can not bitwise serialize a class that is abstract");

#if !defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
                    // The raw bytes are fine with array optimizations
                    // disabled. A different endianness would need a
                    // conversion of each member, which a type without
                    // serialization functions of its own doesn't provide
                    // (access::serialize would come back here).
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
                    if (endianess_differs())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_request,
                            "hpx::serialization::input_archive::load",
                            "can't convert the endianness of a type that has "
                            "no serialization functions of its own");
                    }
#endif
#else
                    HPX_ASSERT(
                        !(disable_array_optimization() || endianess_differs()));
#endif
                    load_binary(detail::array_of_fundamental_type_v<std::byte>,
                        &t, sizeof(t));
                }
                else if constexpr (hpx::traits::is_serialization_supported<
                                       T>::has_refl_serialize ||
                    hpx::traits::has_struct_serialization_v<T>)
                {
                    // struct serialization or reflection-based serialization
                    access::serialize(*this, t, 0);
                }
                else
                {
                    static_assert(hpx::traits::is_serialization_supported_v<T>,
                        "hpx::traits::is_serialization_supported_v<T> must be "
                        "true");
                }
            }
            else if constexpr (std::is_integral_v<T>)
            {
                static_assert((std::is_unsigned_v<T> &&
                                  sizeof(T) <= sizeof(std::uint64_t)) ||
                        sizeof(T) <= sizeof(std::int64_t),
                    "integral type is larger than supported");

                load_fundamental(t);
            }
            else
            {
                static_assert(std::is_enum_v<T>);
                std::underlying_type_t<T> val;
                load_fundamental(val);
                t = static_cast<T>(val);
            }
        }

        void load(float& f)
        {
            load_fundamental(f);
        }

        void load(double& d)
        {
            load_fundamental(d);
        }

        void load(long double& d)
        {
            load_binary(detail::fundamental_type_v<long double>, &d,
                sizeof(long double));
        }

        void load(char& c)
        {
            load_binary(detail::fundamental_type_v<char>, &c, sizeof(char));
        }

        void load(signed char& c)
        {
            load_binary(detail::fundamental_type_v<signed char>, &c,
                sizeof(signed char));
        }

        void load(unsigned char& c)
        {
            load_binary(detail::fundamental_type_v<unsigned char>, &c,
                sizeof(unsigned char));
        }

        void load(bool& b)
        {
            static_assert(sizeof(bool) == sizeof(std::uint8_t));

            // the byte comes from the message and may be neither 0 nor 1,
            // which is not a valid bool
            std::uint8_t value = 0;
            load_binary(detail::fundamental_type_v<bool>, &value, sizeof(bool));
            if (value > 1)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_archive::load",
                    "archive data contains an invalid bool value: {}",
                    static_cast<int>(value));
            }
            b = value != 0;
        }

#if defined(HPX_SERIALIZATION_HAVE_ALLOW_RAW_POINTER_SERIALIZATION)
        template <typename T>
        void load(T*& p)
        {
            load_binary(detail::fundamental_type_v<std::size_t>, &p,
                sizeof(std::size_t));
        }
#endif
        // NOLINTEND(bugprone-multi-level-implicit-pointer-conversion)

        // data below this size was copied into the archive, larger data may
        // come in a zero-copy chunk
        [[nodiscard]] std::size_t get_zero_copy_serialization_threshold()
            const noexcept
        {
            return buffer_->get_zero_copy_serialization_threshold();
        }

        [[nodiscard]] constexpr std::size_t bytes_read() const noexcept
        {
            return current_pos();
        }

        // The number of bytes the archive can still hold for data that is not
        // sent as a zero-copy chunk.
        [[nodiscard]] std::size_t bytes_left() const noexcept
        {
            return buffer_->bytes_left();
        }

        // Both functions throw if the message can't hold the given number of
        // elements. To be called before allocating memory for them: the number
        // comes from the message, it may be wrong.

        // for elements that are loaded one by one
        void check_bytes_left(
            std::size_t const count, std::size_t const element_size) const
        {
            // the window avoids the virtual call most of the time
            if (HPX_UNLIKELY(!buffer_->window_.holds(count, element_size)))
            {
                check_bytes_left_slow(count, element_size);
            }
        }

        // for an array that is loaded by load_binary_chunk right after this
        void check_array_size(
            std::size_t const count, std::size_t const element_size)
        {
            if (HPX_UNLIKELY(!buffer_->window_.holds(count, element_size)))
            {
                check_array_size_slow(count, element_size);
            }
        }

        // Whether the data comes through a filter (e.g. decompression): the
        // filter writes all of it on the host, also the data of zero-copy
        // chunks.
        [[nodiscard]] constexpr bool is_filtered() const noexcept
        {
            return filtered_;
        }

        // this function is needed to avoid a MSVC linker error
        [[nodiscard]] constexpr std::size_t current_pos() const noexcept
        {
            return base_type::current_pos();
        }

    private:
        friend struct basic_archive<input_archive>;

        // load a value saved in the byte order of the archive
        template <typename T>
        void load_fundamental(T& t)
        {
            load_binary(detail::fundamental_type_v<T>, &t, sizeof(T));
#if defined(HPX_SERIALIZATION_HAVE_SUPPORTS_ENDIANESS)
            if (HPX_UNLIKELY(endianess_differs()))
            {
                reverse_bytes(sizeof(T), reinterpret_cast<char*>(&t));
            }
#endif
        }

    public:
        void load_binary(detail::fundamental_types expected, void* address,
            std::size_t const count)
        {
            if (HPX_UNLIKELY(count == 0))
                return;

            if (HPX_UNLIKELY(!enable_type_checking()))
            {
                expected = detail::fundamental_types::none;
            }

            std::size_t loaded =
                buffer_->window_.try_load(expected, address, count);
            if (loaded == 0)
            {
                loaded = buffer_->load_binary(expected, address, count);
            }
            size_ += loaded;
        }

        /// Reads \a count bytes written by save_binary_chunk into the memory
        /// at \a address.
        ///
        /// With \a allow_zero_copy_receive (and an archive whose chunks the
        /// networking layer fills in after de-serialization, see
        /// serialization::detail::allow_zero_copy_receive), nothing is copied
        /// here: the chunk is pointed at \a address, and the networking layer
        /// places the data there only after this function (and the load()
        /// that calls it) has returned. The memory at \a address must stay
        /// valid until then and must not be read before. A load() that uses
        /// the data (or that can't receive it into its final place, e.g.
        /// device memory) receives it into a staging buffer instead and
        /// registers the step that completes the object with
        /// serialization::detail::post_receive_actions: a parcel runs these
        /// steps once its data has arrived, and its action only after the
        /// last of them has finished. Without \a allow_zero_copy_receive (and
        /// for data below the zero-copy threshold, which isn't sent as a
        /// chunk) the data is complete when this function returns.
        ///
        /// \param expected The type of the data, checked by archives with
        ///                 type checking.
        /// \param address  Where the data goes.
        /// \param count    The number of bytes.
        /// \param allow_zero_copy_receive Whether the data may arrive at
        ///                 \a address after this function has returned.
        /// \param memory   Whether \a address refers to device memory: the
        ///                 networking layer receives into it then (see
        ///                 serialization_chunk::is_device_memory).
        /// \param may_arrive_later Whether the data may arrive after the
        ///                 de-serialization if a device transport moves it,
        ///                 also without zero-copy receive (as passed to
        ///                 output_archive::save_binary_chunk by the sender).
        void load_binary_chunk(detail::fundamental_types expected,
            void* address, std::size_t const count,
            bool const allow_zero_copy_receive,
            chunk_memory const memory = chunk_memory::host,
            bool const may_arrive_later = false)
        {
            if (HPX_UNLIKELY(count == 0))
                return;

            if (HPX_UNLIKELY(!enable_type_checking()))
            {
                expected = detail::fundamental_types::none;
            }

            if (HPX_UNLIKELY(enable_device_transport()) &&
                load_with_device_transport(address, count,
                    allow_zero_copy_receive || may_arrive_later))
            {
                return;
            }

            if (HPX_UNLIKELY(disable_data_chunking()))
            {
                // device memory must not be written on the host
                HPX_ASSERT(memory == chunk_memory::host);
                size_ += buffer_->load_binary(expected, address, count);
            }
            else
            {
                size_ += buffer_->load_binary_chunk(expected, address, count,
                    allow_zero_copy_receive && !disable_receive_data_chunking(),
                    memory);
            }
        }

        /// Whether the data of the next zero-copy chunk arrives through the
        /// archive's device transport (see
        /// detail::device_chunk_transport): then it is received into the
        /// memory handed to load_binary_chunk, device or host memory, after
        /// the de-serialization (as with zero-copy receive), also if the
        /// parcelport doesn't receive zero-copy chunks. An object asks this
        /// before choosing where its data goes, it then calls
        /// load_binary_chunk with allow_zero_copy_receive.
        [[nodiscard]] bool next_chunk_from_transport()
        {
            if (!enable_device_transport())
            {
                return false;
            }
            if (next_marker_ < 0)
            {
                std::uint8_t marker = 0;
                load(marker);
                next_marker_ = marker;
            }
            return next_marker_ == 1;
        }

    private:
        // The window may end before the data does. Not inlined to keep the
        // functions that load strings and arrays small.
        HPX_NOINLINE void check_bytes_left_slow(
            std::size_t const count, std::size_t const element_size) const
        {
            if (count > bytes_left() / element_size)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_archive::check_bytes_left",
                    "archive data binary stream is too short for {} elements",
                    count);
            }
        }

        HPX_NOINLINE void check_array_size_slow(
            std::size_t const count, std::size_t const element_size)
        {
            if (count <= bytes_left() / element_size)
            {
                return;
            }

            // the data may be sent separately from the archive
            if (!disable_data_chunking() &&
                count <=
                    (std::numeric_limits<std::size_t>::max)() / element_size &&
                buffer_->next_is_chunk(count * element_size))
            {
                return;
            }
            if (next_chunk_from_transport())
            {
                static_cast<void>(get_device_transport());
                return;
            }

            check_bytes_left_slow(count, element_size);
        }

        // throws if no device transport is configured
        [[nodiscard]] detail::device_transport const& get_device_transport()
        {
            auto const* transport =
                try_get_extra_data<detail::device_transport>();
            if (transport == nullptr || !transport->transport)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_archive::load_binary_chunk",
                    "the sender moves device memory through a device "
                    "transport, but none is configured here (see "
                    "hpx.parcel.device_conduit)");
            }
            return *transport;
        }

        // The counterpart of output_archive::save_with_device_transport:
        // reads the marker of the chunk and, if the sender's transport moves
        // its data, receives it through this side's transport as a transfer
        // step of the parcel (see post_receive_actions::add_transfer).
        // Returns whether the transport moves the data.
        // The chunk may be received into device memory or into a host
        // staging buffer, the transfer runs before the other steps (e.g. the
        // copy from the staging buffer).
        bool load_with_device_transport(void* address, std::size_t const count,
            bool const allow_zero_copy_receive)
        {
            std::uint8_t use_transport = 0;
            if (next_marker_ >= 0)
            {
                // read by next_chunk_from_transport
                use_transport = static_cast<std::uint8_t>(next_marker_);
                next_marker_ = -1;
            }
            else
            {
                load(use_transport);
            }
            if (use_transport == 0)
            {
                return false;
            }

            detail::device_chunk_descriptor descriptor;
            load(descriptor.source);
            load(descriptor.tag);
            load(descriptor.extra);

            auto const& transport = get_device_transport();

            // The data arrives after the de-serialization (the parcel's action
            // runs after the transfer), as with zero-copy receive: the object
            // loading it must not use it before.
            if (!allow_zero_copy_receive)
            {
                HPX_THROW_EXCEPTION(hpx::error::serialization_error,
                    "input_archive::load_binary_chunk",
                    "a chunk sent through a device transport can be "
                    "received only by an object that doesn't use the data "
                    "while it is de-serialized");
            }

            get_extra_data<detail::post_receive_actions>().add_transfer(
                [transport = transport.transport, descriptor, address, count](
                    detail::post_receive_actions::done_type done) {
                    transport->recv(descriptor, address, count,
                        [done = HPX_MOVE(done)](std::exception_ptr error) {
                            done(HPX_MOVE(error));
                        });
                });
            return true;
        }

        detail::input_container_holder buffer_;
        bool filtered_ = false;

        // the marker of the next chunk if next_chunk_from_transport has read
        // it, else -1
        int next_marker_ = -1;
    };
}    // namespace hpx::serialization

#include <hpx/config/warnings_suffix.hpp>
