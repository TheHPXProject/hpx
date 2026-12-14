//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <functional>
#include <memory>
#endif

namespace hpx::serialization::detail {

    // What an archive stores in place of a chunk of device memory that a
    // transport moves (see device_chunk_transport); the transport defines
    // the meaning of the values (e.g. the sending locality and a tag, and
    // in 'extra' what else the receiver needs, such as the sending GPU).
    HPX_CXX_CORE_EXPORT struct device_chunk_descriptor
    {
        std::uint64_t source = 0;
        std::uint64_t tag = 0;
        std::uint64_t extra = 0;
    };

    // Moves the data of zero-copy chunks of device memory between the two
    // ends of an archive on its own, outside of the archive (e.g. over UCX or
    // NCCL), the archive carries only a descriptor for each of them. The
    // parcel layer attaches one to the archives of the parcels it sends to a
    // destination such a transport reaches, and to the archives it receives,
    // and sets archive_flags::enable_device_transport on the former. The
    // archives call it from save_binary_chunk and load_binary_chunk for
    // chunks marked as device memory (chunk_memory::device), never while
    // preprocessing.
    HPX_CXX_CORE_EXPORT class device_chunk_transport
    {
    public:
        device_chunk_transport() = default;
        device_chunk_transport(device_chunk_transport const&) = delete;
        device_chunk_transport& operator=(
            device_chunk_transport const&) = delete;
        virtual ~device_chunk_transport() = default;

        // Sending side: describes 'size' bytes of device memory at 'p' for
        // the destination of the archive. A transport may queue the send
        // until start_sends() is called after serialization succeeds.
        // The memory stays valid until the transport has sent the data (the
        // parcel layer keeps the sent objects alive through the transport).
        [[nodiscard]] virtual device_chunk_descriptor send(
            void const* p, std::size_t size) = 0;

        // Commit any deferred sends after the archive and its message header
        // have been completed. Other transports send in send() and need no
        // separate step.
        virtual void start_sends() noexcept {}

        // Sending side: the archive has a chunk of host memory the transport
        // would move if it were ready to for the destination
        // (archive_flags::host_transport_pending); called once per archive.
        // The transport may get ready (e.g. check that it reaches the
        // destination), the chunk goes with the archive meanwhile.
        virtual void host_chunk_waiting() {}

        // Receiving side: receives the data described by 'descriptor' into
        // 'size' bytes of memory at 'p' and calls 'done' once it has arrived
        // (with the error if it failed). It is started as one of the steps of
        // the parcel that de-serialized the chunk
        // (post_receive_actions::add_transfer): the parcel's action runs
        // after 'done' has been called, not at all if it failed.
        virtual void recv(device_chunk_descriptor const& descriptor, void* p,
            std::size_t size, std::function<void(std::exception_ptr)> done) = 0;
    };

    // The smallest chunk of host memory a transport moves in archives with
    // archive_flags::enable_host_transport (for objects that allow it, see
    // output_archive::save_binary_chunk): one value for destinations on the
    // sender's node (archive_flags::host_transport_same_node) and one for
    // the others, the same in all archives of a process with the same flags
    // (the preprocessing pass and the serialization of a parcel get the same
    // flags, so they decide alike). Set by the parcel layer at startup; by
    // default no host chunk is moved.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::size_t host_transport_threshold(
        bool same_node) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_host_transport_threshold(
        bool same_node, std::size_t threshold) noexcept;

    // The transport of an archive (extra data); none if 'transport' is
    // empty.
    HPX_CXX_CORE_EXPORT struct device_transport
    {
        std::shared_ptr<device_chunk_transport> transport;
    };
}    // namespace hpx::serialization::detail

// This is explicitly instantiated to ensure that the id is stable across shared
// libraries.
template <>
struct hpx::util::extra_data_helper<
    hpx::serialization::detail::device_transport>
{
    HPX_CORE_EXPORT static extra_data_id_type id() noexcept;
    static void reset(serialization::detail::device_transport* p) noexcept
    {
        p->transport.reset();
    }
};
