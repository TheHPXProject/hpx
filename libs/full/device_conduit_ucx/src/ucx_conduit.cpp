//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_DEVICE_CONDUIT_UCX)
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/config_registry.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/plugin_factories.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/device_conduit_ucx/ucx_conduit.hpp>

#include <ucp/api/ucp.h>

#if defined(HPX_HAVE_CUDA)
#include <cuda.h>
#include <cuda_runtime_api.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace hpx::parcelset { namespace {

    // the UCX library this process loaded, and the one HPX was built
    // with, for hpx::complete_version()
    std::string ucx_library_version()
    {
        unsigned major = 0;
        unsigned minor = 0;
        unsigned release = 0;
        ucp_get_version(&major, &minor, &release);
        return hpx::util::format("V{}.{}.{} (built with V{}.{})", major, minor,
            release, UCP_API_MAJOR, UCP_API_MINOR);
    }

    config_registry::add_library_version_helper register_ucx_version{
        {"UCX", &ucx_library_version}};
}}    // namespace hpx::parcelset

namespace hpx::parcelset::device_conduits {

    namespace detail {

        // the completion of a send (the 'user_data' of the UCX request),
        // and for a tracked send (see ucx_conduit::tracked_sends_) its
        // endpoint
        struct send_state
        {
            hpx::move_only_function<void(std::exception_ptr)> sent;
            ucx_conduit* conduit = nullptr;
            std::uint32_t locality_id = 0;
            std::uint64_t generation = 0;
            bool tracked = false;
            // the data of a tracked send, kept until UCX has finished it
            std::shared_ptr<void> keep_alive;
        };
    }    // namespace detail

    namespace {

        // the functions the errors name
        constexpr char const conduit_ctor[] =
            "hpx::parcelset::device_conduits::ucx_conduit::ucx_conduit";
        constexpr char const conduit_endpoint[] =
            "hpx::parcelset::device_conduits::ucx_conduit::endpoint";
        constexpr char const conduit_send[] =
            "hpx::parcelset::device_conduits::ucx_conduit::send_impl";
        constexpr char const conduit_recv[] =
            "hpx::parcelset::device_conduits::ucx_conduit::recv_impl";

