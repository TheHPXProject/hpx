//  Copyright (c) 2026 Abhishek Kumar
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A stress test for the order in which the localities launch the rounds of
// the NCCL conduit's communicators. NCCL requires the processes to launch the
// operations of all communicators that share a GPU in one consistent order,
// which the conduit doesn't guarantee (a communicator per direction and pair
// of GPUs, each receiver orders its own rounds). The test makes the conditions
// under which that can deadlock as likely as it can: every locality exchanges
// device data with every locality that doesn't use its GPU, in both
// directions and with many parcels in flight at once (--exchanges, repeated
// --iterations times), so each GPU has rounds of several communicators in
// flight, while a kernel of the application keeps the GPUs busy (--busy-ms, 0
// turns it off). Where a node has fewer GPUs than localities, the localities
// share them; localities on the same GPU don't exchange data (NCCL doesn't
// allow two ranks of a communicator on one GPU).
//
// A round that hasn't finished after hpx.parcel.conduit.nccl.stall_timeout
// fails its channel (stall_action = fail), so a deadlock makes the transfers
// fail instead of hanging, and the parcel log has the conduit's report of the
// rounds in flight on the GPU. To check NCCL's implicit launch order (NCCL
// 2.26 or newer, with CUDA 12.3 or newer), run the test with
// NCCL_LAUNCH_ORDER_IMPLICIT=1.
//
// Nothing allocates, frees or waits for device memory while transfers are in
// flight (see the module's documentation): the memory is allocated before
// the exchanges start and reused, the received data is checked once all
// transfers of an iteration have finished, and the busy kernels are waited
// for by polling their events.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/future.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/async_cuda.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <hpx/device_conduit_nccl/nccl_conduit.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#if !defined(HPX_WINDOWS)
#include <unistd.h>
#endif

namespace detail = hpx::serialization::detail;

// launch_order_kernels.cu
cudaError_t launch_busy_kernel(cudaStream_t stream, int blocks, int threads,
    unsigned int iterations, float* sink);

///////////////////////////////////////////////////////////////////////////////
// the data of exchange 'index' from locality 'from': 1 KiB to 4 MiB (not a
// power of two), filled with a pattern starting at first_of(from, index)
std::size_t size_of(std::uint32_t const index)
{
    return (std::size_t(1) << (10 + index % 13)) + index;
}

char first_of(std::uint32_t const from, std::uint32_t const index)
{
    return static_cast<char>('A' + (from * 7 + index) % 53);
}

std::vector<char> pattern(std::size_t const size, char const first)
{
    std::vector<char> v(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        v[i] = static_cast<char>(first + static_cast<char>(i % 61));
    }
    return v;
}

///////////////////////////////////////////////////////////////////////////////
// this locality's GPU
int& own_gpu()
{
    static int gpu = 0;
    return gpu;
}

// device memory on this locality's GPU, never freed (cudaFree waits for all
// work on the GPU)
char* allocate(std::size_t const size)
{
    HPX_TEST_EQ(cudaSetDevice(own_gpu()), cudaSuccess);
    void* p = nullptr;
    HPX_TEST_EQ(cudaMalloc(&p, size), cudaSuccess);
    return static_cast<char*>(p);
}

// The memory the received data goes to, by size: allocated before the
// exchanges start, back here once the data has been checked
class memory_pool
{
public:
    // a buffer of 'size' bytes, back in the pool when its last owner is gone
    std::shared_ptr<char> get(std::size_t const size)
    {
        char* p = nullptr;
        {
            std::lock_guard<std::mutex> l(mtx_);
            std::vector<char*>& free = free_[size];
            if (!free.empty())
            {
                p = free.back();
                free.pop_back();
            }
        }
        if (p == nullptr)
        {
            // not expected, the pool has the memory for all data received
            // in an iteration
            p = allocate(size);
        }
        return std::shared_ptr<char>(p, [this, size](char* q) {
            std::lock_guard<std::mutex> l(mtx_);
            free_[size].push_back(q);
        });
    }

    void add(std::size_t const size)
    {
        char* p = allocate(size);
        std::lock_guard<std::mutex> l(mtx_);
        free_[size].push_back(p);
    }

private:
    std::mutex mtx_;
    std::map<std::size_t, std::vector<char*>> free_;
};

