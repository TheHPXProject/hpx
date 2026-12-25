//  Copyright (c) 2019-2020 ETH Zurich
//  Copyright (c) 2026 Sai Charan Arvapally
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2019 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/topology.hpp>

#include <hpx/executors/detail/hierarchical_spawning.hpp>
#include <hpx/executors/detail/index_queue_spawning.hpp>
#include <hpx/executors/execution_policy_mappings.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <chrono>
#include <string>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::execution::detail {

    HPX_CXX_CORE_EXPORT template <typename Policy>
    struct get_default_policy
    {
        static constexpr Policy call() noexcept
        {
            return Policy{};
        }
    };

    template <>
    struct get_default_policy<hpx::launch>
    {
        static constexpr hpx::launch::async_policy call() noexcept
        {
            return hpx::launch::async_policy{};
        }
    };

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename F, typename Shape, typename... Ts>
    struct bulk_function_result;

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename F, typename Shape, typename Future,
        typename... Ts>
    struct bulk_then_execute_result;

    HPX_CXX_CORE_EXPORT template <typename F, typename Shape, typename Future,
        typename... Ts>
    struct then_bulk_function_result;
}    // namespace hpx::parallel::execution::detail

namespace hpx::execution::experimental {
    template <typename Executor>
    struct executor_scheduler;

    namespace detail {
        template <typename Executor>
        struct executor_sender;
    }    // namespace detail
}    // namespace hpx::execution::experimental

namespace hpx::execution {

    ///////////////////////////////////////////////////////////////////////////
    /// A \a parallel_executor creates groups of parallel execution agents
    /// which execute in threads implicitly created by the executor. This
    /// executor prefers continuing with the creating thread first before
    /// executing newly created threads.
    ///
    /// This executor conforms to the concepts of a TwoWayExecutor,
    /// and a BulkTwoWayExecutor
    HPX_CXX_CORE_EXPORT template <typename Policy>
    struct parallel_policy_executor_base
    {
        /// Associate the parallel_execution_tag executor tag type as a default
        /// with this executor, except if the given launch policy is sync.
        using execution_category =
            std::conditional_t<std::is_same_v<Policy, launch::sync_policy>,
                sequenced_execution_tag, parallel_execution_tag>;

        /// Associate the default_parameters executor parameters type as a default
        /// with this executor.
        using executor_parameters_type = experimental::default_parameters;

    protected:
        // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)