        void check_status(
            ucs_status_t const status, char const* what, char const* function)
        {
            if (status != UCS_OK)
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error, function,
                    "{} failed: {}", what, ucs_status_string(status));
            }
        }

        // the error of a UCX operation (from callbacks, which can't throw)
        std::exception_ptr make_error(
            ucs_status_t const status, char const* what, char const* function)
        {
            return std::make_exception_ptr(
                hpx::exception(hpx::error::network_error,
                    std::string(function) + ": " + what +
                        " failed: " + ucs_status_string(status)));
        }

        // the UCX tag of a chunk: the sending locality and the descriptor's
        // tag (unique for it)
        constexpr std::uint64_t make_tag(
            serialization::detail::device_chunk_descriptor const& d) noexcept
        {
            return (d.source << 48) | (d.tag & ((std::uint64_t(1) << 48) - 1));
        }

        constexpr ucp_tag_t full_tag_mask = ~ucp_tag_t(0);

        // The tag holds 16 bits of the sending locality: transfers from
        // localities with larger ids would be matched to the wrong chunks,
        // they fail instead.
        std::exception_ptr check_source(
            serialization::detail::device_chunk_descriptor const& d,
            char const* function)
        {
            if ((d.source >> 16) == 0)
            {
                return nullptr;
            }
            return std::make_exception_ptr(
                hpx::exception(hpx::error::network_error,
                    std::string(function) +
                        ": the UCX conduit supports locality ids up to "
                        "65535, not " +
                        std::to_string(d.source)));
        }

        // the completion of a receive (the 'user_data' of the UCX request)
        struct recv_state
        {
            std::function<void(std::exception_ptr)> done;
            ucx_conduit* conduit = nullptr;
        };

        void send_callback(
            void* request, ucs_status_t const status, void* user_data)
        {
            // done with UCX before the completion: once all sends have
            // completed, the conduit may be destroyed
            auto* state = static_cast<detail::send_state*>(user_data);
            ucx_conduit* conduit = state->conduit;
            ucp_request_free(request);
            if (state->tracked && !conduit->untrack_send(state))
            {
                // the conduit has failed it already (its locality was
                // removed): release its data, outside of UCX (as the
                // completion would)
                conduit->defer([keep_alive = HPX_MOVE(state->keep_alive)] {});
                delete state;
                return;
            }
            auto sent = HPX_MOVE(state->sent);
            delete state;

            // a failed send is reported (its parcel has left already); run
            // outside of UCX (see ucx_conduit::defer)
            std::exception_ptr error = status == UCS_OK ?
                nullptr :
                make_error(status, "ucp_tag_send_nbx", conduit_send);
            conduit->defer(
                [sent = HPX_MOVE(sent), error = HPX_MOVE(error)]() mutable {
                    sent(HPX_MOVE(error));
                });
        }

        void recv_callback(void* request, ucs_status_t const status,
            ucp_tag_recv_info_t const*, void* user_data)
        {
            // done with UCX before the completion (see send_callback)
            auto* state = static_cast<recv_state*>(user_data);
            auto done = HPX_MOVE(state->done);
            ucx_conduit* conduit = state->conduit;
            delete state;
            ucp_request_free(request);

            // a failed receive fails the parcel (it isn't run); run outside
            // of UCX (see ucx_conduit::defer)
            std::exception_ptr error = status == UCS_OK ?
                nullptr :
                make_error(status, "ucp_tag_recv_nbx", conduit_recv);
            conduit->defer(
                [done = HPX_MOVE(done), error = HPX_MOVE(error)]() mutable {
                    done(HPX_MOVE(error));
                });
        }

        // a peer failed (with UCP_ERR_HANDLING_MODE_PEER): the transfers to
        // it fail and are reported, the endpoint isn't used successfully any
        // more
        void endpoint_error(
            void* arg, ucp_ep_h, ucs_status_t const status) noexcept
        {
            LPT_(warning).format(
                "ucx_conduit: the endpoint to locality {} failed: {}",
                static_cast<std::uint32_t>(
                    reinterpret_cast<std::uintptr_t>(arg)),
                ucs_status_string(status));
        }

        // UCX registers CUDA memory for the network (DMA-BUF) with the CUDA
        // context current on the calling OS thread, which an HPX worker thread
        // may not have: the GPU of the memory at 'p' (or -1)
        int device_of([[maybe_unused]] void const* p) noexcept
        {
#if defined(HPX_HAVE_CUDA)
            int device = -1;
            if (cuPointerGetAttribute(&device,
                    CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL,
                    reinterpret_cast<CUdeviceptr>(p)) == CUDA_SUCCESS)
            {
                return device;
            }
#endif
            return -1;
        }

        // makes the primary context of 'device' current on this OS thread if
        // it has none (it stays current, there is nothing to restore)
        void ensure_context([[maybe_unused]] int const device) noexcept
        {
#if defined(HPX_HAVE_CUDA)
            CUcontext current = nullptr;
            if (device >= 0 && cuCtxGetCurrent(&current) == CUDA_SUCCESS &&
                current == nullptr && cudaSetDevice(device) != cudaSuccess)
            {
                (void) cudaGetLastError();
            }
#endif
        }

        // the conduit of this locality, if it is the UCX conduit
        ucx_conduit* this_conduit()
        {
            device_conduit* conduit = get_device_conduit();
            if (conduit == nullptr ||
                conduit->name() != ucx_conduit::name_impl())
            {
                HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                    "hpx::parcelset::device_conduits::"
                    "ucx_conduit_worker_address",
                    "the UCX device conduit isn't used here (see "
                    "hpx.parcel.device_conduit)");
            }
            return static_cast<ucx_conduit*>(conduit);
        }
    }    // namespace

    namespace detail {

        // what the endpoints of the others to this locality are created
        // from: the node it runs on (this_node_identity) and the address of
        // its worker
        struct ucx_worker_info
        {
            std::uint64_t node = 0;
            std::vector<char> address;

            template <typename Archive>
            void serialize(Archive& ar, unsigned)
            {
                // clang-format off
                ar & node & address;
                // clang-format on
            }
        };
    }    // namespace detail

    // the worker of this locality (for the endpoints of the others)
    detail::ucx_worker_info ucx_conduit_worker_address()
    {
        return {this_node_identity(), this_conduit()->worker_address()};
    }
}    // namespace hpx::parcelset::device_conduits

HPX_PLAIN_ACTION(hpx::parcelset::device_conduits::ucx_conduit_worker_address,
    ucx_conduit_worker_address_action)

namespace hpx::parcelset::device_conduits {

    ///////////////////////////////////////////////////////////////////////////
    void ucx_conduit::config_defaults(std::vector<std::string>& ini)
    {
        ini.emplace_back("[hpx.parcel.conduit.ucx]");
        // UCX's rendezvous (zero-copy) protocol from this size on, unless
        // HPX_DEVICE_CONDUIT_UCX_RNDV_THRESH is set
        ini.emplace_back(
            "rndv_thresh = ${HPX_PARCEL_CONDUIT_UCX_RNDV_THRESH:16384}");
        // the error handling of the endpoints (all localities use the same):
        // 'peer' reports a failed or departed peer and closes the endpoints
        // at shutdown without flushing them, 'none' lets UCX stage device
        // memory through host memory with its pipelined protocol where the
        // network can't access device memory (no GPUDirect RDMA), but a peer
        // leaving with transfers in flight may hang the others
        ini.emplace_back(
            "error_handling = ${HPX_PARCEL_CONDUIT_UCX_ERROR_HANDLING:peer}");
        // with error_handling 'peer', the error handling of the endpoints to
        // localities on the same node: UCX doesn't use shared memory for
        // endpoints with peer error handling, 'none' lets it (the conduit
        // fails the sends to a removed locality itself)
        ini.emplace_back("same_node_error_handling = "
                         "${HPX_PARCEL_CONDUIT_UCX_SAME_NODE_ERROR_HANDLING:"
                         "none}");
    }