memory_pool& pool()
{
    static memory_pool p;
    return p;
}

///////////////////////////////////////////////////////////////////////////////
// device memory, sent as a zero-copy chunk of device memory
struct device_buffer
{
    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        ar << size;
        ar.save_binary_chunk(detail::fundamental_types::none, data.get(), size,
            hpx::serialization::chunk_memory::device);
    }

    template <typename Archive>
    void load(Archive& ar, unsigned)
    {
        ar >> size;
        data = pool().get(size);
        HPX_TEST(ar.next_chunk_from_transport());
        ar.load_binary_chunk(detail::fundamental_types::none, data.get(), size,
            true, hpx::serialization::chunk_memory::device);
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()

    std::size_t size = 0;
    std::shared_ptr<char> data;
};

template <>
struct hpx::traits::has_device_data<device_buffer> : std::true_type
{
};

///////////////////////////////////////////////////////////////////////////////
// What a locality prepares before the exchanges start
struct gpu_state
{
    // the data of each exchange, sent to every peer
    std::vector<device_buffer> sent;

    // the busy kernels: their stream, the event recorded after each, the
    // number of blocks filling the GPU, and the iterations that take about
    // --busy-ms (0: no busy kernels)
    cudaStream_t stream = nullptr;
    cudaEvent_t done = nullptr;
    float* sink = nullptr;
    int blocks = 0;
    int threads = 256;
    unsigned int iterations = 0;
};

gpu_state& state()
{
    static gpu_state s;
    return s;
}

// the node of this locality and the PCI bus ids of the GPUs it sees (in the
// order of their numbers here)
std::pair<std::string, std::vector<std::string>> node_info()
{
    std::string host = "unknown";
#if !defined(HPX_WINDOWS)
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) == 0)
    {
        host = name;
    }
#endif
    int count = 0;
    if (cudaGetDeviceCount(&count) != cudaSuccess)
    {
        (void) cudaGetLastError();
        count = 0;
    }
    std::vector<std::string> gpus;
    for (int gpu = 0; gpu != count; ++gpu)
    {
        char bus_id[64] = {};
#if defined(HPX_HAVE_HIP)
        // not among the names custom_gpu_api.hpp maps
        HPX_TEST_EQ(
            hipDeviceGetPCIBusId(bus_id, sizeof(bus_id), gpu), hipSuccess);
#else
        HPX_TEST_EQ(
            cudaDeviceGetPCIBusId(bus_id, sizeof(bus_id), gpu), cudaSuccess);
#endif
        gpus.emplace_back(bus_id);
    }
    return {host, gpus};
}
HPX_PLAIN_ACTION(node_info)

