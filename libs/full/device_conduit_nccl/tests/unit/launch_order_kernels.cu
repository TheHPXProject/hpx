//  Copyright (c) 2026 Abhishek Kumar
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The kernel the launch_order test keeps the GPUs busy with while the
// conduit's transfers are in flight.

#include <hpx/config.hpp>

#include <hpx/async_cuda/custom_gpu_api.hpp>

// a chain of 'iterations' dependent multiply-adds per thread; the store is
// never taken, it only keeps the compiler from dropping the loop
__global__ void busy_kernel(float* sink, float seed, unsigned int iterations)
{
    float x = seed * static_cast<float>(threadIdx.x);
    for (unsigned int i = 0; i != iterations; ++i)
    {
        x = x * 0.999f + seed;
    }
    if (x == 12345.0f)
    {
        *sink = x;
    }
}

cudaError_t launch_busy_kernel(cudaStream_t stream, int blocks, int threads,
    unsigned int iterations, float* sink)
{
    busy_kernel<<<blocks, threads, 0, stream>>>(sink, 0.001f, iterations);
    return cudaGetLastError();
}
