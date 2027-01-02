//  Copyright (c) 2023-2024 Jiakun Yan
//  Copyright (c) 2014-2015 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_LCI)

#include <hpx/parcelport_lci/parcelport_lci.hpp>
#include <hpx/parcelport_lci/receiver_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#include <system_error>
#include <utility>
#include <vector>
#endif

namespace hpx::parcelset::policies::lci {
    struct receiver_connection_sendrecv
      : public std::enable_shared_from_this<receiver_connection_sendrecv>
    {
        struct return_t
        {
            bool isDone;
            ::lci::comp_t completion;
        };

    public:
        receiver_connection_sendrecv(int dst, parcelset::parcelport* pp);
        ~receiver_connection_sendrecv() {}
        void load(char* header_buffer);
        return_t receive();
        void done();

    private:
        enum class connection_state
        {
            initialized,
            rcvd_transmission_chunks,
            rcvd_data,
            rcvd_chunks,
            locked
        };
        return_t unified_recv(void* address, size_t length);
        return_t receive_transmission_chunks();
        return_t receive_data();
        return_t receive_chunks();
        void receive_chunks_zc_preprocess();
        return_t receive_chunks_zc();
        return_t receive_chunks_nzc();
        // the state of this connection
        std::atomic<connection_state> state;
        size_t recv_chunks_idx;
        size_t recv_zero_copy_chunks_idx;
        // related information about this connection
        hpx::chrono::high_resolution_timer timer_;
        int dst_rank;
        bool need_recv_data;
        bool need_recv_tchunks;
        ::lci::tag_t tag;
        ::lci::tag_t original_tag;
        receiver_base::buffer_type buffer;
        std::vector<parcelset::parcel> parcels_;
        std::vector<parcelset::parcel_data_type> chunk_buffers_;
        bool dropped_zero_copy_ = false;
        parcelport* pp_;
        parcelport::device_t* device_p;
        std::shared_ptr<receiver_connection_sendrecv>* sharedPtr_p;
        // for profiling
        LCT_time_t conn_start_time;
    };
}    // namespace hpx::parcelset::policies::lci

#endif