// uses GPU 'gpu', allocates the data of 'exchanges' exchanges and the memory
// for receiving them from 'senders' localities, and measures how many
// iterations make a busy kernel take about 'busy_ms'
void prepare(int const gpu, std::uint32_t const exchanges,
    std::uint32_t const senders, int const busy_ms)
{
    own_gpu() = gpu;
    hpx::cuda::experimental::get_default_target() =
        hpx::cuda::experimental::target(gpu);

    gpu_state& s = state();
    std::uint32_t const here = hpx::get_locality_id();
    for (std::uint32_t i = 0; i != exchanges; ++i)
    {
        std::size_t const size = size_of(i);
        char* p = allocate(size);
        std::vector<char> const host = pattern(size, first_of(here, i));
        HPX_TEST_EQ(cudaMemcpy(p, host.data(), size, cudaMemcpyHostToDevice),
            cudaSuccess);
        s.sent.push_back(
            device_buffer{size, std::shared_ptr<char>(p, [](char*) {})});

        for (std::uint32_t k = 0; k != senders; ++k)
        {
            pool().add(size);
        }
    }

    if (busy_ms > 0)
    {
        // enough blocks to fill every SM with threads: while a busy kernel
        // runs, the conduit's kernels wait for SMs to become free
        cudaDeviceProp properties{};
        HPX_TEST_EQ(cudaGetDeviceProperties(&properties, gpu), cudaSuccess);
        s.blocks = properties.multiProcessorCount *
            (std::max) (1, properties.maxThreadsPerMultiProcessor / s.threads);

        HPX_TEST_EQ(cudaStreamCreateWithFlags(&s.stream, cudaStreamNonBlocking),
            cudaSuccess);
        HPX_TEST_EQ(cudaEventCreateWithFlags(&s.done, cudaEventDisableTiming),
            cudaSuccess);
        s.sink = reinterpret_cast<float*>(allocate(sizeof(float)));

        // the second run is measured (the first one loads the kernel)
        auto const run = [&](unsigned int const iterations) {
            auto const start = std::chrono::steady_clock::now();
            HPX_TEST_EQ(launch_busy_kernel(
                            s.stream, s.blocks, s.threads, iterations, s.sink),
                cudaSuccess);
            HPX_TEST_EQ(cudaStreamSynchronize(s.stream), cudaSuccess);
            return std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start)
                .count();
        };
        unsigned int const probe = 1u << 16;
        run(probe);
        double const ms = (std::max) (run(probe), 0.001);
        s.iterations = static_cast<unsigned int>(
            std::clamp(double(probe) * busy_ms / ms, 1.0, double(1u << 30)));
    }

    // a copy from pageable memory may return before the data is on the GPU,
    // and the conduit reads it on a stream of its own (no transfer is in
    // flight yet)
    HPX_TEST_EQ(cudaDeviceSynchronize(), cudaSuccess);
}
HPX_PLAIN_ACTION(prepare)

///////////////////////////////////////////////////////////////////////////////
// waits for 'e' by polling it: a blocking wait may wait for the conduit's
// kernels (with HIP) and keeps the worker thread from making progress
void wait_for(cudaEvent_t const e)
{
    cudaError_t result = cudaSuccess;
    while ((result = cudaEventQuery(e)) == cudaErrorNotReady)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_EQ(result, cudaSuccess);
}

std::atomic<bool>& stop_busy_kernels()
{
    static std::atomic<bool> stop{false};
    return stop;
}

hpx::future<std::uint64_t>& busy_kernels()
{
    static hpx::future<std::uint64_t> f;
    return f;
}

// launches busy kernels until stop_busy is called, one at a time: the
// conduit's kernels launched while one runs start once it has finished (a
// kernel queued right behind it could take their SMs again)
std::uint64_t keep_busy()
{
    gpu_state& s = state();
    std::uint64_t launched = 0;
    while (!stop_busy_kernels().load())
    {
        // this HPX thread may run on another OS thread since the last launch
        HPX_TEST_EQ(cudaSetDevice(own_gpu()), cudaSuccess);
        cudaError_t e = launch_busy_kernel(
            s.stream, s.blocks, s.threads, s.iterations, s.sink);
        if (e == cudaSuccess)
        {
            e = cudaEventRecord(s.done, s.stream);
        }
        HPX_TEST_EQ(e, cudaSuccess);
        if (e != cudaSuccess)
        {
            break;
        }
        ++launched;
        wait_for(s.done);
    }
    return launched;
}

void start_busy()
{
    if (state().iterations != 0)
    {
        stop_busy_kernels() = false;
        busy_kernels() = hpx::async(&keep_busy);
    }
}
HPX_PLAIN_ACTION(start_busy)

std::uint64_t stop_busy()
{
    stop_busy_kernels() = true;
    return busy_kernels().valid() ? busy_kernels().get() : 0;
}
HPX_PLAIN_ACTION(stop_busy)

///////////////////////////////////////////////////////////////////////////////
// the data received in the current iteration
struct received_data
{
    std::uint32_t from;
    std::uint32_t index;
    device_buffer data;
};

std::mutex& received_mutex()
{
    static std::mutex mtx;
    return mtx;
}

std::vector<received_data>& received()
{
    static std::vector<received_data> data;
    return data;
}

// keeps the data until the iteration is over: copying it to the host now
// may wait for a kernel of the conduit (with HIP, see the module's
// documentation). The data is taken by value and moved, so that nothing
// but received() holds it once the sender has been told it arrived, and
// check_received gives it back to the pool before the next iteration.
void receive(device_buffer d, std::uint32_t from, std::uint32_t index)
{
    std::lock_guard<std::mutex> l(received_mutex());
    received().push_back({from, index, std::move(d)});
}
HPX_PLAIN_ACTION(receive)

