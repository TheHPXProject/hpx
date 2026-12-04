//  Copyright (c) 2014-2026 Hartmut Kaiser
//  Copyright (c) 2014 Patricia Grubel
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This is the GPU version of the fourth in a series of examples demonstrating
// the development of a fully distributed solver for a simple 1D heat
// distribution problem.
//
// This example builds on example four. It is still fully local, but it keeps
// the partitions in GPU memory (thrust::device_vector) and computes each time
// step of a partition on the GPU. Every kernel is launched asynchronously and
// its completion is turned into an HPX future, so the dataflow graph of
// example four stays as it was: a partition's next time step starts as soon
// as the previous time step of it and of its neighbors is done, now on the
// GPU instead of on a CPU core.

#include <hpx/algorithm.hpp>
#include <hpx/assert.hpp>
#include <hpx/chrono.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thrust.hpp>

#include <thrust/device_vector.h>
#include <thrust/host_vector.h>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "print_time_results.hpp"

///////////////////////////////////////////////////////////////////////////////
// Command-line variables
bool header = true;    // print csv heading
double k = 0.5;        // heat transfer coefficient
double dt = 1.;        // time step
double dx = 1.;        // grid spacing

inline std::size_t idx(std::size_t i, int dir, std::size_t size)
{
    if (i == 0 && dir == -1)
        return size - 1;
    if (i == size - 1 && dir == +1)
        return 0;

    HPX_ASSERT((i + dir) < size);

    return i + dir;
}

///////////////////////////////////////////////////////////////////////////////
// The partitions' data lives in GPU memory, from HPX's pools of device memory
// (hpx::thrust::pooled_allocator), and the algorithms run on the GPU. Creating
// a device_vector initializes its elements with a kernel and waits for it.
using vector_type = hpx::thrust::device_vector<double>;
inline constexpr auto policy = hpx::thrust::thrust_device;

// Creating a vector of a given size initializes all of its elements. Each time
// step needs a new vector for every partition, so we keep the vectors of
// finished time steps and hand them out again.
class vector_store
{
public:
    static vector_store& instance()
    {
        static vector_store store;
        return store;
    }

    vector_type get(std::size_t size)
    {
        {
            std::lock_guard<hpx::spinlock> l(mtx_);
            if (!free_.empty() && free_.back().size() == size)
            {
                vector_type v = std::move(free_.back());
                free_.pop_back();
                return v;
            }
        }
        return vector_type(size);
    }

    void put(vector_type&& v)
    {
        std::lock_guard<hpx::spinlock> l(mtx_);
        free_.push_back(std::move(v));
    }

private:
    hpx::spinlock mtx_;
    std::vector<vector_type> free_;
};

///////////////////////////////////////////////////////////////////////////////
// The initial values of a partition, run for each of its elements
struct initial_value_operator
{
    double* data;
    double base;

    HPX_HOST_DEVICE void operator()(std::size_t i) const
    {
        data[i] = base + double(i);
    }
};

///////////////////////////////////////////////////////////////////////////////
// Our partition data type: a vector (see vector_type above). The vector goes
// back to the store once the partition is gone.
struct partition_data
{
public:
    partition_data() = default;

    explicit partition_data(std::size_t size)
      : data_(vector_store::instance().get(size))
    {
    }

    // the initial values (the policy waits for the algorithm)
    partition_data(std::size_t size, double initial_value)
      : data_(vector_store::instance().get(size))
    {
        double base_value = initial_value * double(size);
        hpx::for_each_n(policy, hpx::util::counting_iterator<std::size_t>(0),
            size, hpx::nano_task(initial_value_operator{data(), base_value}));
    }

    // a moved-from partition is left without a vector
    partition_data(partition_data&& rhs) noexcept
      : data_(std::exchange(rhs.data_, vector_type()))
    {
    }
    partition_data& operator=(partition_data&& rhs) noexcept
    {
        if (this != &rhs)
        {
            release();
            data_ = std::exchange(rhs.data_, vector_type());
        }
        return *this;
    }

    ~partition_data()
    {
        release();
    }

    std::size_t size() const
    {
        return data_.size();
    }

    double const* data() const
    {
        return thrust::raw_pointer_cast(data_.data());
    }
    double* data()
    {
        return thrust::raw_pointer_cast(data_.data());
    }

    vector_type const& vector() const
    {
        return data_;
    }

private:
    void release()
    {
        if (!data_.empty())
            vector_store::instance().put(std::move(data_));
    }

    vector_type data_;
};

// Printing copies the data to the host.
std::ostream& operator<<(std::ostream& os, partition_data const& c)
{
    thrust::host_vector<double> const h = c.vector();
    os << "{";
    for (std::size_t i = 0; i != h.size(); ++i)
    {
        if (i != 0)
            os << ", ";
        os << h[i];
    }
    os << "}";
    return os;
}

///////////////////////////////////////////////////////////////////////////////
// Our operators, run for each element of a partition: the interior
// elements, which need nothing but the partition itself, and the two elements
// at its ends, which take their outer neighbor from the neighboring
// partitions.
struct heat_interior
{
    double const* middle;
    double* next;
    double factor;    // k * dt / (dx * dx)

    HPX_HOST_DEVICE void operator()(std::size_t i) const
    {
        next[i] = middle[i] +
            factor * (middle[i - 1] - 2 * middle[i] + middle[i + 1]);
    }
};

struct heat_boundary
{
    double const* left;    // the last element of the left neighbor
    double const* middle;
    double const* right;    // the first element of the right neighbor
    double* next;
    std::size_t size;
    double factor;    // k * dt / (dx * dx)