        /// Create a new parallel executor
        constexpr explicit parallel_policy_executor_base(
            threads::thread_priority priority,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : policy_(l, priority, stacksize, schedulehint)
        {
        }

        constexpr explicit parallel_policy_executor_base(
            threads::thread_stacksize stacksize,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : policy_(l, l.priority(), stacksize, schedulehint)
        {
        }

        constexpr explicit parallel_policy_executor_base(
            threads::thread_schedule_hint schedulehint,
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : policy_(l, l.priority(), l.stacksize(), schedulehint)
        {
        }

        constexpr explicit parallel_policy_executor_base(Policy l) noexcept
          : policy_(l)
        {
        }

        constexpr parallel_policy_executor_base() noexcept
          : policy_(
                parallel::execution::detail::get_default_policy<Policy>::call())
        {
        }

        constexpr explicit parallel_policy_executor_base(
            threads::thread_pool_base* pool, Policy l) noexcept
          : pool_(pool)
          , policy_(l)
        {
        }

        constexpr explicit parallel_policy_executor_base(
            threads::thread_pool_base* pool,
            threads::thread_priority priority =
                threads::thread_priority::default_,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l =
                parallel::execution::detail::get_default_policy<Policy>::call())
          : pool_(pool)
          , policy_(l, priority, stacksize, schedulehint)
        {
        }

    public:
        constexpr parallel_policy_executor_base(
            parallel_policy_executor_base const& rhs) noexcept
          : pool_(rhs.pool_)
          , policy_(rhs.policy_)
          , first_core_(rhs.first_core_)
          , num_cores_(rhs.num_cores_)
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
          , annotation_(rhs.annotation_)
#endif
        {
        }
        // NOLINTEND(bugprone-crtp-constructor-accessibility)

        constexpr parallel_policy_executor_base& operator=(
            parallel_policy_executor_base const& rhs) noexcept
        {
            if (this != &rhs)
            {
                pool_ = rhs.pool_;
                policy_ = rhs.policy_;
                first_core_ = rhs.first_core_;
                num_cores_ = rhs.num_cores_;

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
                annotation_ = rhs.annotation_;
#endif
            }
            return *this;
        }

        constexpr ~parallel_policy_executor_base() = default;

        // backwards compatibility support, will be removed in the future
        template <typename Parameters>
        std::size_t processing_units_count(Parameters&&,
            hpx::chrono::steady_duration const& = hpx::chrono::null_duration,
            std::size_t = 0) const
        {
            return get_num_cores();
        }

        template <typename Self>
        static Self with_num_cores(Self self, std::size_t num_cores)
        {
            if (num_cores == 0)
            {
                num_cores = self.pool()->get_active_os_thread_count();
            }
            self.num_cores_ = num_cores;
            return self;
        }

        template <typename Self>
        static Self with_first_core(Self self, std::size_t first_core) noexcept
        {
            self.first_core_ = first_core;
            return self;
        }

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        template <typename Self>
        static Self with_annotation(Self self, char const* annotation)
        {
            self.annotation_ = annotation;
            return self;
        }

        template <typename Self>
        static Self with_annotation(Self self, std::string annotation)
        {
            self.annotation_ =
                hpx::detail::store_function_annotation(HPX_MOVE(annotation));
            return self;
        }
#endif

    public:
        /// \cond NOINTERNAL
        void policy(Policy policy) noexcept
        {
            policy_ = HPX_MOVE(policy);
        }

        [[nodiscard]] constexpr Policy const& policy() const noexcept
        {
            return policy_;
        }

    protected:
        // OneWayExecutor interface
        template <typename F, typename... Ts>
        decltype(auto) sync_impl(F&& f, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::scoped_annotation annotate(annotation_ ?
                    annotation_ :
                    "parallel_policy_executor_base::sync_execute");
#endif
            return hpx::detail::sync_launch_policy_dispatch<
                launch::sync_policy>::call(policy_, HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }

        // TwoWayExecutor interface
        template <typename F, typename... Ts>
        decltype(auto) async_impl(F&& f, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            return hpx::detail::async_launch_policy_dispatch<Policy>::call(
                policy_, desc, pool(), HPX_FORWARD(F, f),
                HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename Future, typename... Ts>
        decltype(auto) then_impl(F&& f, Future&& predecessor, Ts&&... ts) const
        {
            using result_type =
                hpx::util::detail::invoke_deferred_result_t<F, Future, Ts...>;

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            auto&& func = hpx::util::one_shot(hpx::bind_back(
                hpx::annotated_function(HPX_FORWARD(F, f), annotation_),
                HPX_FORWARD(Ts, ts)...));
#else
            auto&& func = hpx::util::one_shot(
                hpx::bind_back(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...));
#endif

            using allocator_type = hpx::util::thread_local_caching_allocator<
                hpx::lockfree::variable_size_stack,
                hpx::util::internal_allocator<>>;
            hpx::traits::detail::shared_state_ptr_t<result_type> p =
                lcos::detail::make_continuation_alloc_nounwrap<result_type>(
                    allocator_type{}, HPX_FORWARD(Future, predecessor), policy_,
                    HPX_MOVE(func));

            return hpx::traits::future_access<hpx::future<result_type>>::create(
                HPX_MOVE(p));
        }

        // NonBlockingOneWayExecutor (adapted) interface
        template <typename F, typename... Ts>
        void post_impl(F&& f, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            hpx::detail::post_policy_dispatch<Policy>::call(policy_, desc,
                pool(), HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename Derived, typename F, typename S, typename Future,
            typename... Ts>
            requires(!std::is_integral_v<S>)
        static decltype(auto) bulk_then_impl(Derived&& self, F&& f,
            S const& shape, Future&& predecessor, Ts&&... ts)
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            return parallel::execution::detail::
                hierarchical_bulk_then_execute_helper(self, self.policy_,
                    hpx::annotated_function(
                        HPX_FORWARD(F, f), self.annotation_),
                    shape, HPX_FORWARD(Future, predecessor),
                    HPX_FORWARD(Ts, ts)...);
#else
            return parallel::execution::detail::
                hierarchical_bulk_then_execute_helper(self, self.policy_,
                    HPX_FORWARD(F, f), shape, HPX_FORWARD(Future, predecessor),
                    HPX_FORWARD(Ts, ts)...);
#endif
        }

        /// \cond NOINTERNAL
        [[nodiscard]] std::size_t get_num_cores() const
        {
            if (num_cores_ != 0)
            {
                return num_cores_;
            }

            if constexpr (std::is_same_v<Policy, launch::sync_policy>)
            {
                return 1;
            }
            else
            {
                if (policy_.get_policy() == hpx::launch_policy::sync)
                {
                    return 1;
                }
                return pool()->get_os_thread_count();
            }
        }

        [[nodiscard]] std::size_t get_first_core() const noexcept
        {
            return first_core_;
        }

        HPX_FORCEINLINE static constexpr std::uint32_t wrapped_pu_num(
            std::uint32_t const pu, bool const needs_wraparound,
            std::uint32_t const available_threads) noexcept
        {
            if (!needs_wraparound || pu < available_threads)
            {
                return pu;
            }
            return pu % available_threads;
        }

        hpx::threads::mask_type pu_mask() const
        {
            return pu_mask(static_cast<std::uint32_t>(
                pool()->get_active_os_thread_count()));
        }

        // the mask for the given number of active worker threads of the
        // pool, as read once by the caller
        hpx::threads::mask_type pu_mask(
            std::uint32_t const available_threads) const
        {
            auto const num_threads = get_num_cores();
            bool const needs_wraparound =
                num_threads > available_threads || get_first_core() != 0;

            std::uint32_t const overall_threads =    //-V101
                hpx::threads::hardware_concurrency();
            auto mask = hpx::threads::mask_type();
            hpx::threads::resize(mask, overall_threads);

            auto const& rp = hpx::resource::get_partitioner();
            for (std::uint32_t i = 0; i != num_threads; ++i)
            {
                auto const thread_mask = rp.get_pu_mask(wrapped_pu_num(
                    static_cast<std::uint32_t>(i + get_first_core()),
                    needs_wraparound, available_threads));
                for (std::uint32_t j = 0; j != overall_threads; ++j)
                {
                    if (threads::test(thread_mask, j))
                    {
                        threads::set(mask, j);
                    }
                }
            }

            return mask;
        }

        threads::thread_pool_base* pool() const
        {
            return pool_ ? pool_ : threads::detail::get_self_or_default_pool();
        }

        // the costs of this executor (see query(get_chunking_costs_t)),
        // cached for the executors of the pool with the same processing
        // units until the values they come from change
        [[nodiscard]] experimental::chunking_costs cached_chunking_costs()
            const noexcept
        {
            namespace detail = experimental::detail;
            try
            {
                std::size_t const num_cores = get_num_cores();

                // the composition of the pool only if values for one are
                // configured: then the costs depend on the processing units
                // (which wrap around the active worker threads), else on the
                // number of cores only
                bool const compositions = detail::has_executor_compositions();

                // outside the runtime there is no pool to cache them for
                threads::thread_pool_base const* p = nullptr;
                try
                {
                    p = pool();
                }
                catch (...)
                {
                    return compositions ? detail::get_executor_chunking_costs(
                                              "parallel", pu_mask()) :
                                          detail::get_executor_chunking_costs(
                                              "parallel", num_cores);
                }

                // the active worker threads read once, for the key and the
                // mask alike, so that the costs cached under a key are those
                // of its processing units
                std::size_t const available =
                    compositions ? p->get_active_os_thread_count() : 0;
                auto const compute = [&]() -> detail::chunking_costs_lookup {
                    if (compositions)
                    {
                        return detail::lookup_executor_chunking_costs(
                            "parallel",
                            pu_mask(static_cast<std::uint32_t>(available)));
                    }
                    return {detail::get_executor_chunking_costs(
                                "parallel", num_cores),
                        true};
                };

                return detail::get_pool_chunking_costs(p->get_pool_index(),
                    num_cores, compositions, get_first_core(), available,
                    compute);
            }
            catch (...)
            {
                // the runtime isn't running
                return detail::get_default_chunking_costs();
            }
        }

    public:
        /// \cond NOINTERNAL
        threads::thread_pool_base* pool_ = nullptr;
        Policy policy_;
        std::size_t first_core_ = 0;
        std::size_t num_cores_ = 0;
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        char const* annotation_ = nullptr;
#endif
        /// \endcond
    };

    ////////////////////////////////////////////////////////////////////////////
    // parallel executor that uses a flat index_queue for spawning threads
    HPX_CXX_CORE_EXPORT template <typename Policy,
        bool HierarchicalSpawning = false>
    struct parallel_policy_executor : parallel_policy_executor_base<Policy>
    {
        using base_type = parallel_policy_executor_base<Policy>;

        // Create a new parallel executor
        constexpr explicit parallel_policy_executor(
            threads::thread_priority priority,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(priority, stacksize, schedulehint, l)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_stacksize stacksize,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(stacksize, schedulehint, l)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_schedule_hint schedulehint,
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(schedulehint, l)
        {
        }

        constexpr explicit parallel_policy_executor(Policy l) noexcept
          : base_type(l)
        {
        }

        constexpr parallel_policy_executor() noexcept = default;

        constexpr explicit parallel_policy_executor(
            threads::thread_pool_base* pool, Policy l) noexcept
          : base_type(pool, l)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_pool_base* pool,
            threads::thread_priority priority =
                threads::thread_priority::default_,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(pool, priority, stacksize, schedulehint, l)
        {
        }

        parallel_policy_executor(parallel_policy_executor const&) = default;
        parallel_policy_executor(parallel_policy_executor&&) = default;
        parallel_policy_executor& operator=(
            parallel_policy_executor const&) = default;
        parallel_policy_executor& operator=(
            parallel_policy_executor&&) = default;

#if defined(__NVCC__) || defined(__CUDACC__)
        constexpr ~parallel_policy_executor() {}
#endif

        [[nodiscard]] auto query(experimental::with_processing_units_count_t,
            std::size_t num_cores) const
        {
            return base_type::with_num_cores(
                parallel_policy_executor(*this), num_cores);
        }

        // the parameters choose the number of cores of a loop (see
        // processing_units_count below), so they tell whether it runs on one
        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] constexpr bool query(experimental::runs_on_one_core_t,
            Parameters&& params, hpx::chrono::steady_duration const& iter_dur,
            std::size_t num_tasks) const noexcept
        {
            return experimental::detail::parameters_runs_on_one_core(
                params, *this, iter_dur, num_tasks);
        }

        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] std::size_t query(experimental::processing_units_count_t,
            Parameters&& params,
            hpx::chrono::steady_duration const& iter_dur =
                hpx::chrono::null_duration,
            std::size_t num_tasks = 0) const
        {
            if constexpr (requires(std::decay_t<Parameters> const& p,
                              parallel_policy_executor const& e,
                              hpx::chrono::steady_duration const& d) {
                              p.processing_units_count(e, d, std::size_t{});
                          })
            {
                return HPX_FORWARD(Parameters, params)
                    .processing_units_count(*this, iter_dur, num_tasks);
            }
            else
            {
                return this->get_num_cores();
            }
        }

        [[nodiscard]] auto query(experimental::with_first_core_t,
            std::size_t first_core) const noexcept
        {
            return base_type::with_first_core(
                parallel_policy_executor(*this), first_core);
        }

        [[nodiscard]] constexpr std::size_t query(
            experimental::get_first_core_t) const noexcept
        {
            return this->get_first_core();
        }

        // the smallest of the chunking costs this executor may get (see
        // has_configured_chunking_costs_v)
        [[nodiscard]] static experimental::detail::chunking_cost_bounds query(
            experimental::detail::get_chunking_cost_bounds_t) noexcept
        {
            return experimental::detail::get_chunking_cost_bounds(
                experimental::detail::chunking_cost_executor::parallel);
        }

        // the minimal run time of a chunk and what more than one core costs
        // on this executor (hpx.task_size_chunk_size.parallel), or the
        // defaults
        [[nodiscard]] experimental::chunking_costs query(
            experimental::get_chunking_costs_t) const noexcept
        {
            return this->cached_chunking_costs();
        }

        [[nodiscard]] auto query(
            experimental::get_processing_units_mask_t) const
        {
            return this->pu_mask();
        }

        [[nodiscard]] auto query(experimental::get_cores_mask_t) const
        {
            return this->pool()->get_used_processing_units(
                this->get_num_cores(), true);
        }

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        [[nodiscard]] auto query(
            experimental::with_annotation_t, char const* annotation) const
        {
            return base_type::with_annotation(*this, annotation);
        }

        [[nodiscard]] auto query(
            experimental::with_annotation_t, std::string annotation) const
        {
            return base_type::with_annotation(*this, HPX_MOVE(annotation));
        }

        [[nodiscard]] constexpr char const* query(
            experimental::get_annotation_t) const noexcept
        {
            return this->annotation_;
        }
#endif

        // Generic scheduling property forwarding via embedded policy
        template <typename Tag, typename Property>
            requires(
                hpx::execution::experimental::is_scheduling_property_v<Tag> &&
                requires(Tag t, Policy const& pol, Property&& p) {
                    t(pol, HPX_FORWARD(Property, p));
                })
        [[nodiscard]] auto query(Tag tag, Property&& prop) const
        {
            auto exec_with_prop = *this;
            exec_with_prop.policy(
                tag(exec_with_prop.policy(), HPX_FORWARD(Property, prop)));
            return exec_with_prop;
        }

        template <typename Tag>
            requires(
                hpx::execution::experimental::is_scheduling_property_v<Tag> &&
                requires(Tag t, Policy const& pol) { t(pol); })
        [[nodiscard]] auto query(Tag tag) const
        {
            return tag(this->policy());
        }

    public:
        // Execution interface as member functions
        template <typename F, typename... Ts>
        decltype(auto) sync_execute(F&& f, Ts&&... ts) const
        {
            return this->sync_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename... Ts>
        decltype(auto) async_execute(F&& f, Ts&&... ts) const
        {
            return this->async_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename Future, typename... Ts>
        decltype(auto) then_execute(
            F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return this->then_impl(HPX_FORWARD(F, f),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename... Ts>
        void post(F&& f, Ts&&... ts) const
        {
            this->post_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename Future, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_then_execute(
            F&& f, S const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return base_type::bulk_then_impl(*this, HPX_FORWARD(F, f), shape,
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_sync_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            HPX_ASSERT(!hpx::threads::do_not_combine_tasks(
                this->policy().get_hint().sharing_mode()));

            return parallel::execution::detail::index_queue_bulk_sync_execute(
                desc, this->pool(), this->get_first_core(),
                this->get_num_cores(), this->policy_, HPX_FORWARD(F, f), shape,
                this->pu_mask(), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_async_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            HPX_ASSERT(!hpx::threads::do_not_combine_tasks(
                this->policy().get_hint().sharing_mode()));

            return parallel::execution::detail::index_queue_bulk_async_execute(
                desc, this->pool(), this->get_first_core(),
                this->get_num_cores(), this->policy_, HPX_FORWARD(F, f), shape,
                this->pu_mask(), HPX_FORWARD(Ts, ts)...);
        }

        // Run f(job, ts...) for the jobs of a static job graph, a job after
        // the jobs of the nodes it waits for (see
        // hpx::parallel::execution::bulk_sync_execute_dependent).
        template <typename F,
            hpx::execution::experimental::static_job_graph Graph,
            typename... Ts>
        void bulk_sync_execute_dependent(
            F&& f, Graph const& graph, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            HPX_ASSERT(!hpx::threads::do_not_combine_tasks(
                this->policy().get_hint().sharing_mode()));

            parallel::execution::detail::
                index_queue_bulk_sync_execute_dependent(desc, this->pool(),
                    this->get_first_core(), this->get_num_cores(),
                    this->policy_, HPX_FORWARD(F, f), graph, this->pu_mask(),
                    HPX_FORWARD(Ts, ts)...);
        }

        // The asynchronous form: the graph has to outlive the returned
        // future.
        template <typename F,
            hpx::execution::experimental::static_job_graph Graph,
            typename... Ts>
        hpx::future<void> bulk_async_execute_dependent(
            F&& f, Graph const& graph, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            HPX_ASSERT(!hpx::threads::do_not_combine_tasks(
                this->policy().get_hint().sharing_mode()));

            return parallel::execution::detail::
                index_queue_bulk_async_execute_dependent(desc, this->pool(),
                    this->get_first_core(), this->get_num_cores(),
                    this->policy_, HPX_FORWARD(F, f), graph, this->pu_mask(),
                    HPX_FORWARD(Ts, ts)...);
        }

        decltype(auto) to_non_par() const
        {
            if constexpr (std::is_same_v<Policy, launch::sync_policy>)
            {
                return *this;
            }
            else
            {
                auto non_par_exec =
                    parallel_policy_executor<launch::sync_policy>(this->pool_,
                        launch::sync_policy(this->policy_.priority(),
                            this->policy_.stacksize(), this->policy_.hint()));

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
                return hpx::execution::experimental::with_annotation(
                    HPX_MOVE(non_par_exec), this->annotation_);
#else
                return non_par_exec;
#endif
            }
        }
        /// \endcond

    public:
        /// \cond NOINTERNAL
        constexpr hpx::execution::experimental::executor_scheduler<
            parallel_policy_executor>
            query(hpx::execution::experimental::get_scheduler_t) const noexcept;

        constexpr bool operator==(
            parallel_policy_executor const& rhs) const noexcept
        {
            return base_type::policy_ == rhs.policy_ &&
                base_type::pool_ == rhs.pool_;
        }

        constexpr bool operator!=(
            parallel_policy_executor const& rhs) const noexcept
        {
            return !(*this == rhs);
        }

        [[nodiscard]] constexpr parallel_policy_executor const& context()
            const noexcept
        {
            return *this;
        }
        /// \endcond

    private:
        /// \cond NOINTERNAL
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const /* version */)
        {
            // clang-format off
            ar & base_type::policy_ & base_type::first_core_
               & base_type::num_cores_;
            // clang-format on
        }
        /// \endcond
    };

    ////////////////////////////////////////////////////////////////////////////
    // parallel executor that spawns threads hierarchically
    template <typename Policy>
    struct parallel_policy_executor<Policy, true>
      : parallel_policy_executor_base<Policy>
    {
        using base_type = parallel_policy_executor_base<Policy>;

        // Create a new parallel executor
        constexpr explicit parallel_policy_executor(
            threads::thread_priority priority,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l =
                parallel::execution::detail::get_default_policy<Policy>::call(),
            std::size_t const hierarchical_threshold =
                hierarchical_threshold_default_) noexcept
          : base_type(priority, stacksize, schedulehint, l)
          , hierarchical_threshold_(hierarchical_threshold)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_stacksize stacksize,
            threads::thread_schedule_hint schedulehint = {},
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(stacksize, schedulehint, l)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_schedule_hint schedulehint,
            Policy l = parallel::execution::detail::get_default_policy<
                Policy>::call()) noexcept
          : base_type(schedulehint, l)
        {
        }

        constexpr explicit parallel_policy_executor(Policy l) noexcept
          : base_type(l)
        {
        }

        constexpr parallel_policy_executor() noexcept = default;

        constexpr explicit parallel_policy_executor(
            threads::thread_pool_base* pool, Policy l,
            std::size_t const hierarchical_threshold =
                hierarchical_threshold_default_) noexcept
          : base_type(pool, l)
          , hierarchical_threshold_(hierarchical_threshold)
        {
        }

        constexpr explicit parallel_policy_executor(
            threads::thread_pool_base* pool,
            threads::thread_priority priority =
                threads::thread_priority::default_,
            threads::thread_stacksize stacksize =
                threads::thread_stacksize::default_,
            threads::thread_schedule_hint schedulehint = {},
            Policy l =
                parallel::execution::detail::get_default_policy<Policy>::call(),
            std::size_t const hierarchical_threshold =
                hierarchical_threshold_default_) noexcept
          : base_type(pool, priority, stacksize, schedulehint, l)
          , hierarchical_threshold_(hierarchical_threshold)
        {
        }

        constexpr void set_hierarchical_threshold(
            std::size_t const threshold) noexcept
        {
            hierarchical_threshold_ = threshold;
        }

        parallel_policy_executor(parallel_policy_executor const&) = default;
        parallel_policy_executor(parallel_policy_executor&&) = default;
        parallel_policy_executor& operator=(
            parallel_policy_executor const&) = default;
        parallel_policy_executor& operator=(
            parallel_policy_executor&&) = default;

        ~parallel_policy_executor() = default;

        [[nodiscard]] auto query(experimental::with_processing_units_count_t,
            std::size_t num_cores) const
        {
            return base_type::with_num_cores(
                parallel_policy_executor(*this), num_cores);
        }

        // the parameters choose the number of cores of a loop (see
        // processing_units_count below), so they tell whether it runs on one
        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] constexpr bool query(experimental::runs_on_one_core_t,
            Parameters&& params, hpx::chrono::steady_duration const& iter_dur,
            std::size_t num_tasks) const noexcept
        {
            return experimental::detail::parameters_runs_on_one_core(
                params, *this, iter_dur, num_tasks);
        }

        template <typename Parameters>
            requires(hpx::executor_parameters<Parameters>)
        [[nodiscard]] std::size_t query(experimental::processing_units_count_t,
            Parameters&& params,
            hpx::chrono::steady_duration const& iter_dur =
                hpx::chrono::null_duration,
            std::size_t num_tasks = 0) const
        {
            if constexpr (requires(std::decay_t<Parameters> const& p,
                              parallel_policy_executor const& e,
                              hpx::chrono::steady_duration const& d) {
                              p.processing_units_count(e, d, std::size_t{});
                          })
            {
                return HPX_FORWARD(Parameters, params)
                    .processing_units_count(*this, iter_dur, num_tasks);
            }
            else
            {
                return this->get_num_cores();
            }
        }

        [[nodiscard]] auto query(experimental::with_first_core_t,
            std::size_t first_core) const noexcept
        {
            return base_type::with_first_core(
                parallel_policy_executor(*this), first_core);
        }

        [[nodiscard]] constexpr std::size_t query(
            experimental::get_first_core_t) const noexcept
        {
            return this->get_first_core();
        }

        // the smallest of the chunking costs this executor may get (see
        // has_configured_chunking_costs_v)
        [[nodiscard]] static experimental::detail::chunking_cost_bounds query(
            experimental::detail::get_chunking_cost_bounds_t) noexcept
        {
            return experimental::detail::get_chunking_cost_bounds(
                experimental::detail::chunking_cost_executor::parallel);
        }

        // the minimal run time of a chunk and what more than one core costs
        // on this executor (hpx.task_size_chunk_size.parallel), or the
        // defaults
        [[nodiscard]] experimental::chunking_costs query(
            experimental::get_chunking_costs_t) const noexcept
        {
            return this->cached_chunking_costs();
        }

        [[nodiscard]] auto query(
            experimental::get_processing_units_mask_t) const
        {
            return this->pu_mask();
        }

        [[nodiscard]] auto query(experimental::get_cores_mask_t) const
        {
            return this->pool()->get_used_processing_units(
                this->get_num_cores(), true);
        }

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        [[nodiscard]] auto query(
            experimental::with_annotation_t, char const* annotation) const
        {
            return base_type::with_annotation(*this, annotation);
        }

        [[nodiscard]] auto query(
            experimental::with_annotation_t, std::string annotation) const
        {
            return base_type::with_annotation(*this, HPX_MOVE(annotation));
        }

        [[nodiscard]] constexpr char const* query(
            experimental::get_annotation_t) const noexcept
        {
            return this->annotation_;
        }
#endif

        // Generic scheduling property forwarding via embedded policy
        template <typename Tag, typename Property>
            requires(
                hpx::execution::experimental::is_scheduling_property_v<Tag> &&
                requires(Tag t, Policy const& pol, Property&& p) {
                    t(pol, HPX_FORWARD(Property, p));
                })
        [[nodiscard]] auto query(Tag tag, Property&& prop) const
        {
            auto exec_with_prop = *this;
            exec_with_prop.policy(
                tag(exec_with_prop.policy(), HPX_FORWARD(Property, prop)));
            return exec_with_prop;
        }

        template <typename Tag>
            requires(
                hpx::execution::experimental::is_scheduling_property_v<Tag> &&
                requires(Tag t, Policy const& pol) { t(pol); })
        [[nodiscard]] auto query(Tag tag) const
        {
            return tag(this->policy());
        }

    public:
        // Execution interface as member functions
        template <typename F, typename... Ts>
        decltype(auto) sync_execute(F&& f, Ts&&... ts) const
        {
            return this->sync_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename... Ts>
        decltype(auto) async_execute(F&& f, Ts&&... ts) const
        {
            return this->async_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename Future, typename... Ts>
        decltype(auto) then_execute(
            F&& f, Future&& predecessor, Ts&&... ts) const
        {
            return this->then_impl(HPX_FORWARD(F, f),
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename... Ts>
        void post(F&& f, Ts&&... ts) const
        {
            this->post_impl(HPX_FORWARD(F, f), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename Future, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_then_execute(
            F&& f, S const& shape, Future&& predecessor, Ts&&... ts) const
        {
            return base_type::bulk_then_impl(*this, HPX_FORWARD(F, f), shape,
                HPX_FORWARD(Future, predecessor), HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_sync_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            return parallel::execution::detail::hierarchical_bulk_sync_execute(
                desc, this->pool(), this->get_first_core(),
                this->get_num_cores(), hierarchical_threshold_, this->policy_,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        template <typename F, typename S, typename... Ts>
            requires(!std::is_integral_v<S>)
        decltype(auto) bulk_async_execute(
            F&& f, S const& shape, Ts&&... ts) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            hpx::threads::thread_description desc(f, this->annotation_);
#else
            hpx::threads::thread_description desc(f);
#endif

            return parallel::execution::detail::hierarchical_bulk_async_execute(
                desc, this->pool(), this->get_first_core(),
                this->get_num_cores(), hierarchical_threshold_, this->policy_,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }

        decltype(auto) to_non_par() const
        {
            if constexpr (std::is_same_v<Policy, launch::sync_policy>)
            {
                return *this;
            }
            else
            {
                auto non_par_exec =
                    parallel_policy_executor<launch::sync_policy, true>(
                        this->pool_,
                        launch::sync_policy(this->policy_.priority(),
                            this->policy_.stacksize(), this->policy_.hint()),
                        hierarchical_threshold_);

#if defined(HPX_HAVE_THREAD_DESCRIPTION)
                return hpx::execution::experimental::with_annotation(
                    HPX_MOVE(non_par_exec), this->annotation_);
#else
                return non_par_exec;
#endif
            }
        }
        /// \endcond

    public:
        /// \cond NOINTERNAL
        constexpr bool operator==(
            parallel_policy_executor const& rhs) const noexcept
        {
            return base_type::policy_ == rhs.policy_ &&
                base_type::pool_ == rhs.pool_ &&
                hierarchical_threshold_ == rhs.hierarchical_threshold_;
        }

        constexpr bool operator!=(
            parallel_policy_executor const& rhs) const noexcept
        {
            return !(*this == rhs);
        }

        [[nodiscard]] constexpr parallel_policy_executor const& context()
            const noexcept
        {
            return *this;
        }

        constexpr hpx::execution::experimental::executor_scheduler<
            parallel_policy_executor>
            query(hpx::execution::experimental::get_scheduler_t) const noexcept;

    private:
        /// \cond NOINTERNAL
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& ar, unsigned int const /* version */)
        {
            // clang-format off
            ar & base_type::policy_ & hierarchical_threshold_
               & base_type::first_core_ & base_type::num_cores_;
            // clang-format on
        }
        /// \endcond

    private:
        /// \cond NOINTERNAL
        static constexpr std::size_t hierarchical_threshold_default_ = 7;
        std::size_t hierarchical_threshold_ = hierarchical_threshold_default_;
        /// \endcond
    };

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy, true> to_hierarchical_spawning(
        parallel_policy_executor<Policy>& exec) noexcept
    {
        parallel_policy_executor<Policy, true> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy, true> to_hierarchical_spawning(
        parallel_policy_executor<Policy>&& exec) noexcept
    {
        parallel_policy_executor<Policy, true> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy, true> to_hierarchical_spawning(
        parallel_policy_executor<Policy> const& exec) noexcept
    {
        parallel_policy_executor<Policy, true> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Executor>
    constexpr Executor to_hierarchical_spawning(Executor&& exec) noexcept
    {
        return HPX_FORWARD(Executor, exec);
    }

    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy> to_non_hierarchical_spawning(
        parallel_policy_executor<Policy, true>& exec) noexcept
    {
        parallel_policy_executor<Policy> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy> to_non_hierarchical_spawning(
        parallel_policy_executor<Policy, true>&& exec) noexcept
    {
        parallel_policy_executor<Policy> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Policy>
    constexpr parallel_policy_executor<Policy> to_non_hierarchical_spawning(
        parallel_policy_executor<Policy, true> const& exec) noexcept
    {
        parallel_policy_executor<Policy> ret(exec.pool_, exec.policy_);
        ret.first_core_ = exec.first_core_;
        ret.num_cores_ = exec.num_cores_;
        return ret;
    }

    HPX_CXX_CORE_EXPORT template <typename Executor>
    constexpr Executor to_non_hierarchical_spawning(Executor&& exec) noexcept
    {
        return HPX_FORWARD(Executor, exec);
    }

    HPX_CXX_CORE_EXPORT using parallel_executor =
        parallel_policy_executor<hpx::launch>;

    HPX_CXX_CORE_EXPORT using parallel_executor_spawn_hierarchically =
        parallel_policy_executor<hpx::launch, true>;
}    // namespace hpx::execution

namespace hpx::traits {

    // the launch policy, the cores and (spawning hierarchically) the
    // threshold: as the policy answers
    template <typename Policy, bool HierarchicalSpawning>
    struct needs_preprocessing<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::bool_constant<needs_preprocessing_v<Policy>>
    {
    };
}    // namespace hpx::traits

namespace hpx::execution::experimental {

    /// \cond NOINTERNAL
    template <typename Policy, bool HierarchicalSpawning>
    struct is_one_way_executor<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::true_type
    {
    };

    template <typename Policy, bool HierarchicalSpawning>
    struct is_never_blocking_one_way_executor<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::true_type
    {
    };

    template <typename Policy, bool HierarchicalSpawning>
    struct is_two_way_executor<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::true_type
    {
    };

    template <typename Policy, bool HierarchicalSpawning>
    struct is_bulk_one_way_executor<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::true_type
    {
    };

    template <typename Policy, bool HierarchicalSpawning>
    struct is_bulk_two_way_executor<
        hpx::execution::parallel_policy_executor<Policy, HierarchicalSpawning>>
      : std::true_type
    {
    };
    /// \endcond
}    // namespace hpx::execution::experimental

// Break circular dependency: executor_scheduler.hpp includes post.hpp which
// references parallel_executor. Include it here after the class is complete.
#include <hpx/executors/executor_scheduler.hpp>

namespace hpx::execution {
    template <typename Policy, bool HierarchicalSpawning>
    constexpr hpx::execution::experimental::executor_scheduler<
        parallel_policy_executor<Policy, HierarchicalSpawning>>
    parallel_policy_executor<Policy, HierarchicalSpawning>::query(
        hpx::execution::experimental::get_scheduler_t) const noexcept
    {
        return hpx::execution::experimental::executor_scheduler<
            parallel_policy_executor>(*this);
    }
}    // namespace hpx::execution