// sends the data of every exchange to every peer, all at once (starting at a
// different peer on each locality), and waits until all of it has arrived
void send_all(std::vector<hpx::id_type> const& peers)
{
    std::uint32_t const here = hpx::get_locality_id();
    std::vector<device_buffer> const& sent = state().sent;

    std::vector<hpx::future<void>> arrived;
    arrived.reserve(sent.size() * peers.size());
    for (std::uint32_t i = 0; i != sent.size(); ++i)
    {
        for (std::size_t k = 0; k != peers.size(); ++k)
        {
            arrived.push_back(hpx::async<receive_action>(
                peers[(k + here) % peers.size()], sent[i], here, i));
        }
    }
    hpx::wait_all(arrived);
    for (hpx::future<void>& f : arrived)
    {
        HPX_TEST(!f.has_exception());
    }
}
HPX_PLAIN_ACTION(send_all)

// checks the data received in this iteration (no transfer is in flight),
// gives its memory back to the pool, returns how many exchanges arrived
std::uint64_t check_received()
{
    std::vector<received_data> data;
    {
        std::lock_guard<std::mutex> l(received_mutex());
        data.swap(received());
    }

    HPX_TEST_EQ(cudaSetDevice(own_gpu()), cudaSuccess);
    for (received_data const& r : data)
    {
        std::size_t const size = r.data.size;
        HPX_TEST_EQ(size, size_of(r.index));

        std::vector<char> host(size);
        HPX_TEST_EQ(cudaMemcpy(host.data(), r.data.data.get(), size,
                        cudaMemcpyDeviceToHost),
            cudaSuccess);
        HPX_TEST(host == pattern(size, first_of(r.from, r.index)));
    }
    return data.size();
}
HPX_PLAIN_ACTION(check_received)

std::uint64_t stalled_rounds_here()
{
    auto const* conduit =
        dynamic_cast<hpx::parcelset::device_conduits::nccl_conduit const*>(
            hpx::parcelset::get_device_conduit());
    HPX_TEST(conduit != nullptr);
    return conduit != nullptr ? conduit->stalled_rounds() : 0;
}
HPX_PLAIN_ACTION(stalled_rounds_here)

///////////////////////////////////////////////////////////////////////////////
template <typename T>
std::vector<T> get_all(std::vector<hpx::future<T>>& futures)
{
    hpx::wait_all(futures);
    std::vector<T> results;
    for (hpx::future<T>& f : futures)
    {
        HPX_TEST(!f.has_exception());
        results.push_back(f.has_exception() ? T() : f.get());
    }
    return results;
}