    HPX_HOST_DEVICE void operator()(std::size_t j) const
    {
        std::size_t const i = j == 0 ? 0 : size - 1;
        double const l = i == 0 ? *left : middle[i - 1];
        double const r = i == size - 1 ? *right : middle[i + 1];
        next[i] = middle[i] + factor * (l - 2 * middle[i] + r);
    }
};

///////////////////////////////////////////////////////////////////////////////
struct stepper
{
    // Our data for one time step
    typedef hpx::shared_future<partition_data> partition;
    typedef std::vector<partition> space;

    //[stepper_4_gpu
    // The partitioned operator, it invokes the heat operators above on all
    // elements of a partition.
    static partition_data heat_part(partition_data const& left,
        partition_data const& middle, partition_data const& right)
    {
        std::size_t size = middle.size();
        partition_data next(size);

        // With the synchronous policy, the core running this HPX thread would
        // wait until the GPU has run the kernels. The task policy makes the
        // algorithms return futures instead: both kernels are launched before
        // waiting for them, and waiting suspends only this HPX thread, so that
        // the core computes other partitions meanwhile.
        hpx::future<void> interior = hpx::for_each_n(
            policy(hpx::execution::task),
            hpx::util::counting_iterator<std::size_t>(1), size - 2,
            hpx::nano_task(
                heat_interior{middle.data(), next.data(), k * dt / (dx * dx)}));
        hpx::for_each_n(policy(hpx::execution::task),
            hpx::util::counting_iterator<std::size_t>(0), 2,
            hpx::nano_task(
                heat_boundary{left.data() + left.size() - 1, middle.data(),
                    right.data(), next.data(), size, k * dt / (dx * dx)}))
            .get();
        interior.get();

        return next;
    }
    //]

    // do all the work on 'np' partitions, 'nx' data points each, for 'nt'
    // time steps, limit depth of dependency tree to 'nd'
    hpx::future<space> do_work(
        std::size_t np, std::size_t nx, std::size_t nt, std::uint64_t nd)
    {
        using hpx::dataflow;
        using hpx::unwrapping;

        // U[t][i] is the state of position i at time t.
        std::vector<space> U(2);
        for (space& s : U)
            s.resize(np);

        // Initial conditions: f(0, i) = i
        auto range = hpx::util::counting_shape(np);
        using hpx::execution::par;
        hpx::ranges::for_each(par, range, [&U, nx](std::size_t i) {
            U[0][i] = hpx::make_ready_future(partition_data(nx, double(i)));
        });

        // limit depth of dependency tree
        auto sem = std::make_shared<hpx::sliding_semaphore>(nd);

        auto Op = unwrapping(&stepper::heat_part);

        // Actual time step loop
        for (std::size_t t = 0; t != nt; ++t)
        {
            space const& current = U[t % 2];
            space& next = U[(t + 1) % 2];

            for (std::size_t i = 0; i != np; ++i)
            {
                next[i] =
                    dataflow(hpx::launch::async, Op, current[idx(i, -1, np)],
                        current[i], current[idx(i, +1, np)]);
            }

            // every nd time steps, attach additional continuation which will
            // trigger the semaphore once computation has reached this point
            if ((t % nd) == 0)
            {
                next[0].then([sem, t](partition&&) {
                    // inform semaphore about new lower limit
                    sem->signal(static_cast<std::int64_t>(t));
                });
            }

            // suspend if the tree has become too deep, the continuation above
            // will resume this thread once the computation has caught up
            sem->wait(static_cast<std::int64_t>(t));
        }

        // Return the solution at time-step 'nt'.
        return hpx::when_all(U[nt % 2]);
    }
};

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    std::size_t np = vm["np"].as<std::size_t>();    // Number of partitions.
    std::size_t nx = vm["nx"].as<std::size_t>();    // Number of grid points.
    std::size_t nt = vm["nt"].as<std::size_t>();    // Number of steps.
    std::uint64_t nd =
        vm["nd"].as<std::uint64_t>();    // Max depth of dep tree.

    if (vm.count("no-header"))
        header = false;

    // Create the stepper object
    stepper step;

    // Measure execution time.
    std::uint64_t t = hpx::chrono::high_resolution_clock::now();

    // Execute nt time steps on nx grid points and print the final solution.
    hpx::future<stepper::space> result = step.do_work(np, nx, nt, nd);

    stepper::space solution = result.get();
    hpx::wait_all(solution);

    std::uint64_t elapsed = hpx::chrono::high_resolution_clock::now() - t;

    // Print the final solution
    if (vm.count("results"))
    {
        for (std::size_t i = 0; i != np; ++i)
            std::cout << "U[" << i << "] = " << solution[i].get() << std::endl;
    }

    std::uint64_t const os_thread_count = hpx::get_os_thread_count();
    print_time_results(os_thread_count, elapsed, nx, np, nt, header);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;

    // Configure application-specific options.
    options_description desc_commandline;

    // clang-format off
    desc_commandline.add_options()
        ("results", "print generated results (default: false)")
        ("nx", value<std::size_t>()->default_value(10),
         "Local x dimension (of each partition)")
        ("nt", value<std::size_t>()->default_value(45),
         "Number of time steps")
        ("nd", value<std::uint64_t>()->default_value(10),
         "Number of time steps to allow the dependency tree to grow to")
        ("np", value<std::size_t>()->default_value(10),
         "Number of partitions")
        ("k", value<double>(&k)->default_value(0.5),
         "Heat transfer coefficient (default: 0.5)")
        ("dt", value<double>(&dt)->default_value(1.0),
         "Timestep unit (default: 1.0[s])")
        ("dx", value<double>(&dx)->default_value(1.0),
         "Local x dimension")
        ( "no-header", "do not print out the csv header row")
    ;
    // clang-format on

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    return hpx::local::init(hpx_main, argc, argv, init_args);
}
