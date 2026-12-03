//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Polling for the completion of work on the GPU is enabled automatically: a
// future of such work becomes ready without enable_user_polling, after an
// enable_user_polling helper has gone out of scope (it used to disable the
// polling then), also for work queued while the helper existed, and after the
// polling pool has been selected explicitly. A pool selected while a runtime
// ran is not used by a runtime started later on, which doesn't have that
// pool. A test that fails here hangs (the future never becomes ready) and
// times out, or reports the pool it could not find.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_cuda.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>

namespace cu = hpx::cuda::experimental;

// Some work on the GPU, waited for through a future that becomes ready once
// the polling sees its event.
struct gpu_work
{
    static constexpr std::size_t size = 1024;

    gpu_work()
    {
        cu::check_cuda_error(cudaMalloc(&data, size * sizeof(int)));
        cu::check_cuda_error(cudaStreamCreate(&stream));
    }

    ~gpu_work()
    {
        HPX_TEST_EQ(cudaStreamDestroy(stream), cudaSuccess);
        HPX_TEST_EQ(cudaFree(data), cudaSuccess);
    }

    gpu_work(gpu_work const&) = delete;
    gpu_work& operator=(gpu_work const&) = delete;

    hpx::future<void> start()
    {
        cu::check_cuda_error(
            cudaMemsetAsync(data, 0, size * sizeof(int), stream));
        return cu::detail::get_future_with_event(stream);
    }

    int* data = nullptr;
    cudaStream_t stream{};
};

void wait_for_gpu_work()
{
    gpu_work work;
    hpx::future<void> f = work.start();
    f.get();
    HPX_TEST(!f.valid());
}

int hpx_main(hpx::program_options::variables_map&)
{
    // work queued while the helper exists completes after the helper has
    // gone away, without any new work registering the polling again
    {
        gpu_work work;
        hpx::future<void> f;
        {
            cu::enable_user_polling polling("default");
            f = work.start();
        }
        f.get();
        HPX_TEST(!f.valid());
    }

    // nothing enables the polling explicitly
    wait_for_gpu_work();

    // the helper is not needed any more and does nothing when it goes away
    {
        cu::enable_user_polling polling("default");
        wait_for_gpu_work();
    }
    wait_for_gpu_work();

    // select the polling pool explicitly, by name and back to the default
    cu::set_polling_pool("default");
    wait_for_gpu_work();

    cu::set_polling_pool("");
    wait_for_gpu_work();

    return hpx::local::finalize();
}

// The runtimes started after the first one: with a pool named "polling" or
// without it.
void add_polling_pool(
    hpx::resource::partitioner& rp, hpx::program_options::variables_map const&)
{
    rp.create_thread_pool("polling");
    rp.add_resource(rp.numa_domains()[0].cores()[0].pus()[0], "polling");
}

int run_runtime(
    int argc, char* argv[], bool with_pool, bool select_pool, bool use_gpu)
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=2"};
    if (with_pool)
    {
        init_args.rp_callback = &add_polling_pool;
    }

    return hpx::local::init(
        [=](int, char**) {
            if (select_pool)
            {
                cu::set_polling_pool("polling");
            }
            if (use_gpu)
            {
                wait_for_gpu_work();
            }
            return hpx::local::finalize();
        },
        argc, argv, init_args);
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);

    // a pool selected and polled on while a runtime ran
    HPX_TEST_EQ(run_runtime(argc, argv, true, true, true), 0);
    HPX_TEST_EQ(run_runtime(argc, argv, false, false, true), 0);

    // a pool selected while a runtime ran, which waited for no GPU work
    HPX_TEST_EQ(run_runtime(argc, argv, true, true, false), 0);
    HPX_TEST_EQ(run_runtime(argc, argv, false, false, true), 0);

    return hpx::util::report_errors();
}