void wait_all_ok(std::vector<hpx::future<void>>& futures)
{
    hpx::wait_all(futures);
    for (hpx::future<void>& f : futures)
    {
        HPX_TEST(!f.has_exception());
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    auto const exchanges = vm["exchanges"].as<std::uint32_t>();
    auto const iterations = vm["iterations"].as<std::uint32_t>();
    int const busy_ms = vm["busy-ms"].as<int>();

    hpx::parcelset::device_conduit const* conduit =
        hpx::parcelset::get_device_conduit();
    HPX_TEST(conduit != nullptr);
    if (conduit == nullptr)
    {
        return hpx::finalize();
    }
    HPX_TEST_EQ(conduit->name(), std::string("nccl"));

    // the GPU of each locality: the localities of a node take turns through
    // the GPUs they see; a GPU is named by its node and PCI bus id (the
    // localities may see the same GPUs or different ones)
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    std::map<std::string,
        std::vector<std::pair<hpx::id_type, std::vector<std::string>>>>
        nodes;
    for (hpx::id_type const& id : localities)
    {
        auto [host, gpus] = node_info_action()(id);
        nodes[host].emplace_back(id, std::move(gpus));
    }

    std::map<hpx::id_type, int> gpu;
    std::map<hpx::id_type, std::string> gpu_name;
    for (auto const& [host, on_node] : nodes)
    {
        for (std::size_t i = 0; i != on_node.size(); ++i)
        {
            auto const& [id, gpus] = on_node[i];
            if (gpus.empty())
            {
                std::cout << "skipped: a locality on node " << host
                          << " has no GPU\n";
                return hpx::finalize();
            }
            int const g = static_cast<int>(i % gpus.size());
            gpu[id] = g;
            gpu_name[id] = host + " " + gpus[g];
        }
    }

    // the peers of each locality: the localities on another GPU
    std::map<hpx::id_type, std::vector<hpx::id_type>> peers;
    std::map<std::string, std::size_t> communicators;
    std::size_t pairs = 0;
    for (hpx::id_type const& id : localities)
    {
        std::vector<hpx::id_type>& these = peers[id];
        for (hpx::id_type const& other : localities)
        {
            if (gpu_name[other] != gpu_name[id])
            {
                these.push_back(other);
            }
        }
        pairs += these.size();

        // one for each direction
        communicators[gpu_name[id]] += 2 * these.size();
    }
    if (pairs == 0)
    {
        std::cout << "skipped: all localities use the same GPU\n";
        return hpx::finalize();
    }
    for (auto const& [name, count] : communicators)
    {
        std::cout << "GPU " << name << ": " << count << " communicators\n";
    }

    {
        std::vector<hpx::future<void>> prepared;
        for (hpx::id_type const& id : localities)
        {
            prepared.push_back(
                hpx::async<prepare_action>(id, gpu[id], exchanges,
                    static_cast<std::uint32_t>(peers[id].size()), busy_ms));
        }
        wait_all_ok(prepared);
    }

    {
        std::vector<hpx::future<void>> started;
        for (hpx::id_type const& id : localities)
        {
            started.push_back(hpx::async<start_busy_action>(id));
        }
        wait_all_ok(started);
    }

    for (std::uint32_t iteration = 0; iteration != iterations; ++iteration)
    {
        std::vector<hpx::future<void>> sent;
        for (hpx::id_type const& id : localities)
        {
            sent.push_back(hpx::async<send_all_action>(id, peers[id]));
        }
        wait_all_ok(sent);

        std::vector<hpx::future<std::uint64_t>> checked;
        for (hpx::id_type const& id : localities)
        {
            checked.push_back(hpx::async<check_received_action>(id));
        }
        std::vector<std::uint64_t> const arrived = get_all(checked);
        for (std::size_t i = 0; i != localities.size(); ++i)
        {
            HPX_TEST_EQ(arrived[i],
                std::uint64_t(exchanges) * peers[localities[i]].size());
        }
    }

    std::uint64_t kernels = 0;
    std::uint64_t stalled = 0;
    {
        std::vector<hpx::future<std::uint64_t>> stopped;
        std::vector<hpx::future<std::uint64_t>> rounds;
        for (hpx::id_type const& id : localities)
        {
            stopped.push_back(hpx::async<stop_busy_action>(id));
            rounds.push_back(hpx::async<stalled_rounds_here_action>(id));
        }
        for (std::uint64_t const n : get_all(stopped))
        {
            kernels += n;
        }
        for (std::uint64_t const n : get_all(rounds))
        {
            stalled += n;
        }
    }
    std::cout << iterations << " iterations of " << exchanges
              << " exchanges with each peer, " << kernels << " busy kernels, "
              << stalled << " stalled rounds\n";
    HPX_TEST_EQ(stalled, std::uint64_t(0));

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("exchanges", value<std::uint32_t>()->default_value(64),
            "the number of parcels with device data each locality sends to "
            "each of its peers at once")
        ("iterations", value<std::uint32_t>()->default_value(4),
            "the number of times the localities exchange the data")
        ("busy-ms", value<int>()->default_value(20),
            "the duration of each kernel keeping the GPUs busy during the "
            "exchanges, in milliseconds (0: no busy kernels)")
        ;
    // clang-format on

    hpx::init_params params;
    params.desc_cmdline = desc_commandline;
    // a round that stalls fails its channel instead of hanging the test
    params.cfg = {"hpx.parcel.device_conduit=nccl",
        "hpx.parcel.conduit.nccl.stall_timeout=10",
        "hpx.parcel.conduit.nccl.stall_action=fail"};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#endif