    ucx_conduit::ucx_conduit(util::runtime_configuration const& cfg)
    {
        // the conduit's UCX configuration: UCX_* (shared with a UCX based
        // MPI library), HPX_DEVICE_CONDUIT_UCX_* for the conduit only (UCX
        // reads the settings of memory domains and transports from UCX_*
        // only)
        if (std::string const error_handling =
                cfg.get_entry("hpx.parcel.conduit.ucx.error_handling", "peer");
            error_handling == "none")
        {
            peer_errors_ = false;
        }
        else if (error_handling != "peer")
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, conduit_ctor,
                "hpx.parcel.conduit.ucx.error_handling must be 'peer' or "
                "'none', not '{}'",
                error_handling);
        }
        if (std::string const error_handling = cfg.get_entry(
                "hpx.parcel.conduit.ucx.same_node_error_handling", "none");
            error_handling == "peer")
        {
            same_node_peer_errors_ = true;
        }
        else if (error_handling != "none")
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, conduit_ctor,
                "hpx.parcel.conduit.ucx.same_node_error_handling must be "
                "'peer' or 'none', not '{}'",
                error_handling);
        }

        ucp_config_t* config = nullptr;
        check_status(ucp_config_read("HPX_DEVICE_CONDUIT", nullptr, &config),
            "ucp_config_read", conduit_ctor);

        if (std::getenv("HPX_DEVICE_CONDUIT_UCX_RNDV_THRESH") == nullptr)
        {
            std::string const rndv_thresh =
                cfg.get_entry("hpx.parcel.conduit.ucx.rndv_thresh", "16384");
            ucs_status_t const status =
                ucp_config_modify(config, "RNDV_THRESH", rndv_thresh.c_str());
            if (status != UCS_OK)
            {
                ucp_config_release(config);
                check_status(
                    status, "ucp_config_modify(RNDV_THRESH)", conduit_ctor);
            }
        }

        ucp_params_t params;
        std::memset(&params, 0, sizeof(params));
        params.field_mask = UCP_PARAM_FIELD_FEATURES;
        params.features = UCP_FEATURE_TAG;

        ucs_status_t const status = ucp_init(&params, config, &context_);
        ucp_config_release(config);
        check_status(status, "ucp_init", conduit_ctor);

        // HPX threads send and receive from any OS thread
        ucp_worker_params_t worker_params;
        std::memset(&worker_params, 0, sizeof(worker_params));
        worker_params.field_mask = UCP_WORKER_PARAM_FIELD_THREAD_MODE;
        worker_params.thread_mode = UCS_THREAD_MODE_MULTI;
        if (ucs_status_t const s =
                ucp_worker_create(context_, &worker_params, &worker_);
            s != UCS_OK)
        {
            ucp_cleanup(context_);
            check_status(s, "ucp_worker_create", conduit_ctor);
        }

        // UCX may provide less than requested (a UCX built without
        // multithreading support)
        ucp_worker_attr_t worker_attr;
        std::memset(&worker_attr, 0, sizeof(worker_attr));
        worker_attr.field_mask = UCP_WORKER_ATTR_FIELD_THREAD_MODE;
        if (ucs_status_t const s = ucp_worker_query(worker_, &worker_attr);
            s != UCS_OK || worker_attr.thread_mode != UCS_THREAD_MODE_MULTI)
        {
            ucp_worker_destroy(worker_);
            ucp_cleanup(context_);
            check_status(s != UCS_OK ? s : UCS_ERR_UNSUPPORTED,
                "ucp_worker_create (UCS_THREAD_MODE_MULTI, a UCX built with "
                "--enable-mt is required)",
                conduit_ctor);
        }

        ucp_address_t* address = nullptr;
        std::size_t address_length = 0;
        if (ucs_status_t const s =
                ucp_worker_get_address(worker_, &address, &address_length);
            s != UCS_OK)
        {
            ucp_worker_destroy(worker_);
            ucp_cleanup(context_);
            check_status(s, "ucp_worker_get_address", conduit_ctor);
        }
        auto const* begin = reinterpret_cast<char const*>(address);
        address_.assign(begin, begin + address_length);
        ucp_worker_release_address(worker_, address);
    }

    ucx_conduit::~ucx_conduit()
    {
        // The conduit is destroyed only after drain() has seen all sends
        // finish, and a send finishes only after its endpoint's future has
        // become ready. The future of an endpoint without sends may not be
        // ready: its locality hasn't told the address of its worker (see
        // is_in_use).
        //
        // The peers may have shut down already: close the endpoints without
        // flushing them (UCX allows this only for endpoints created with
        // UCP_ERR_HANDLING_MODE_PEER). Without peer error handling, flush
        // them: this waits for the peers to acknowledge the close, for at
        // most a second (a peer that is gone doesn't). (Endpoints of removed
        // localities still closing are in closing_.)
        for (auto& [locality_id, entry] : endpoints_)
        {
            auto const& ep = entry.ep;
            if (ep.is_ready() && !ep.has_exception())
            {
                connection const& c = ep.get();
                close_endpoint(c.ep, locality_id, c.peer_errors);
            }
        }
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(1);
        for (ucs_status_ptr_t const request : closing_)
        {
            ucs_status_t status;
            while ((status = ucp_request_check_status(request)) ==
                    UCS_INPROGRESS &&
                std::chrono::steady_clock::now() < deadline)
            {
                ucp_worker_progress(worker_);
            }
            if (status != UCS_OK)
            {
                LPT_(warning).format(
                    "ucx_conduit: closing an endpoint failed: {}",
                    status == UCS_INPROGRESS ? "the peer didn't respond" :
                                               ucs_status_string(status));
            }
            // (released by UCX once done, the worker is destroyed below)
            ucp_request_free(request);
        }
        closing_.clear();
        endpoints_.clear();

        // what closing the endpoints has completed
        run_completions();

        // (the sends the conduit has failed and UCX hasn't finished may
        // complete when the worker is destroyed, releasing their data;
        // otherwise their data isn't released)
        ucp_worker_destroy(worker_);
        run_completions();
        ucp_cleanup(context_);
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace {

        // Whether 'conduit' (which may have been destroyed) is still used.
        //
        // The answer of a locality asked for the address of its worker may
        // come at any time, or never (its process may be frozen). No HPX
        // thread may wait for it: a runtime that stops (hpx::disconnect)
        // waits for its threads first. What needs the answer is attached to
        // the futures instead, runs on the thread that makes them ready
        // (launch::sync: once the thread manager has stopped no thread can be
        // created anymore), and has to ask this before it uses the conduit.
        // The parcelports, which bring the answer, have stopped before the
        // conduit isn't used anymore.
        bool is_in_use(ucx_conduit const* conduit) noexcept
        {
            return get_device_conduit() == conduit;
        }

        // the flush checking that the conduit reaches a locality
        struct host_check_state
        {
            ucx_conduit* conduit = nullptr;
            std::uint32_t locality_id = 0;
            std::uint64_t check = 0;
        };

        void host_check_callback(
            void* request, ucs_status_t const status, void* user_data)
        {
            auto* state = static_cast<host_check_state*>(user_data);
            ucx_conduit* conduit = state->conduit;
            std::uint32_t const locality_id = state->locality_id;
            std::uint64_t const check = state->check;
            delete state;
            ucp_request_free(request);

            conduit->defer([conduit, locality_id, check, status]() {
                if (status != UCS_OK)
                {
                    LPT_(warning).format(
                        "ucx_conduit: host chunks to locality {} go through "
                        "the parcelport: the conduit doesn't reach it ({})",
                        locality_id, ucs_status_string(status));
                }
                conduit->host_check_done(locality_id, check, status == UCS_OK);
            });
        }
    }    // namespace

    bool ucx_conduit::host_chunks_ready_impl(
        std::uint32_t const locality_id) noexcept
    {
        std::lock_guard<std::mutex> l(host_checks_mtx_);
        auto const it = host_checks_.find(locality_id);
        return it != host_checks_.end() &&
            it->second.state == host_reach::reachable;
    }

    void ucx_conduit::prepare_host_chunks_impl(
        std::uint32_t const locality_id) noexcept
    {
        std::uint64_t check = 0;
        {
            std::lock_guard<std::mutex> l(host_checks_mtx_);
            if (host_checks_.contains(locality_id))
            {
                return;    // checked or being checked
            }

            // the endpoint is created by an action: not before the runtime
            // runs
            if (!hpx::is_running())
            {
                return;
            }
            try
            {
                check = ++host_check_ids_;
                host_checks_.emplace(
                    locality_id, host_check{host_reach::checking, check});
            }
            catch (...)
            {
                return;    // asked again with the next host chunk
            }
        }

        // check it (the first time a message to it has a host chunk, so the
        // locality runs): host chunks go through the parcelport meanwhile
        try
        {
            check_host_reach(locality_id, check);
        }
        catch (...)
        {
            host_check_done(locality_id, check, false);
        }
    }

    void ucx_conduit::check_host_reach(
        std::uint32_t const locality_id, std::uint64_t const check)
    {
        auto [ep, generation] = endpoint(locality_id);

        // (the future of the continuation isn't needed)
        hpx::future<void> const checking = ep.then(hpx::launch::sync,
            [this, locality_id, check, generation = generation](
                hpx::shared_future<connection>&& f) {
                if (!is_in_use(this))
                {
                    return;
                }
                if (f.has_exception())
                {
                    LPT_(warning).format(
                        "ucx_conduit: host chunks to locality {} go through "
                        "the parcelport: the conduit doesn't reach it ({})",
                        locality_id,
                        hpx::get_error_what(f.get_exception_ptr()));
                    host_check_done(locality_id, check, false);
                    return;
                }
                flush_endpoint(locality_id, generation, f.get().ep, check);
            });
        HPX_UNUSED(checking);
    }

    void ucx_conduit::flush_endpoint(std::uint32_t const locality_id,
        std::uint64_t const generation, ucp_ep* ep, std::uint64_t const check)
    {
        // a flush finishes once the endpoint is connected (or fails if the
        // peer can't be reached)
        auto* state = new host_check_state{this, locality_id, check};
        ucp_request_param_t param;
        std::memset(&param, 0, sizeof(param));
        param.op_attr_mask =
            UCP_OP_ATTR_FIELD_CALLBACK | UCP_OP_ATTR_FIELD_USER_DATA;
        param.cb.send = &host_check_callback;
        param.user_data = state;

        // the endpoint is valid while it is in endpoints_ (see start_send)
        bool removed = true;
        ucs_status_ptr_t request = nullptr;
        {
            std::lock_guard<hpx::spinlock> l(endpoints_mtx_);
            if (auto const it = endpoints_.find(locality_id);
                it != endpoints_.end() && it->second.generation == generation)
            {
                removed = false;
                request = ucp_ep_flush_nbx(ep, &param);
            }
        }

        if (removed || UCS_PTR_IS_ERR(request))
        {
            delete state;
            host_check_done(locality_id, check, false);
        }
        else if (request == nullptr)
        {
            // flushed right away, the callback isn't called
            delete state;
            host_check_done(locality_id, check, true);
        }
    }

    void ucx_conduit::host_check_done(std::uint32_t const locality_id,
        std::uint64_t const check, bool const reachable) noexcept
    {
        // only the locality's current check: one of an endpoint removed
        // since (the locality connected again) changes nothing
        std::lock_guard<std::mutex> l(host_checks_mtx_);
        if (auto const it = host_checks_.find(locality_id);
            it != host_checks_.end() && it->second.id == check &&
            it->second.state == host_reach::checking)
        {
            it->second.state =
                reachable ? host_reach::reachable : host_reach::unreachable;
        }
    }

    void ucx_conduit::defer(hpx::move_only_function<void()> completion)
    {
        std::lock_guard<std::mutex> l(completions_mtx_);
        completions_.push_back(HPX_MOVE(completion));
    }

    bool ucx_conduit::run_completions()
    {
        std::vector<hpx::move_only_function<void()>> completions;
        {
            std::lock_guard<std::mutex> l(completions_mtx_);
            completions.swap(completions_);
        }
        for (auto& completion : completions)
        {
            completion();
        }
        return !completions.empty();
    }

    ///////////////////////////////////////////////////////////////////////////
    ucx_conduit::endpoint_entry ucx_conduit::endpoint(
        std::uint32_t const locality_id)
    {
        hpx::promise<connection> connected;
        endpoint_entry entry;
        {
            std::lock_guard<hpx::spinlock> l(endpoints_mtx_);
            if (auto const it = endpoints_.find(locality_id);
                it != endpoints_.end())
            {
                return it->second;
            }
            entry = {connected.get_future().share(), ++generation_};
            endpoints_.emplace(locality_id, entry);
        }

        // the first message to this locality: fetch the address of its
        // worker (on an HPX thread, not in the serialization of a parcel),
        // and create the endpoint once it is here (see is_in_use)
        try
        {
            hpx::future<detail::ucx_worker_info> info(hpx::async(
                [locality_id]() -> hpx::future<detail::ucx_worker_info> {
                    return hpx::async(ucx_conduit_worker_address_action(),
                        naming::get_id_from_locality_id(locality_id));
                }));
            hpx::future<void> const connecting = info.then(hpx::launch::sync,
                [this, locality_id, generation = entry.generation,
                    connected = HPX_MOVE(connected)](
                    hpx::future<detail::ucx_worker_info>&& f) mutable {
                    try
                    {
                        if (!is_in_use(this))
                        {
                            HPX_THROW_EXCEPTION(hpx::error::network_error,
                                conduit_endpoint,
                                "the conduit was stopped while connecting to "
                                "locality {}",
                                locality_id);
                        }
                        connected.set_value(
                            connect(locality_id, generation, f.get()));
                    }
                    catch (...)
                    {
                        connected.set_exception(std::current_exception());
                    }
                });
            HPX_UNUSED(connecting);
        }
        catch (...)
        {
            // the promise is gone, which has failed the endpoint
            LPT_(warning).format(
                "ucx_conduit: can't ask locality {} for its address: {}",
                locality_id, hpx::get_error_what(std::current_exception()));
        }
        return entry;
    }

    ucx_conduit::connection ucx_conduit::connect(
        std::uint32_t const locality_id, std::uint64_t const generation,
        detail::ucx_worker_info const& info)
    {
        ucp_ep_params_t params;
        std::memset(&params, 0, sizeof(params));
        // peer error handling: a failed or departed peer fails the
        // transfers to it instead of hanging them, and the endpoint
        // can be closed without flushing it (at shutdown). UCX then
        // doesn't use its pipelined staging protocol for device
        // memory, which makes transfers without GPUDirect RDMA
        // several times slower (hpx.parcel.conduit.ucx.error_handling),
        // and no shared memory to a locality on the same node: those
        // endpoints have none (the localities agree on it, both see
        // the same node), unless
        // hpx.parcel.conduit.ucx.same_node_error_handling is 'peer'
        bool const same_node =
            info.node != 0 && info.node == this_node_identity();
        connection c;
        c.peer_errors = peer_errors_ && (!same_node || same_node_peer_errors_);
        params.field_mask = UCP_EP_PARAM_FIELD_REMOTE_ADDRESS |
            UCP_EP_PARAM_FIELD_ERR_HANDLING_MODE;
        if (c.peer_errors)
        {
            params.field_mask |= UCP_EP_PARAM_FIELD_ERR_HANDLER;
            params.err_mode = UCP_ERR_HANDLING_MODE_PEER;
            params.err_handler.cb = &endpoint_error;
            params.err_handler.arg = reinterpret_cast<void*>(
                static_cast<std::uintptr_t>(locality_id));
        }
        else
        {
            params.err_mode = UCP_ERR_HANDLING_MODE_NONE;
        }
        params.address =
            reinterpret_cast<ucp_address_t const*>(info.address.data());

        check_status(ucp_ep_create(worker_, &params, &c.ep), "ucp_ep_create",
            conduit_endpoint);

        // the locality may have been removed while connecting: its
        // endpoint isn't used, close it right away
        bool removed = true;
        {
            std::lock_guard<hpx::spinlock> ll(endpoints_mtx_);
            if (auto const it = endpoints_.find(locality_id);
                it != endpoints_.end() && it->second.generation == generation)
            {
                removed = false;
            }
        }
        if (!removed)
        {
            return c;
        }
        close_endpoint(c.ep, locality_id, false);
        HPX_THROW_EXCEPTION(hpx::error::network_error, conduit_endpoint,
            "locality {} was removed while connecting to it", locality_id);
    }

    void ucx_conduit::close_endpoint(
        ucp_ep* ep, std::uint32_t const locality_id, bool const force)
    {
        // A flushed close finishes the sends in flight first (a locality
        // leaving still receives what was sent to it before), with peer
        // error handling it fails if the peer is gone. A forced close (only
        // with peer error handling) cancels them.
        HPX_ASSERT(!force || peer_errors_);
        ucp_request_param_t param;
        std::memset(&param, 0, sizeof(param));
        param.op_attr_mask = UCP_OP_ATTR_FIELD_FLAGS;
        param.flags = force ? UCP_EP_CLOSE_FLAG_FORCE : 0;
        ucs_status_ptr_t const request = ucp_ep_close_nbx(ep, &param);
        if (UCS_PTR_IS_ERR(request))
        {
            LPT_(warning).format(
                "ucx_conduit: closing the endpoint to locality {} failed: {}",
                locality_id, ucs_status_string(UCS_PTR_STATUS(request)));
        }
        else if (request != nullptr)
        {
            std::lock_guard<hpx::spinlock> l(endpoints_mtx_);
            closing_.push_back(request);
        }
    }

    void ucx_conduit::locality_removed_impl(
        std::uint32_t const locality_id, bool const forced) noexcept
    {
        // a locality connecting later with the same id is checked again
        {
            std::lock_guard<std::mutex> l(host_checks_mtx_);
            host_checks_.erase(locality_id);
        }

        hpx::shared_future<connection> ep;
        std::uint64_t generation = 0;
        {
            std::lock_guard<hpx::spinlock> l(endpoints_mtx_);
            auto const it = endpoints_.find(locality_id);
            if (it == endpoints_.end())
            {
                return;
            }
            ep = HPX_MOVE(it->second.ep);
            generation = it->second.generation;
            endpoints_.erase(it);
        }
        if (ep.is_ready())
        {
            if (!ep.has_exception())
            {
                release_endpoint(ep.get(), locality_id, generation, forced);
            }
            return;
        }

        // still being created: connect() closes it if it sees the locality
        // removed (its future then holds an exception), otherwise it is
        // closed here once created
        try
        {
            hpx::future<void> const closing = ep.then(hpx::launch::sync,
                [this, locality_id, generation, forced](
                    hpx::shared_future<connection>&& f) noexcept {
                    if (is_in_use(this) && !f.has_exception())
                    {
                        release_endpoint(
                            f.get(), locality_id, generation, forced);
                    }
                });
            HPX_UNUSED(closing);
        }
        catch (...)
        {
            LPT_(warning).format("ucx_conduit: the endpoint to the removed "
                                 "locality {} can't be closed: {}",
                locality_id, hpx::get_error_what(std::current_exception()));
        }
    }

    void ucx_conduit::release_endpoint(connection const c,
        std::uint32_t const locality_id, std::uint64_t const generation,
        bool const forced) noexcept
    {
        // once the endpoint is out of endpoints_, sends that haven't
        // started fail (start_send). The ones in flight finish before the
        // endpoint is closed (a locality leaving still needs them), or fail
        // if the locality is gone (with peer error handling). A locality
        // disconnected with hpx::force_disconnect doesn't need them, and may
        // be gone: they are cancelled (with peer error handling).
        //
        // Without peer error handling where hpx.parcel.conduit.ucx.
        // error_handling is 'peer' (a locality on the same node), UCX
        // neither fails nor cancels them: the conduit fails them (UCX may
        // still read their data: the send keeps it until UCX has finished
        // it, see send_callback), for a locality disconnected right away,
        // for one that left after a second (its sends to a locality still
        // there have finished by then). The endpoint is flushed: if its
        // locality is gone, it stays in closing_ until the conduit is
        // destroyed.
        if (peer_errors_ && !c.peer_errors)
        {
            bool queued = false;
            if (!forced)
            {
                std::lock_guard<std::mutex> l(tracked_mtx_);
                try
                {
                    leaving_.push_back({locality_id, generation,
                        std::chrono::steady_clock::now() +
                            std::chrono::seconds(1)});
                    has_leaving_.store(true, std::memory_order_release);
                    queued = true;
                }
                catch (...)    // NOLINT(bugprone-empty-catch)
                {
                    // fails them now
                }
            }
            if (!queued)
            {
                fail_tracked_sends(locality_id, generation);
            }
        }
        close_endpoint(c.ep, locality_id, forced && c.peer_errors);
    }

    void ucx_conduit::fail_tracked_sends(std::uint32_t const locality_id,
        std::uint64_t const generation) noexcept
    {
        std::vector<hpx::move_only_function<void(std::exception_ptr)>> failed;
        {
            std::lock_guard<std::mutex> l(tracked_mtx_);
            for (auto it = tracked_sends_.begin(); it != tracked_sends_.end();)
            {
                detail::send_state* state = *it;
                if (state->locality_id != locality_id ||
                    state->generation != generation)
                {
                    ++it;
                    continue;
                }
                // the state stays with UCX's request (send_callback
                // releases it)
                try
                {
                    failed.push_back(HPX_MOVE(state->sent));
                }
                catch (...)
                {
                    ++it;
                    continue;    // finishes when UCX completes it
                }
                it = tracked_sends_.erase(it);
            }
        }
        if (failed.empty())
        {
            return;
        }

        LPT_(warning).format("ucx_conduit: {} sends to the removed locality "
                             "{} on this node are failed",
            failed.size(), locality_id);
        for (auto& sent : failed)
        {
            defer([sent = HPX_MOVE(sent), locality_id]() mutable {
                sent(std::make_exception_ptr(
                    hpx::exception(hpx::error::network_error,
                        std::string(conduit_send) + ": locality " +
                            std::to_string(locality_id) + " was removed")));
            });
        }
    }

    void ucx_conduit::expire_tracked_sends() noexcept
    {
        std::vector<leaving> expired;
        {
            std::lock_guard<std::mutex> l(tracked_mtx_);
            auto const now = std::chrono::steady_clock::now();
            auto const it =
                std::stable_partition(leaving_.begin(), leaving_.end(),
                    [now](leaving const& e) { return e.deadline > now; });
            try
            {
                expired.assign(it, leaving_.end());
            }
            catch (...)
            {
                return;    // tried again with the next progress
            }
            leaving_.erase(it, leaving_.end());
            has_leaving_.store(!leaving_.empty(), std::memory_order_release);
        }
        for (leaving const& e : expired)
        {
            fail_tracked_sends(e.locality_id, e.generation);
        }
    }

    bool ucx_conduit::untrack_send(detail::send_state* state) noexcept
    {
        std::lock_guard<std::mutex> l(tracked_mtx_);
        return tracked_sends_.erase(state) != 0;
    }

    void ucx_conduit::note_device(void const* p) noexcept
    {
        int const device = device_of(p);
        if (device >= 0)
        {
            ensure_context(device);
            device_.store(device, std::memory_order_relaxed);
        }
    }

    void ucx_conduit::start_send(std::uint32_t const locality_id,
        std::uint64_t const generation, connection const c,
        std::uint64_t const tag, void const* p, std::size_t const size,
        hpx::move_only_function<void(std::exception_ptr)> sent,
        std::shared_ptr<void> keep_alive)
    {
        note_device(p);

        // the conduit fails the sends to a removed locality UCX doesn't
        // (see release_endpoint)
        bool const tracked = peer_errors_ && !c.peer_errors;
        auto* state = new detail::send_state{HPX_MOVE(sent), this, locality_id,
            generation, tracked,
            tracked ? HPX_MOVE(keep_alive) : std::shared_ptr<void>()};

        ucp_request_param_t param;
        std::memset(&param, 0, sizeof(param));
        // optimized for bandwidth with several transfers in flight, as
        // Open MPI does for its non-blocking operations
        param.op_attr_mask = UCP_OP_ATTR_FIELD_CALLBACK |
            UCP_OP_ATTR_FIELD_USER_DATA | UCP_OP_ATTR_FLAG_MULTI_SEND;
        param.cb.send = &send_callback;
        param.user_data = state;

        // an endpoint is closed only after it was removed from endpoints_
        // (with endpoints_mtx_ held): it is valid while it is still there. A
        // tracked send is tracked before it starts (UCX may complete it on
        // another thread right away), so before its locality's sends are
        // failed.
        bool removed = true;
        ucs_status_ptr_t request = nullptr;
        {
            std::lock_guard<hpx::spinlock> l(endpoints_mtx_);
            if (auto const it = endpoints_.find(locality_id);
                it != endpoints_.end() && it->second.generation == generation)
            {
                removed = false;
                if (tracked)
                {
                    std::lock_guard<std::mutex> ll(tracked_mtx_);
                    try
                    {
                        tracked_sends_.insert(state);
                    }
                    catch (...)
                    {
                        state->tracked = false;    // as UCX does it
                    }
                }
                request = ucp_tag_send_nbx(c.ep, p, size, tag, &param);
            }
        }

        // finished right away (the callback isn't called): no longer
        // tracked, unless its locality was removed since and the conduit
        // has failed it already
        if (!removed && state->tracked &&
            (request == nullptr || UCS_PTR_IS_ERR(request)) &&
            !untrack_send(state))
        {
            delete state;
            return;
        }

        if (removed)
        {
            state->sent(std::make_exception_ptr(
                hpx::exception(hpx::error::network_error,
                    std::string(conduit_send) + ": locality " +
                        std::to_string(locality_id) + " was removed")));
            delete state;
        }
        else if (request == nullptr)
        {
            // sent right away, the callback isn't called
            state->sent(nullptr);
            delete state;
        }
        else if (UCS_PTR_IS_ERR(request))
        {
            state->sent(make_error(
                UCS_PTR_STATUS(request), "ucp_tag_send_nbx", conduit_send));
            delete state;
        }
    }

    void ucx_conduit::send_impl(std::uint32_t const locality_id,
        serialization::detail::device_chunk_descriptor const& d, void const* p,
        std::size_t const size,
        hpx::move_only_function<void(std::exception_ptr)> sent,
        std::shared_ptr<void> keep_alive)
    {
        if (std::exception_ptr error = check_source(d, conduit_send))
        {
            sent(HPX_MOVE(error));
            return;
        }

        std::uint64_t const tag = make_tag(d);
        auto [ep, generation] = endpoint(locality_id);
        if (ep.is_ready())
        {
            if (ep.has_exception())
            {
                // connecting failed: the data can't be sent, release the
                // message anyway
                sent(ep.get_exception_ptr());
                return;
            }
            start_send(locality_id, generation, ep.get(), tag, p, size,
                HPX_MOVE(sent), HPX_MOVE(keep_alive));
            return;
        }

        // send once connected (the future of the continuation isn't needed);
        // the conduit isn't destroyed before the send has finished
        hpx::future<void> const sending = ep.then(hpx::launch::sync,
            [this, locality_id, generation = generation, tag, p, size,
                sent = HPX_MOVE(sent), keep_alive = HPX_MOVE(keep_alive)](
                hpx::shared_future<connection>&& f) mutable {
                if (f.has_exception())
                {
                    // the data can't be sent, release the message anyway
                    sent(f.get_exception_ptr());
                    return;
                }
                // not here: a completion may suspend the thread that has
                // received the address (see defer)
                defer([this, locality_id, generation, c = f.get(), tag, p, size,
                          sent = HPX_MOVE(sent),
                          keep_alive = HPX_MOVE(keep_alive)]() mutable {
                    start_send(locality_id, generation, c, tag, p, size,
                        HPX_MOVE(sent), HPX_MOVE(keep_alive));
                });
            });
        HPX_UNUSED(sending);
    }

    void ucx_conduit::recv_impl(
        serialization::detail::device_chunk_descriptor const& d, void* p,
        std::size_t const size, std::function<void(std::exception_ptr)> done)
    {
        if (std::exception_ptr error = check_source(d, conduit_recv))
        {
            done(HPX_MOVE(error));
            return;
        }

        note_device(p);

        auto* state = new recv_state{HPX_MOVE(done), this};

        ucp_request_param_t param;
        std::memset(&param, 0, sizeof(param));
        // optimized for bandwidth with several transfers in flight, as
        // Open MPI does for its non-blocking operations
        param.op_attr_mask = UCP_OP_ATTR_FIELD_CALLBACK |
            UCP_OP_ATTR_FIELD_USER_DATA | UCP_OP_ATTR_FLAG_MULTI_SEND;
        param.cb.recv = &recv_callback;
        param.user_data = state;

        ucs_status_ptr_t const request = ucp_tag_recv_nbx(
            worker_, p, size, make_tag(d), full_tag_mask, &param);
        if (request == nullptr)
        {
            // received right away, the callback isn't called
            state->done(nullptr);
            delete state;
        }
        else if (UCS_PTR_IS_ERR(request))
        {
            state->done(make_error(
                UCS_PTR_STATUS(request), "ucp_tag_recv_nbx", conduit_recv));
            delete state;
        }
    }

    bool ucx_conduit::background_work_impl()
    {
        std::unique_lock<hpx::spinlock> l(progress_mtx_, std::try_to_lock);
        if (!l.owns_lock())
        {
            // the completions of others' progress can be run here
            return run_completions();
        }

        // progress registers the memory of rendezvous messages
        ensure_context(device_.load(std::memory_order_relaxed));
        bool did_work = ucp_worker_progress(worker_) != 0;
        l.unlock();

        // the completions progress has found, without a lock held (they may
        // suspend this thread)
        did_work = run_completions() || did_work;

        // release the endpoints of removed localities once closed (not
        // urgent: skip it if sends hold the lock)
        std::unique_lock<hpx::spinlock> ll(endpoints_mtx_, std::try_to_lock);
        if (!ll.owns_lock())
        {
            return did_work;
        }
        std::erase_if(closing_, [](void* request) {
            ucs_status_t const status = ucp_request_check_status(request);
            if (status == UCS_INPROGRESS)
            {
                return false;
            }
            if (status != UCS_OK)
            {
                LPT_(warning).format(
                    "ucx_conduit: closing an endpoint failed: {}",
                    ucs_status_string(status));
            }
            ucp_request_free(request);
            return true;
        });
        ll.unlock();

        // the sends to localities that left a while ago
        if (has_leaving_.load(std::memory_order_acquire))
        {
            expire_tracked_sends();
        }
        return did_work;
    }
}    // namespace hpx::parcelset::device_conduits

HPX_REGISTER_DEVICE_CONDUIT(hpx::parcelset::device_conduits::ucx_conduit, ucx)

#endif
