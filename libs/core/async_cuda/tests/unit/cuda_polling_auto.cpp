//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Polling for the completion of work on the GPU is enabled automatically: a
// future of such work becomes ready without enable_user_polling, after an
// enable_user_polling helper has gone out of scope (it used to disable the
// polling then), and after the polling pool has been selected explicitly. A
// test that fails here hangs (the future never becomes ready) and times out.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/async_cuda.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>

namespace cu = hpx::cuda::experimental;

// Wait for some work on the GPU through a future that becomes ready once the
// polling sees its event.
void wait_for_gpu_work()
{
    constexpr std::size_t size = 1024;

    int* data = nullptr;
    cu::check_cuda_error(cudaMalloc(&data, size * sizeof(int)));

    cudaStream_t stream;
    cu::check_cuda_error(cudaStreamCreate(&stream));

    cu::check_cuda_error(cudaMemsetAsync(data, 0, size * sizeof(int), stream));
    hpx::future<void> f = cu::detail::get_future_with_event(stream);
    f.get();
    HPX_TEST(!f.valid());

    cu::check_cuda_error(cudaStreamDestroy(stream));
    cu::check_cuda_error(cudaFree(data));
}

int hpx_main(hpx::program_options::variables_map&)
{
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

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
