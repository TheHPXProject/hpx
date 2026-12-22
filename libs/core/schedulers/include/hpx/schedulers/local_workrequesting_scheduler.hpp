//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/affinity.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/schedulers/lockfree_queue_backends.hpp>
#include <hpx/schedulers/queue_helpers.hpp>
#include <hpx/schedulers/thread_queue.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
// The scheduler implemented here is adapted from the ideas described in chapter
// 3 of Andreas Prell's PhD thesis 'Embracing Explicit Communication in
// Work-Stealing Runtime Systems' (see: https://epub.uni-bayreuth.de/2990/).
// While it's being described as a work-stealing scheduler, it relies on a
// different working principle if compared to the classic work-stealing. Instead
// of actively pulling work from the work queues of neighboring cores it relies
// on a push model. Cores that run out of work post steal requests that are
// handled by cores that have work available by actively sending tasks to the
// requesting core.
//
// When a worker runs out of tasks, it becomes a thief by sending steal requests
// to selected victim workers, those either reply with tasks or signal that they
// have no tasks left. A steal request is a message containing the thief's ID, a
// reference to a channel for sending tasks from victim to thief, and other
// information needed for thread coordination.
//
// When the runtime system starts up, every worker allocates two channels: a
// channel for receiving steal requests and a channel for receiving tasks. A
// reference to the latter is stored in steal requests, and workers use this
// reference to send tasks. By "owning" two channels, workers are able to
// receive steal requests and tasks independently of other workers, which in
// turn enables efficient channel implementations based on single-consumer
// queues. The total number of channels grows linearly with the number of
// workers: n workers allocate 2n channels to communicate with each other.
//
// Matching traditional work stealing, we allow one outstanding steal request
// per worker. This decision has two important consequences: (1) The number of
// steal requests is bounded by n, the number of workers. (2) A thief will never
// receive tasks from more than one victim at a time. It follows from (1) that a
// channel capacity of n - 1 is sufficient to deal with other workers' steal
// requests since no more than n - 1 thieves may request tasks from a single
// victim. We actually increase the capacity to n so that steal requests can be
// returned to their senders, for instance, in case of repeated failure. (2)
// implies that, at any given time, a task channel has at most one sender and
// one receiver, meeting the requirements for an SPSC implementation.
//
// In summary, every worker allocates two specialized channels: an MPSC channel
// where it receives steal requests and an SPSC channel where it receives tasks.
// Steal requests are forwarded rather than acknowledged, letting workers steal
// on behalf of others upon receiving steal requests that cannot be handled.
// Random victim selection fits in well with forwarding steal requests, but may
// cause a lot of communication if only few workers have tasks left. Stealing
// half of a victim's tasks (steal-half) is straightforward to implement with
// private task queues, especially when shared memory is available, in which
// case tasks do not need to be copied. While steal-half is important to tackle
// fine-grained parallelism, polling is necessary to achieve short message
// handling delays when workers schedule long-running tasks.

namespace hpx::threads::policies {

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
    HPX_CXX_CORE_EXPORT using default_local_workrequesting_scheduler_terminated_queue =
        lockfree_lifo;
#else
    HPX_CXX_CORE_EXPORT using default_local_workrequesting_scheduler_terminated_queue =
        lockfree_fifo;
#endif

    namespace detail {

        ////////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename IsWorkerActive>
        std::size_t select_numa_worker(
            std::vector<std::size_t> const& domain_workers, std::size_t start,
            IsWorkerActive&&
                is_active) noexcept(std::is_nothrow_invocable_r_v<bool,
            IsWorkerActive&, std::size_t>)
        {
            std::size_t const num_workers = domain_workers.size();
            for (std::size_t i = 0; i != num_workers; ++i)
            {
                std::size_t const worker =
                    domain_workers[(start + i) % num_workers];
                if (is_active(worker))
                {
                    return worker;
                }
            }
            return static_cast<std::size_t>(-1);
        }

        HPX_CXX_CORE_EXPORT inline std::size_t select_numa_worker(
            std::vector<std::size_t> const& domain_workers,
            std::size_t start) noexcept
        {
            return select_numa_worker(domain_workers, start,
                [](std::size_t) noexcept { return true; });
        }

        ////////////////////////////////////////////////////////////////////////
        inline unsigned int random_seed() noexcept
        {
            std::random_device rd;
            return rd();
        }

        HPX_CXX_CORE_EXPORT struct workrequesting_victim_masks
        {
            mask_type local_;
            mask_type remote_;
            bool has_local_victims_ = false;
            bool has_remote_victims_ = false;
        };

        HPX_CXX_CORE_EXPORT inline workrequesting_victim_masks
        make_workrequesting_victim_masks(std::size_t num_thread,
            std::vector<std::size_t> const& worker_domains,
            std::vector<std::size_t> const& remote_domains)
        {
            workrequesting_victim_masks masks;
            resize(masks.local_, worker_domains.size());
            resize(masks.remote_, worker_domains.size());
            reset(masks.local_);
            reset(masks.remote_);

            std::size_t const local_domain = worker_domains[num_thread];
            for (std::size_t worker = 0; worker != worker_domains.size();
                ++worker)
            {
                bool const local = worker_domains[worker] == local_domain;
                bool const remote =
                    std::find(remote_domains.begin(), remote_domains.end(),
                        worker_domains[worker]) != remote_domains.end();

                if (worker == num_thread || !local)
                {
                    set(masks.local_, worker);
                }
                else
                {
                    masks.has_local_victims_ = true;
                }
                if (worker == num_thread || !remote)
                {
                    set(masks.remote_, worker);
                }
                else
                {
                    masks.has_remote_victims_ = true;
                }
            }
            return masks;
        }

        HPX_CXX_CORE_EXPORT inline std::int64_t
        get_workrequesting_staged_steal_minimum(std::int64_t idle_loop_count,
            std::int64_t max_idle_loop_count,
            std::int64_t steal_staged_threshold,
            std::int64_t min_tasks_to_steal_staged_early) noexcept
        {
            if (idle_loop_count <= steal_staged_threshold)
            {
                return -1;
            }
            if (idle_loop_count <= max_idle_loop_count / 2)
            {
                return min_tasks_to_steal_staged_early;
            }
            return 0;
        }

        HPX_CXX_CORE_EXPORT inline bool has_enough_workrequesting_staged_tasks(
            std::int64_t staged_count, std::int64_t request_minimum,
            std::int64_t configured_minimum) noexcept
        {
            return request_minimum >= 0 && staged_count != 0 &&
                staged_count >=
                (std::max) (request_minimum, configured_minimum);
        }

        HPX_CXX_CORE_EXPORT inline std::size_t
        get_workrequesting_pending_steal_count(std::int64_t pending_count,
            std::int64_t min_tasks_to_steal_pending, bool steal_half) noexcept
        {
            if (pending_count == 0 ||
                pending_count < min_tasks_to_steal_pending)
            {
                return 0;
            }
            return steal_half ? static_cast<std::size_t>(pending_count / 2) : 1;
        }

        ////////////////////////////////////////////////////////////////////////
        struct workrequesting_init_parameter
        {
            workrequesting_init_parameter(std::size_t num_queues,
                detail::affinity_data const& affinity_data,
                std::size_t num_high_priority_queues = static_cast<std::size_t>(
                    -1),
                thread_queue_init_parameters const& thread_queue_init =
                    thread_queue_init_parameters{},
                char const* description = "local_workrequesting_scheduler",
                numa_sensitive_mode numa_sensitive =
                    numa_sensitive_mode::boundary)
              : num_queues_(num_queues)
              , num_high_priority_queues_(
                    num_high_priority_queues == static_cast<std::size_t>(-1) ?
                        num_queues :
                        num_high_priority_queues)
              , thread_queue_init_(thread_queue_init)
              , affinity_data_(affinity_data)
              , description_(description)
              , numa_sensitive_(numa_sensitive)
            {
            }

            workrequesting_init_parameter(std::size_t num_queues,
                detail::affinity_data const& affinity_data,
                char const* description)
              : num_queues_(num_queues)
              , num_high_priority_queues_(num_queues)
              , affinity_data_(affinity_data)
              , description_(description)
            {
            }

            std::size_t num_queues_;
            std::size_t num_high_priority_queues_;
            thread_queue_init_parameters thread_queue_init_;
            detail::affinity_data const& affinity_data_;
            char const* description_;
            numa_sensitive_mode numa_sensitive_ = numa_sensitive_mode::boundary;
        };

        struct workrequesting_task_data
        {
            explicit workrequesting_task_data(
                std::uint16_t num_thread = static_cast<std::uint16_t>(-1),
                bool const from_high_priority_queue = false) noexcept
              : num_thread_(num_thread)
              , from_high_priority_queue_(from_high_priority_queue)
            {
            }

            // core number this task data originated from
            std::uint16_t num_thread_;
            // preserve queue precedence when stored priority differs
            bool from_high_priority_queue_;

            static constexpr std::size_t max_inline_tasks = 32;
            hpx::detail::small_vector<thread_id_ref_type, max_inline_tasks>
                tasks_;
        };

        using workrequesting_task_channel =
            lcos::local::channel_spsc<workrequesting_task_data,
                lcos::local::channel_mode::dont_support_close>;

        ////////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT struct workrequesting_steal_request
        {
            enum class state : std::uint16_t
            {
                working = 0,
                idle = 2,
                failed = 4
            };

            workrequesting_steal_request() = default;

            workrequesting_steal_request(std::size_t const num_thread,
                workrequesting_task_channel* channel, mask_cref_type victims,
                bool idle, bool const stealhalf,
                bool const steal_high_priority = false,
                bool const remote = false,
                std::int64_t min_tasks_to_steal_staged = -1)
              : channel_(channel)
              , victims_(victims)
              , num_thread_(static_cast<std::uint16_t>(num_thread))
              , attempt_(static_cast<std::uint16_t>(count(victims) - 1))
              , min_tasks_to_steal_staged_(min_tasks_to_steal_staged)
              , state_(idle ? state::idle : state::working)
              , stealhalf_(stealhalf)
              , steal_high_priority_(steal_high_priority)
              , remote_(remote)
            {
            }

            workrequesting_task_channel* channel_ = nullptr;
            mask_type victims_ = mask_type();
            std::uint16_t num_thread_ = static_cast<std::uint16_t>(-1);
            std::uint16_t attempt_ = 0;
            // A negative value disables staged stealing for this request. The
            // value is fixed when the thief creates the request and remains
            // unchanged while the request visits possible victims.
            std::int64_t min_tasks_to_steal_staged_ = -1;
            state state_ = state::failed;
            // true ? attempt steal-half : attempt steal-one
            bool stealhalf_ = true;
            bool steal_high_priority_ = false;
            bool remote_ = false;
        };

        using workrequesting_steal_request_channel =
            lcos::local::channel_mpsc<workrequesting_steal_request,
                lcos::local::channel_mode::dont_support_close>;
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// The numbers of the steal-half rule of a worker: after every interval
    /// successful steals (steal requests that were answered with at least one
    /// task), the worker compares the tasks it executed in that time with the
    /// successful steals it counted, and decides whether its next requests
    /// ask for half of the victim's pending tasks or for a single one (see
    /// next_steal_half).
    HPX_CXX_CORE_EXPORT struct steal_half_settings
    {
        /// the number of successful steals after which the worker decides
        /// again (at least 1)
        std::uint32_t interval;

        /// steal half if the worker executed at least this many tasks per
        /// successful steal
        float enable_ratio;

        /// steal half again after an interval of stealing single tasks if
        /// the worker executed at most this many tasks per successful steal
        float disable_ratio;
    };

    /// The steal-half rule: whether a worker steals half of the pending tasks
    /// of a victim (true) or a single task (false) during the next interval,
    /// given whether it did so during the last one (current) and the tasks it
    /// executed per successful steal during that one (ratio).
    ///
    /// - ratio >= enable_ratio: steal half.
    /// - otherwise, a worker that stole half steals single tasks.
    /// - otherwise, a worker that stole single tasks steals half again if
    ///   ratio <= disable_ratio, and keeps stealing single tasks if not.
    ///
    /// Between disable_ratio and enable_ratio the worker keeps stealing single
    /// tasks. If enable_ratio < disable_ratio, enable_ratio wins: a ratio of
    /// at least enable_ratio always selects stealing half.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr bool next_steal_half(
        bool const current, double const ratio,
        steal_half_settings const& settings) noexcept
    {
        if (ratio >= static_cast<double>(settings.enable_ratio))
        {
            return true;
        }
        if (current)
        {
            return false;
        }
        return ratio <= static_cast<double>(settings.disable_ratio);
    }

    /// The steal-half rule for the sample a worker counted: tasks_executed
    /// tasks executed during `steals` successful steals. The ratio is taken
    /// over the successful steals actually counted, not over
    /// settings.interval: the interval may have been reduced while the sample
    /// was counted, in which case the sample holds more steals than the
    /// interval. Without any successful steals there is no sample, and the
    /// worker keeps what it does (current).
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr bool next_steal_half(
        bool const current, std::uint32_t const tasks_executed,
        std::uint32_t const steals,
        steal_half_settings const& settings) noexcept
    {
        if (steals == 0)
        {
            return current;
        }
        return next_steal_half(current,
            static_cast<double>(tasks_executed) / static_cast<double>(steals),
            settings);
    }

    /// The rules of the local workrequesting scheduler: fixed, without a tuner
    /// (see fixed_scheduling_rules), with the numbers of the steal-half rule
    /// built in.
    HPX_CXX_CORE_EXPORT struct fixed_workrequesting_rules
      : fixed_scheduling_rules
    {
        /// the rules scheduler_base::idle_callback_with_rules is instantiated
        /// for
        using idle_rules = fixed_scheduling_rules;

        /// the scheduler wakes up workers with do_some_work only
        static constexpr bool tunes_wake = false;

        using fixed_scheduling_rules::fixed_scheduling_rules;

        /// The numbers of the steal-half rule, the same for all workers.
        [[nodiscard]] static constexpr steal_half_settings steal_half_for(
            std::size_t) noexcept
        {
            return {25, 2.0f, 1.0f};
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The local_workrequesting_scheduler maintains several queues of work
    // items (threads) per OS thread, where this OS thread pulls its next work
    // from.
    HPX_CXX_CORE_EXPORT template <typename Mutex = std::mutex,
        typename PendingQueuing = lockfree_fifo,
        typename StagedQueuing = concurrentqueue_fifo,
        typename TerminatedQueuing =
            default_local_workrequesting_scheduler_terminated_queue,
        typename Rules = fixed_workrequesting_rules>
    class local_workrequesting_scheduler : public scheduler_base
    {
    public:
        using has_periodic_maintenance = std::false_type;
        using thread_queue_type = thread_queue<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing>;
        using init_parameter_type = detail::workrequesting_init_parameter;

    private:
        ////////////////////////////////////////////////////////////////////////
        using task_data = detail::workrequesting_task_data;
        using task_channel = detail::workrequesting_task_channel;

        using steal_request = detail::workrequesting_steal_request;
        using steal_request_channel =
            detail::workrequesting_steal_request_channel;

        ////////////////////////////////////////////////////////////////////////
        struct scheduler_data
        {
            scheduler_data() = default;

            scheduler_data(scheduler_data const&) = delete;
            scheduler_data(scheduler_data&&) = delete;
            scheduler_data& operator=(scheduler_data const&) = delete;
            scheduler_data& operator=(scheduler_data&&) = delete;

            ~scheduler_data()
            {
                delete queue_;
                delete high_priority_queue_;
                delete bound_queue_;
                delete requests_;
                delete tasks_;
            }

            void init(std::size_t num_thread, std::size_t size,
                thread_queue_init_parameters const& queue_init,
                bool need_high_priority_queue)
            {
                if (queue_ == nullptr)
                {
                    num_thread_ = static_cast<std::uint16_t>(num_thread);

                    // initialize queues
                    queue_ = new thread_queue_type(queue_init);
                    if (need_high_priority_queue)
                    {
                        high_priority_queue_ =
                            new thread_queue_type(queue_init);
                    }
                    bound_queue_ = new thread_queue_type(queue_init);

                    // initialize channels needed for work stealing
                    requests_ = new steal_request_channel(size);
                    tasks_ = new task_channel(1);

                    // seed the generator used for victim selection on this
                    // core
                    gen_.seed(detail::random_seed());
                }
            }

            // initial affinity mask for this core
            mask_type victims_ = mask_type();
            mask_type remote_victims_ = mask_type();
            bool has_local_victims_ = false;
            bool has_remote_victims_ = false;

            // queues for threads scheduled on this core
            thread_queue_type* queue_ = nullptr;
            thread_queue_type* high_priority_queue_ = nullptr;
            thread_queue_type* bound_queue_ = nullptr;

            // channel for posting steal requests to this core (use
            // hpx::spinlock)
            steal_request_channel* requests_ = nullptr;

            // one channel per steal request per core
            task_channel* tasks_ = nullptr;

            // the number of outstanding steal requests
            std::uint16_t requested_ = 0;

            // handshake between this core (as a thief that is being stopped
            // or suspended) and a victim sending tasks to it, see
            // stop_accepting_tasks and handle_steal_request
            //
            // 32 bit wide to avoid emulated sub-word atomics (e.g. on
            // RISC-V), and on its own cache line as it is written by other
            // cores while this core keeps updating its other members.
            enum class task_channel_state : std::uint32_t
            {
                accepting,    // victims may send tasks
                sending,      // a victim is sending tasks right now
                closed        // core is stopping, don't send tasks
            };
            util::cache_aligned_data<std::atomic<task_channel_state>>
                task_channel_state_{task_channel_state::accepting};

            // core number this scheduler data instance refers to
            std::uint16_t num_thread_ = static_cast<std::uint16_t>(-1);

            // generator used to select a victim for this core, only ever
            // used by the core itself
            std::mt19937 gen_;

            // adaptive stealing (see send_steal_request), 16 bit wide as
            // num_recent_tasks_executed_ is incremented for every thread this
            // core runs: widening both to 32 bit made the work-requesting
            // schedulers measurably slower on 40 cores. num_recent_steals_
            // doesn't wrap around, as it is reset once it reaches the
            // interval (hpx.scheduler_policy.steal_adaptive_interval, at most
            // 65535) and grows by at most one between two checks (one steal
            // request at a time). num_recent_tasks_executed_ wraps around only
            // after 65536 threads in one interval, when the ratio is far
            // above any threshold of the steal-half rule; the decision taken
            // with the wrapped count is made again after the next interval.
            std::uint16_t num_recent_steals_ = 0;
            std::uint16_t num_recent_tasks_executed_ = 0;
            std::uint8_t consecutive_high_priority_tasks_ = 0;
            bool stealhalf_ = true;

#if defined(HPX_HAVE_WORKREQUESTING_LAST_VICTIM)
            // core number the last stolen tasks originated from
            std::uint16_t last_victim_ = static_cast<std::uint16_t>(-1);
#endif
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
            // collect some statistics
            std::uint32_t steal_requests_sent_ = 0;
            std::uint32_t steal_requests_received_ = 0;
            std::uint32_t steal_requests_discarded_ = 0;
#endif
        };

    public:
        explicit local_workrequesting_scheduler(init_parameter_type const& init,
            bool deferred_initialization = true)
          : scheduler_base(init.num_queues_, init.description_,
                init.thread_queue_init_,
                policies::scheduler_mode::fast_idle_mode)
          , data_(init.num_queues_)
          , low_priority_queue_(thread_queue_init_)
          , curr_queue_(0)
          , affinity_data_(init.affinity_data_)
          , num_numa_domains_(get_num_numa_domains())
          , worker_domains_(init.num_queues_)
          , numa_domain_workers_(num_numa_domains_)
          , numa_domain_high_priority_workers_(num_numa_domains_)
          , numa_domain_queue_counters_(num_numa_domains_)
          , numa_domain_high_priority_queue_counters_(num_numa_domains_)
          , numa_sensitive_(init.numa_sensitive_)
          , num_queues_(init.num_queues_)
          , num_high_priority_queues_(init.num_high_priority_queues_)
          , rules_(init.num_queues_)
        {
            HPX_ASSERT(init.num_queues_ != 0);
            HPX_ASSERT(num_high_priority_queues_ != 0);
            HPX_ASSERT(num_high_priority_queues_ <= num_queues_);

            set_steal_staged_threshold(
                thread_queue_init_.idle_loop_count_steal_staged_);

            if (!deferred_initialization)
            {
                for (std::size_t i = 0; i != init.num_queues_; ++i)
                {
                    data_[i].data_.init(i, init.num_queues_,
                        this->thread_queue_init_,
                        i < num_high_priority_queues_);
                }
            }
        }

        local_workrequesting_scheduler(
            local_workrequesting_scheduler const&) = delete;
        local_workrequesting_scheduler(
            local_workrequesting_scheduler&&) = delete;
        local_workrequesting_scheduler& operator=(
            local_workrequesting_scheduler const&) = delete;
        local_workrequesting_scheduler& operator=(
            local_workrequesting_scheduler&&) = delete;

        ~local_workrequesting_scheduler() override = default;

        static constexpr std::string_view get_scheduler_name() noexcept
        {
            return "local_workrequesting_scheduler";
        }

        // the idle callback of the workers, with rules 6 to 8 as Rules has
        // them (see scheduler_base::idle_callback_with_rules, which is
        // instantiated for their base class only)
        bool idle_callback(std::size_t const num_thread)
        {
            using idle_rules = typename Rules::idle_rules;
            static_assert(std::is_base_of_v<idle_rules, Rules>,
                "Rules::idle_rules must be a base class of Rules");
            return this->idle_callback_with_rules(
                num_thread, static_cast<idle_rules const&>(rules_));
        }

        // The scheduling loop got work for the worker after rounds empty
        // rounds: in fast idle mode, an idle period that ended in the rounds
        // before a backoff step, counted for a tuner by the step, as the
        // local priority queue scheduler does (see
        // local_priority_queue_scheduler::on_found_work). Without a tuner
        // (fixed rules) this is empty.
        void on_found_work([[maybe_unused]] std::size_t const num_thread,
            [[maybe_unused]] std::int64_t const rounds) const noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            if constexpr (Rules::counts)
            {
                if (rounds != 0 &&
                    this->has_scheduler_mode(
                        policies::scheduler_mode::fast_idle_mode, num_thread) &&
                    !this->fast_idle_mode_entered(num_thread))
                {
                    rules_.on_rounds_found_work(
                        num_thread, this->idle_backoff_count(num_thread));
                }
            }
#endif
        }

#ifdef HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES
        std::uint64_t get_creation_time(bool reset) override
        {
            std::uint64_t time = 0;

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto const& d = data_[i].data_;
                if (i < num_high_priority_queues_)
                {
                    time += d.high_priority_queue_->get_creation_time(reset);
                }
                time += d.queue_->get_creation_time(reset);
                time += d.bound_queue_->get_creation_time(reset);
            }

            return time + low_priority_queue_.get_creation_time(reset);
        }

        std::uint64_t get_cleanup_time(bool reset) override
        {
            std::uint64_t time = 0;

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto const& d = data_[i].data_;
                if (i < num_high_priority_queues_)
                {
                    time += d.high_priority_queue_->get_cleanup_time(reset);
                }
                time += d.queue_->get_cleanup_time(reset);
                time += d.bound_queue_->get_cleanup_time(reset);
            }

            return time + low_priority_queue_.get_cleanup_time(reset);
        }
#endif

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
        std::int64_t get_num_pending_misses(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count += d.high_priority_queue_->get_num_pending_misses(
                            reset);
                    }
                    count += d.queue_->get_num_pending_misses(reset);
                    count += d.bound_queue_->get_num_pending_misses(reset);
                }

                return count +
                    low_priority_queue_.get_num_pending_misses(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count += d.high_priority_queue_->get_num_pending_misses(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_pending_misses(reset);
            }
            count += d.queue_->get_num_pending_misses(reset);
            return count + d.bound_queue_->get_num_pending_misses(reset);
        }

        std::int64_t get_num_pending_accesses(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_num_pending_accesses(
                                reset);
                    }
                    count += d.queue_->get_num_pending_accesses(reset);
                    count += d.bound_queue_->get_num_pending_accesses(reset);
                }

                return count +
                    low_priority_queue_.get_num_pending_accesses(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count +=
                    d.high_priority_queue_->get_num_pending_accesses(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_pending_accesses(reset);
            }
            count += d.queue_->get_num_pending_accesses(reset);
            return count + d.bound_queue_->get_num_pending_accesses(reset);
        }

        std::int64_t get_num_stolen_from_pending(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_num_stolen_from_pending(
                                reset);
                    }
                    count += d.queue_->get_num_stolen_from_pending(reset);
                    count += d.bound_queue_->get_num_stolen_from_pending(reset);
                }

                return count +
                    low_priority_queue_.get_num_stolen_from_pending(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count +=
                    d.high_priority_queue_->get_num_stolen_from_pending(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_stolen_from_pending(reset);
            }
            count += d.queue_->get_num_stolen_from_pending(reset);
            return count + d.bound_queue_->get_num_stolen_from_pending(reset);
        }

        std::int64_t get_num_stolen_to_pending(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_num_stolen_to_pending(
                                reset);
                    }
                    count += d.queue_->get_num_stolen_to_pending(reset);
                    count += d.bound_queue_->get_num_stolen_to_pending(reset);
                }

                return count +
                    low_priority_queue_.get_num_stolen_to_pending(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count +=
                    d.high_priority_queue_->get_num_stolen_to_pending(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_stolen_to_pending(reset);
            }
            count += d.queue_->get_num_stolen_to_pending(reset);
            return count + d.bound_queue_->get_num_stolen_to_pending(reset);
        }

        std::int64_t get_num_stolen_from_staged(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_num_stolen_from_staged(
                                reset);
                    }
                    count += d.queue_->get_num_stolen_from_staged(reset);
                    count += d.bound_queue_->get_num_stolen_from_staged(reset);
                }

                return count +
                    low_priority_queue_.get_num_stolen_from_staged(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count +=
                    d.high_priority_queue_->get_num_stolen_from_staged(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_stolen_from_staged(reset);
            }
            count += d.queue_->get_num_stolen_from_staged(reset);
            return count + d.bound_queue_->get_num_stolen_from_staged(reset);
        }

        std::int64_t get_num_stolen_to_staged(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t count = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_num_stolen_to_staged(
                                reset);
                    }
                    count += d.queue_->get_num_stolen_to_staged(reset);
                    count += d.bound_queue_->get_num_stolen_to_staged(reset);
                }

                return count +
                    low_priority_queue_.get_num_stolen_to_staged(reset);
            }

            auto const& d = data_[num_thread].data_;
            if (num_thread < num_high_priority_queues_)
            {
                count +=
                    d.high_priority_queue_->get_num_stolen_to_staged(reset);
            }
            if (num_thread == num_queues_ - 1)
            {
                count += low_priority_queue_.get_num_stolen_to_staged(reset);
            }
            count += d.queue_->get_num_stolen_to_staged(reset);
            return count + d.bound_queue_->get_num_stolen_to_staged(reset);
        }
#endif

        ///////////////////////////////////////////////////////////////////////
        void abort_all_suspended_threads() override
        {
            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                data_[i].data_.queue_->abort_all_suspended_threads();
                data_[i].data_.bound_queue_->abort_all_suspended_threads();
            }
        }

        ///////////////////////////////////////////////////////////////////////
        bool cleanup_terminated(bool delete_all) override
        {
            bool empty = true;
            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto& d = data_[i].data_;
                if (i < num_high_priority_queues_)
                {
                    empty = d.high_priority_queue_->cleanup_terminated(
                                delete_all) &&
                        empty;
                }
                empty = d.queue_->cleanup_terminated(delete_all) && empty;
                empty = d.bound_queue_->cleanup_terminated(delete_all) && empty;
            }
            return low_priority_queue_.cleanup_terminated(delete_all) && empty;
        }

        bool cleanup_terminated(
            std::size_t num_thread, bool delete_all) override
        {
            auto& d = data_[num_thread].data_;
            bool empty = d.queue_->cleanup_terminated(delete_all);
            empty = d.bound_queue_->cleanup_terminated(delete_all) && empty;
            if (!delete_all)
                return empty;

            if (num_thread < num_high_priority_queues_)
            {
                empty =
                    d.high_priority_queue_->cleanup_terminated(delete_all) &&
                    empty;
            }

            if (num_thread == num_queues_ - 1)
            {
                return low_priority_queue_.cleanup_terminated(delete_all) &&
                    empty;
            }
            return empty;
        }

        ///////////////////////////////////////////////////////////////////////
        // create a new thread and schedule it if the initial state is equal to
        // pending
        void create_thread(thread_init_data& data, thread_id_ref_type* id,
            error_code& ec) override
        {
            // what the caller asked for, the hint is changed below
            [[maybe_unused]] threads::task_size const size =
                data.schedulehint.task_size();
            [[maybe_unused]] thread_priority const priority = data.priority;
            [[maybe_unused]] bool const placed_by_caller =
                data.schedulehint.mode() == thread_schedule_hint_mode::thread;

            std::size_t num_thread =
                select_worker(data.schedulehint, data.priority);

            if (static_cast<std::size_t>(-1) == num_thread)
            {
                num_thread = curr_queue_++ % num_queues_;
            }
            else if (num_thread >= num_queues_)
            {
                num_thread %= num_queues_;
            }

            num_thread = select_active_pu(num_thread);

            data.schedulehint.schedule_hint(
                static_cast<std::int16_t>(num_thread));

            // now create the thread
            switch (data.priority)
            {
            case thread_priority::high_recursive:
            case thread_priority::high:
            case thread_priority::boost:
            {
                if (data.priority == thread_priority::boost)
                {
                    data.priority = thread_priority::normal;
                }

                if (num_thread >= num_high_priority_queues_)
                {
                    num_thread %= num_high_priority_queues_;
                }

                // we never stage high priority threads, so there is no need to
                // call wait_or_add_new for those.
                data_[num_thread].data_.high_priority_queue_->create_thread(
                    data, id, ec);
                break;
            }

            case thread_priority::low:
                low_priority_queue_.create_thread(data, id, ec);
                break;

            case thread_priority::initially_bound:
            case thread_priority::bound:
                HPX_ASSERT(num_thread < num_queues_);
                data_[num_thread].data_.bound_queue_->create_thread(
                    data, id, ec);
                break;

            case thread_priority::default_:
            case thread_priority::normal:
                HPX_ASSERT(num_thread < num_queues_);
                data_[num_thread].data_.queue_->create_thread(data, id, ec);
                break;

            case thread_priority::unknown:
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "local_workrequesting_scheduler::create_thread",
                    "unknown thread priority value (thread_priority::unknown)");
            }
            }

            if constexpr (Rules::counts || Rules::tunes_wake)
            {
                // a creation that failed (reported in ec if the caller passed
                // one) left no thread to count or wake up for
                if (&ec != &throws && ec)
                {
                    return;
                }

                std::size_t const caller = calling_worker();

                if constexpr (Rules::counts)
                {
                    rules_.on_created(caller, size);
                }

                if (!this->wakes_up_for(size))
                {
                    // create_thread and create_work call do_some_work for it
                    // right after this returns (see wakes_up_for)
                    if constexpr (Rules::counts)
                    {
                        rules_.on_wake_by_creator(caller);
                    }
                }
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
                else if constexpr (Rules::tunes_wake)
                {
                    wake_up_for_small(
                        num_thread, caller, priority, size, placed_by_caller);
                }
#endif
            }
        }

        // the number of the calling worker if it belongs to this scheduler's
        // pool, -1 otherwise (used to wake up workers and, with a tuner, to
        // count new threads)
        std::size_t calling_worker() const noexcept
        {
            auto const nums = threads::detail::get_thread_nums_tss();
            return nums.thread_pool_num ==
                    this->get_parent_pool()->get_pool_index() ?
                nums.local_thread_num :
                static_cast<std::size_t>(-1);
        }

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        // Wake up a worker for a new thread queued for worker num_thread, as
        // the rules decide (see
        // scheduling_policy::wake_for_small). An idle worker that spins doesn't
        // take the thread as it would from a queue: it has to get it as the
        // answer to its steal request, which may wait at a worker that sleeps.
        // So spinning workers are not taken into account.
        void wake_up_for_small(std::size_t const num_thread,
            std::size_t const caller, thread_priority const priority,
            threads::task_size const size, bool const placed_by_caller)
        {
            wake_action const action =
                rules_.wake_for_small(thread_queue_init_, num_thread, caller,
                    priority, size, placed_by_caller, [] { return false; });
            if constexpr (Rules::counts)
            {
                rules_.on_wake_decision(caller, action);
            }

            switch (action)
            {
            case wake_action::none:
                break;

            case wake_action::target_if_sleeping:
                if (this->wake_if_sleeping(num_thread))
                {
                    if constexpr (Rules::counts)
                    {
                        rules_.on_woke_target_sleeper(caller,
                            this->has_spinning_worker(), this->has_sentinel());
                    }
                }
                break;

            case wake_action::one:
                if (this->wake_one((num_thread + 1) % num_queues_))
                {
                    if constexpr (Rules::counts)
                    {
                        rules_.on_woke_sleeper(caller);
                    }
                }
                break;

            case wake_action::all:
                // as for threads of other sizes
                this->do_some_work(num_thread);
                break;

            case wake_action::target_or_one:
                // the target may be busy for a while, so a sleeping worker
                // may request the thread if the target is awake
                if (!this->wake_if_sleeping(num_thread))
                {
                    if (this->wake_one((num_thread + 1) % num_queues_))
                    {
                        if constexpr (Rules::counts)
                        {
                            rules_.on_woke_sleeper(caller);
                        }
                    }
                }
                else if constexpr (Rules::counts)
                {
                    // the target slept: reported as for target_if_sleeping
                    rules_.on_woke_target_sleeper(caller,
                        this->has_spinning_worker(), this->has_sentinel());
                }
                break;
            }
        }
#endif

        // Send a steal request to the given worker (or return it to its
        // thief). A request sent to a sleeping worker would wait there, and
        // its thief can't send another one, so that worker is woken up, but
        // only if there is work: otherwise the requests of the last awake
        // workers, which get all of them back and send them again, would keep
        // the others from sleeping. sender is the calling worker, which
        // counts the wake ups.
        void post_steal_request([[maybe_unused]] std::size_t const sender,
            std::size_t const victim, steal_request&& req)
        {
            data_[victim].data_.requests_->set(HPX_MOVE(req));
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            if constexpr (Rules::tunes_wake)
            {
                if (this->is_sleeping(victim) &&
                    get_queue_length(static_cast<std::size_t>(-1)) != 0 &&
                    this->wake_if_sleeping(victim))
                {
                    if constexpr (Rules::counts)
                    {
                        rules_.on_request_woke_sleeper(sender);
                    }
                }
            }
#endif
        }

        // The size of a thread, kept by thread_data from the hint it was
        // created with.
        static threads::task_size size_of(
            thread_id_ref_type const& thrd) noexcept
        {
            return get_thread_id_data(thrd)->get_task_size();
        }

        // a thread is handed to a worker to run
        void count_run([[maybe_unused]] std::size_t const num_thread,
            [[maybe_unused]] thread_id_ref_type const& thrd) const noexcept
        {
            if constexpr (Rules::counts)
            {
                rules_.on_run(num_thread, size_of(thrd));
            }
        }

        // Retrieve the next viable steal request from our channel
        bool try_receiving_steal_request(
            scheduler_data& d, steal_request& req) noexcept
        {
            bool ret = d.requests_->get(&req);

            HPX_ASSERT(!ret || req.state_ != steal_request::state::failed);

            return ret;
        }

        // Pass steal request on to another worker. Returns true if we have
        // handled our own steal request.
        bool decline_or_forward_steal_request(
            scheduler_data& d, steal_request& req) noexcept
        {
            HPX_ASSERT(req.attempt_ < num_queues_);

            if (req.num_thread_ == d.num_thread_)
            {
                // Steal request was either returned by another worker or
                // picked up by us.

                // Same-domain victims are tried first. Once that phase is
                // exhausted, restart the request with the allowed remote
                // victims, if any.
                if (req.state_ == steal_request::state::idle && !req.remote_ &&
                    d.queue_->get_pending_queue_length(
                        std::memory_order_relaxed) == 0 &&
                    d.has_remote_victims_)
                {
                    req.remote_ = true;
                    req.victims_ = d.remote_victims_;
                    req.attempt_ = static_cast<std::uint16_t>(
                        count(d.remote_victims_) - 1);

                    std::size_t victim = next_victim(d, req);
                    if constexpr (Rules::counts)
                    {
                        rules_.on_request_forwarded(d.num_thread_);
                    }
                    post_steal_request(d.num_thread_, victim, HPX_MOVE(req));
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
                    ++d.steal_requests_sent_;
#endif
                    return true;
                }

                // 26813: Use 'bitwise and' to check if a flag is set.
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26813)
#endif
                if (req.state_ == steal_request::state::idle ||
                    d.queue_->get_pending_queue_length(
                        std::memory_order_relaxed) != 0)
                {
#if defined(HPX_MSVC)
#pragma warning(pop)
#endif

#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
                    ++d.steal_requests_discarded_;
#endif
                    if constexpr (Rules::counts)
                    {
                        if (d.queue_->get_pending_queue_length(
                                std::memory_order_relaxed) != 0)
                        {
                            rules_.on_request_withdrawn(d.num_thread_);
                        }
                        else
                        {
                            rules_.on_request_failed(d.num_thread_);
                        }
                    }

                    // we have work now, drop this steal request
                    --d.requested_;

                    // there should have been exactly one outstanding steal
                    // request
                    HPX_ASSERT(d.requested_ == 0);
                }
                else
                {
                    // Continue circulating the steal request if it makes sense
                    req.state_ = steal_request::state::idle;
                    req.remote_ = !d.has_local_victims_;
                    req.victims_ = req.remote_ ? d.remote_victims_ : d.victims_;
                    req.attempt_ =
                        static_cast<std::uint16_t>(count(req.victims_) - 1);

                    std::size_t victim = next_victim(d, req);
                    if constexpr (Rules::counts)
                    {
                        rules_.on_request_forwarded(d.num_thread_);
                    }
                    post_steal_request(d.num_thread_, victim, HPX_MOVE(req));
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
                    ++d.steal_requests_sent_;
#endif
                }

                return true;
            }

            // send this steal request on to the next (random) core
            ++req.attempt_;
            set(req.victims_, d.num_thread_);    // don't ask a core twice

            HPX_ASSERT(req.attempt_ == count(req.victims_) - 1);

            std::size_t victim = next_victim(d, req);
            if constexpr (Rules::counts)
            {
                rules_.on_request_forwarded(d.num_thread_);
            }
            post_steal_request(d.num_thread_, victim, HPX_MOVE(req));
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
            ++d.steal_requests_sent_;
#endif
            return false;
        }

        // decline_or_forward_all_steal_requests is called when a worker
        // is idle, or when stealing is disabled, to relay steal requests.
        void decline_or_forward_all_steal_requests(scheduler_data& d) noexcept
        {
            steal_request req;
            while (try_receiving_steal_request(d, req))
            {
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
                ++d.steal_requests_received_;
#endif
                if (decline_or_forward_steal_request(d, req))
                {
                    break;
                }
            }
        }

        // Handle a steal request by sending tasks in return or passing it on to
        // another worker. Returns true if the request was satisfied.
        bool handle_steal_request(
            scheduler_data& d, steal_request& req) noexcept
        {
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
            ++d.steal_requests_received_;
#endif
            if (req.num_thread_ == d.num_thread_)
            {
                // got back our own steal request.
                HPX_ASSERT(req.state_ != steal_request::state::failed);

                // Defer the decision to decline_steal_request
                decline_or_forward_steal_request(d, req);
                return false;
            }

            auto const max_num_to_steal = [this, &req](
                                              thread_queue_type* queue) {
                std::int64_t const pending_count =
                    queue->get_pending_queue_length(std::memory_order_relaxed);
                return detail::get_workrequesting_pending_steal_count(
                    pending_count,
                    thread_queue_init_.min_tasks_to_steal_pending_,
                    req.stealhalf_);
            };

            thread_queue_type* high_priority_queue = req.steal_high_priority_ &&
                    d.num_thread_ < num_high_priority_queues_ ?
                d.high_priority_queue_ :
                nullptr;
            std::size_t const max_high_priority =
                high_priority_queue != nullptr ?
                max_num_to_steal(high_priority_queue) :
                0;
            std::size_t max_normal = max_num_to_steal(d.queue_);

            // Convert eligible staged tasks into this worker's own pending
            // queue. Sending them through the normal pending-task path keeps
            // queue maintenance on the queue's owner.
            if (max_high_priority == 0 && max_normal == 0 &&
                req.min_tasks_to_steal_staged_ >= 0)
            {
                std::int64_t const staged_count =
                    d.queue_->get_staged_queue_length(
                        std::memory_order_relaxed);
                if (detail::has_enough_workrequesting_staged_tasks(staged_count,
                        req.min_tasks_to_steal_staged_,
                        thread_queue_init_.min_tasks_to_steal_staged_))
                {
                    std::size_t converted = 0;
                    d.queue_->wait_or_add_new(true, converted);
                    if (converted != 0)
                    {
                        max_normal = max_num_to_steal(d.queue_);
                    }
                }
            }

            // The requesting core may be stopping or suspended, in which case
            // it would not pick up any tasks we send. Claim its task channel
            // for sending, which fails if it does not accept tasks anymore
            // (see stop_accepting_tasks for the other side of this handshake).
            using channel_state = scheduler_data::task_channel_state;
            auto& thief_state =
                data_[req.num_thread_].data_.task_channel_state_.data_;
            bool channel_claimed = false;
            if (max_high_priority != 0 || max_normal != 0)
            {
                auto expected = channel_state::accepting;
                channel_claimed = thief_state.compare_exchange_strong(expected,
                    channel_state::sending, std::memory_order_acquire,
                    std::memory_order_relaxed);
            }

            if (channel_claimed)
            {
                task_data thrds(d.num_thread_);
                thrds.tasks_.reserve(
                    (std::max) (max_high_priority, max_normal));

                auto const take_tasks = [&thrds](thread_queue_type* queue,
                                            std::size_t count) {
                    std::size_t const old_size = thrds.tasks_.size();
                    queue->get_next_threads(
                        std::back_inserter(thrds.tasks_), count, false, true);

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
                    for (std::size_t i = old_size; i != thrds.tasks_.size();
                        ++i)
                    {
                        queue->increment_num_stolen_from_pending();
                    }
#else
                    HPX_UNUSED(old_size);
#endif
                };

                if (max_high_priority != 0)
                {
                    take_tasks(high_priority_queue, max_high_priority);
                    thrds.from_high_priority_queue_ = !thrds.tasks_.empty();
                }
                if (thrds.tasks_.empty() && max_normal != 0)
                {
                    take_tasks(d.queue_, max_normal);
                }

                // we are ready to send at least one task
                if (!thrds.tasks_.empty())
                {
                    // A thread waiting for one of these tasks would otherwise
                    // run it directly (run_as_child) before the requesting
                    // core gets to it. Tasks that are already running (or ran)
                    // directly are not pending and will be dropped by the
                    // requesting core.
                    for (auto const& task : thrds.tasks_)
                    {
                        get_thread_id_data(task)->stop_running_as_child();
                    }

                    hpx::tracing::work_stolen_range(
                        req.num_thread_, d.num_thread_, thrds.tasks_);

                    if constexpr (Rules::counts)
                    {
                        rules_.on_request_answered(d.num_thread_,
                            static_cast<std::uint32_t>(thrds.tasks_.size()));
                    }

                    // send these tasks to the core that has sent the steal
                    // request
                    req.channel_->set(HPX_MOVE(thrds));

                    // publish the tasks to a thief that may be about to stop
                    thief_state.store(
                        channel_state::accepting, std::memory_order_release);

                    // wake the thread up so that it can pick up the stolen
                    // tasks
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
                    if constexpr (Rules::tunes_wake)
                    {
                        this->wake_if_sleeping(req.num_thread_);
                    }
                    else
#endif
                    {
                        do_some_work(req.num_thread_);
                    }

                    return true;
                }
            }

            if (channel_claimed)
            {
                thief_state.store(
                    channel_state::accepting, std::memory_order_release);
            }

            // There's nothing we can do with this steal request except pass
            // it on to a different worker
            decline_or_forward_steal_request(d, req);
            return false;
        }

        // Called by a core that is being stopped or suspended: make sure no
        // victim sends tasks to it anymore and wait for a send that may be in
        // flight. Together with the check in handle_steal_request this
        // guarantees that, once this returns, all tasks sent to this core are
        // in its task channel.
        static void stop_accepting_tasks(scheduler_data& d) noexcept
        {
            using channel_state = scheduler_data::task_channel_state;

            // this is called repeatedly while the core is stopping
            if (d.task_channel_state_.data_.load(std::memory_order_relaxed) ==
                channel_state::closed)
            {
                return;
            }

            // The victim holds the channel while it dequeues and sends tasks;
            // if it gets preempted, don't keep spinning for a whole timeslice.
            constexpr int max_spins = 64;
            int spins = 0;

            auto expected = channel_state::accepting;
            while (!d.task_channel_state_.data_.compare_exchange_weak(expected,
                channel_state::closed, std::memory_order_acquire,
                std::memory_order_relaxed))
            {
                if (expected == channel_state::closed)
                {
                    return;    // already closed earlier
                }

                // a victim is sending tasks right now, wait for it to finish
                expected = channel_state::accepting;
                if (spins < max_spins)
                {
                    ++spins;
                    HPX_SMT_PAUSE;
                }
                else
                {
                    std::this_thread::yield();
                }
            }
        }

        // A thread running on this core that runs other tasks directly
        // (run_as_child) keeps the core from getting back to its scheduling
        // loop, so it calls this before each of those tasks to answer the
        // steal requests of the other cores (see #7789).
        void handle_steal_requests(std::size_t num_thread) noexcept override
        {
            HPX_ASSERT(num_thread < num_queues_);

            // requests_ has a single consumer, the scheduling loop of this
            // core. Taking requests here is only fine because we run on the
            // same core while that loop is waiting for us to return.
            HPX_ASSERT(
                num_thread == hpx::threads::detail::get_local_thread_num_tss());

            auto& d = data_[num_thread].data_;
            if (d.requests_->is_empty())
            {
                return;
            }

            if (has_scheduler_mode(
                    policies::scheduler_mode::enable_stealing, num_thread))
            {
                steal_request req;
                while (try_receiving_steal_request(d, req))
                {
                    if (!handle_steal_request(d, req))
                        break;
                }
            }
            else
            {
                decline_or_forward_all_steal_requests(d);
            }
        }

        // Return the next thread to be executed, return false if none is
        // available
        bool get_next_thread(std::size_t num_thread, bool running,
            thread_id_ref_type& thrd, bool allow_stealing)
        {
            HPX_ASSERT(num_thread < num_queues_);

            auto const get_thread = [](thread_queue_type* this_queue,
                                        thread_id_ref_type& thrd) {
                bool result = false;
                if (this_queue->get_pending_queue_length(
                        std::memory_order_relaxed) != 0)
                {
                    result = this_queue->get_next_thread(thrd);
#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
                    this_queue->increment_num_pending_accesses();
                    if (!result)
                        this_queue->increment_num_pending_misses();
#endif
                }
                return result;
            };

            auto& d = data_[num_thread].data_;

            // After 16 high-priority threads, try bound and normal work first.
            // This also prevents starvation under a steady high-priority load.
            // Bound work cannot be stolen by another worker.
            constexpr std::uint8_t max_consecutive_high_priority_tasks = 16;
            auto const get_other_thread = [&] {
                return get_thread(d.bound_queue_, thrd) ||
                    get_thread(d.queue_, thrd);
            };

            bool found = true;
            if (d.consecutive_high_priority_tasks_ >=
                    max_consecutive_high_priority_tasks &&
                get_other_thread())
            {
                d.consecutive_high_priority_tasks_ = 0;
            }
            else if (num_thread < num_high_priority_queues_ &&
                get_thread(d.high_priority_queue_, thrd))
            {
                if (d.consecutive_high_priority_tasks_ <
                    max_consecutive_high_priority_tasks)
                {
                    ++d.consecutive_high_priority_tasks_;
                }
            }
            else if (get_other_thread())
            {
                d.consecutive_high_priority_tasks_ = 0;
            }
            else
            {
                found = false;
            }

            if (found)
            {
                // We found a task to run, however before running it we handle
                // steal requests (assuming that there is more work left that
                // could be used to satisfy steal requests).
                if (!d.requests_->is_empty())
                {
                    if (allow_stealing)
                    {
                        steal_request req;
                        while (try_receiving_steal_request(d, req))
                        {
                            if (!handle_steal_request(d, req))
                                break;
                        }
                    }
                    else
                    {
                        decline_or_forward_all_steal_requests(d);
                    }
                }

                ++d.num_recent_tasks_executed_;
                count_run(num_thread, thrd);
                return true;
            }

            // Give up if we have work to convert.
            if (d.queue_->get_staged_queue_length(std::memory_order_relaxed) !=
                    0 ||
                !running)
            {
                return false;
            }

            if (num_thread == num_queues_ - 1 &&
                get_thread(&low_priority_queue_, thrd))
            {
                ++d.num_recent_tasks_executed_;
                count_run(num_thread, thrd);
                return true;
            }

            return false;
        }

        // Schedule the passed thread
        void schedule_thread(thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_) override
        {
            schedule_thread_impl(
                HPX_MOVE(thrd), schedulehint, allow_fallback, priority);
        }

        // A thread made pending again (set_thread_state) goes through the
        // rules for new threads if its size is one they handle (rules 1, 1a
        // and 1b of scheduling_policy, see scheduler_base::wakes_up_for), with
        // the worker it was queued for as the target; otherwise workers are
        // woken up through do_some_work. Only the tuned variant
        // (local-workrequesting-tuned-fifo) does this.
        void schedule_thread_and_wake(thread_id_ref_type thrd,
            threads::thread_schedule_hint const schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_) override
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            if constexpr (Rules::tunes_wake)
            {
                threads::task_size const size =
                    get_thread_id_data(thrd)->get_task_size();
                if (this->wakes_up_for(size))
                {
                    // the caller chose the worker (as opposed to round-robin
                    // placement), as in create_thread
                    bool const placed_by_caller = schedulehint.mode() ==
                        thread_schedule_hint_mode::thread;
                    std::size_t const caller = calling_worker();
                    std::size_t const target = schedule_thread_impl(
                        HPX_MOVE(thrd), schedulehint, allow_fallback, priority);
                    wake_up_for_small(
                        target, caller, priority, size, placed_by_caller);
                    return;
                }
            }
#endif
            scheduler_base::schedule_thread_and_wake(
                HPX_MOVE(thrd), schedulehint, allow_fallback, priority);
        }

    private:
        // queue the thread, return the worker it was queued for
        std::size_t schedule_thread_impl(thread_id_ref_type thrd,
            threads::thread_schedule_hint const schedulehint,
            bool allow_fallback, thread_priority const priority)
        {
            std::size_t num_thread = select_worker(schedulehint, priority);
            if (schedulehint.mode() != thread_schedule_hint_mode::thread &&
                schedulehint.mode() != thread_schedule_hint_mode::numa)
            {
                allow_fallback = false;
            }

            if (static_cast<std::size_t>(-1) == num_thread)
            {
                num_thread = curr_queue_++ % num_queues_;
            }
            else if (num_thread >= num_queues_)
            {
                num_thread %= num_queues_;
            }

            num_thread = select_active_pu(num_thread, allow_fallback);

            HPX_ASSERT(get_thread_id_data(thrd)->get_scheduler_base() == this);
            HPX_ASSERT(num_thread < num_queues_);

            switch (priority)
            {
            case thread_priority::high_recursive:
            case thread_priority::high:
            case thread_priority::boost:
            {
                std::size_t num = num_thread;
                if (num >= num_high_priority_queues_)
                {
                    num %= num_high_priority_queues_;
                }

                data_[num].data_.high_priority_queue_->schedule_thread(
                    HPX_MOVE(thrd), true);
                break;
            }

            case thread_priority::low:
                low_priority_queue_.schedule_thread(HPX_MOVE(thrd));
                break;

            case thread_priority::default_:
            case thread_priority::normal:
                data_[num_thread].data_.queue_->schedule_thread(HPX_MOVE(thrd));
                break;

            case thread_priority::initially_bound:
            case thread_priority::bound:
                data_[num_thread].data_.bound_queue_->schedule_thread(
                    HPX_MOVE(thrd));
                break;

            case thread_priority::unknown:
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "local_workrequesting_scheduler::schedule_thread",
                    "unknown thread priority value (thread_priority::unknown)");
            }
            }
            return num_thread;
        }

    public:
        void schedule_thread_last(thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_) override
        {
            std::size_t num_thread = select_worker(schedulehint, priority);
            if (schedulehint.mode() != thread_schedule_hint_mode::thread &&
                schedulehint.mode() != thread_schedule_hint_mode::numa)
            {
                allow_fallback = false;
            }

            if (static_cast<std::size_t>(-1) == num_thread)
            {
                num_thread = curr_queue_++ % num_queues_;
            }
            else if (num_thread >= num_queues_)
            {
                num_thread %= num_queues_;
            }

            num_thread = select_active_pu(num_thread, allow_fallback);

            HPX_ASSERT(get_thread_id_data(thrd)->get_scheduler_base() == this);
            HPX_ASSERT(num_thread < num_queues_);

            switch (priority)
            {
            case thread_priority::high_recursive:
            case thread_priority::high:
            case thread_priority::boost:
            {
                std::size_t num = num_thread;
                if (num >= num_high_priority_queues_)
                {
                    num %= num_high_priority_queues_;
                }

                data_[num].data_.high_priority_queue_->schedule_thread(
                    HPX_MOVE(thrd), true);
                break;
            }

            case thread_priority::low:
                low_priority_queue_.schedule_thread(HPX_MOVE(thrd), true);
                break;

            case thread_priority::default_:
            case thread_priority::normal:
                data_[num_thread].data_.queue_->schedule_thread(
                    HPX_MOVE(thrd), true);
                break;

            case thread_priority::initially_bound:
            case thread_priority::bound:
                data_[num_thread].data_.bound_queue_->schedule_thread(
                    HPX_MOVE(thrd), true);
                break;

            case thread_priority::unknown:
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "local_workrequesting_scheduler::schedule_thread_last",
                    "unknown thread priority value (thread_priority::unknown)");
            }
            }
        }

        /// Destroy the passed thread as it has been terminated
        void destroy_thread(threads::thread_data* thrd) override
        {
            HPX_ASSERT(thrd->get_scheduler_base() == this);
            thrd->get_queue<thread_queue_type>().destroy_thread(thrd);
        }

        ///////////////////////////////////////////////////////////////////////
        // This returns the current length of the queues (work items and new
        // items)
        std::int64_t get_queue_length(std::size_t num_thread) const override
        {
            // Return queue length of one specific queue.
            std::int64_t count = 0;
            if (static_cast<std::size_t>(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < num_queues_);
                auto const& d = data_[num_thread].data_;

                if (num_thread < num_high_priority_queues_)
                {
                    count += d.high_priority_queue_->get_queue_length();
                }
                if (num_thread == num_queues_ - 1)
                {
                    count += low_priority_queue_.get_queue_length();
                }
                count += d.queue_->get_queue_length();
                return count + d.bound_queue_->get_queue_length();
            }

            // Cumulative queue lengths of all queues.
            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto const& d = data_[i].data_;
                if (i < num_high_priority_queues_)
                {
                    count += d.high_priority_queue_->get_queue_length();
                }
                count += d.queue_->get_queue_length();
                count += d.bound_queue_->get_queue_length();
            }
            return count + low_priority_queue_.get_queue_length();
        }

        // Is there work the given worker could take: in its own queues (the
        // last worker also runs the low priority threads), in its channels,
        // or, if it may steal, in the queues of the workers it sends its steal
        // requests to. Tasks sent to this worker are in none of the queues
        // anymore, and the sender of a steal request can't send another one
        // until this worker has answered or forwarded it.
        //
        // Must be called by the worker itself only, as the channels have a
        // single consumer.
        bool has_work_for(
            std::size_t const num_thread, bool const may_steal) const override
        {
            HPX_ASSERT(num_thread < num_queues_);

            if (get_queue_length(num_thread) != 0)
                return true;

            auto const& d = data_[num_thread].data_;
            if (!d.tasks_->is_empty() || !d.requests_->is_empty())
                return true;

            if (!may_steal || (!d.has_local_victims_ && !d.has_remote_victims_))
                return false;

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                // a set bit means "do not steal from this worker"
                if (((d.has_local_victims_ && !test(d.victims_, i)) ||
                        (d.has_remote_victims_ &&
                            !test(d.remote_victims_, i))) &&
                    has_stealable_work(d, i))
                {
                    return true;
                }
            }
            return false;
        }

        ///////////////////////////////////////////////////////////////////////
        // Queries the current thread count of the queues.
        std::int64_t get_thread_count(
            thread_schedule_state state = thread_schedule_state::unknown,
            thread_priority priority = thread_priority::default_,
            std::size_t num_thread = static_cast<std::size_t>(-1),
            bool /* reset */ = false) const override
        {
            // Return thread count of one specific queue.
            std::int64_t count = 0;
            if (static_cast<std::size_t>(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < num_queues_);

                auto const& d = data_[num_thread].data_;
                switch (priority)
                {
                case thread_priority::default_:
                {
                    if (num_thread < num_high_priority_queues_)
                    {
                        count = d.high_priority_queue_->get_thread_count(state);
                    }
                    if (num_thread == num_queues_ - 1)
                    {
                        count += low_priority_queue_.get_thread_count(state);
                    }
                    count += d.queue_->get_thread_count(state);
                    return count + d.bound_queue_->get_thread_count(state);
                }

                case thread_priority::low:
                {
                    if (num_queues_ - 1 == num_thread)
                        return low_priority_queue_.get_thread_count(state);
                    break;
                }

                case thread_priority::normal:
                    return d.queue_->get_thread_count(state);

                case thread_priority::initially_bound:
                case thread_priority::bound:
                    return d.bound_queue_->get_thread_count(state);

                case thread_priority::boost:
                case thread_priority::high:
                case thread_priority::high_recursive:
                {
                    if (num_thread < num_high_priority_queues_)
                    {
                        return d.high_priority_queue_->get_thread_count(state);
                    }
                    break;
                }

                case thread_priority::unknown:
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "local_workrequesting_scheduler::get_thread_count",
                        "unknown thread priority value "
                        "(thread_priority::unknown)");
                }
                }
                return 0;
            }

            // Return the cumulative count for all queues.
            switch (priority)
            {
            case thread_priority::default_:
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    auto const& d = data_[i].data_;
                    if (i < num_high_priority_queues_)
                    {
                        count +=
                            d.high_priority_queue_->get_thread_count(state);
                    }
                    count += d.queue_->get_thread_count(state);
                    count += d.bound_queue_->get_thread_count(state);
                }
                count += low_priority_queue_.get_thread_count(state);
                break;
            }

            case thread_priority::low:
                return low_priority_queue_.get_thread_count(state);

            case thread_priority::normal:
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    count += data_[i].data_.queue_->get_thread_count(state);
                }
                break;
            }

            case thread_priority::initially_bound:
            case thread_priority::bound:
            {
                for (std::size_t i = 0; i != num_queues_; ++i)
                {
                    count +=
                        data_[i].data_.bound_queue_->get_thread_count(state);
                }
                break;
            }

            case thread_priority::boost:
            case thread_priority::high:
            case thread_priority::high_recursive:
            {
                for (std::size_t i = 0; i != num_high_priority_queues_; ++i)
                {
                    count +=
                        data_[i].data_.high_priority_queue_->get_thread_count(
                            state);
                }
                break;
            }

            case thread_priority::unknown:
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "local_workrequesting_scheduler::get_thread_count",
                    "unknown thread priority value "
                    "(thread_priority::unknown)");
            }
            }
            return count;
        }

        // Queries whether a given core is idle
        bool is_core_idle(std::size_t num_thread) const override
        {
            auto& data = data_[num_thread].data_;
            if (num_thread < num_queues_)
            {
                if (data.bound_queue_->get_queue_length() != 0)
                    return false;
                if (data.queue_->get_queue_length() != 0)
                    return false;
            }

            if (num_thread < num_high_priority_queues_ &&
                data.high_priority_queue_->get_queue_length() != 0)
            {
                return false;
            }
            return true;
        }

        ///////////////////////////////////////////////////////////////////////
        // Enumerate matching threads from all queues
        bool enumerate_threads(hpx::function<bool(thread_id_type)> const& f,
            thread_schedule_state state =
                thread_schedule_state::unknown) const override
        {
            bool result = true;
            for (std::size_t i = 0; i != num_high_priority_queues_; ++i)
            {
                result = result &&
                    data_[i].data_.high_priority_queue_->enumerate_threads(
                        f, state);
            }

            result = result && low_priority_queue_.enumerate_threads(f, state);

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                result = result &&
                    data_[i].data_.queue_->enumerate_threads(f, state);
                result = result &&
                    data_[i].data_.bound_queue_->enumerate_threads(f, state);
            }
            return result;
        }

#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
        ///////////////////////////////////////////////////////////////////////
        // Queries the current average thread wait time of the queues.
        std::int64_t get_average_thread_wait_time(
            std::size_t num_thread = std::size_t(-1)) const override
        {
            // Return average thread wait time of one specific queue.
            std::uint64_t wait_time = 0;
            std::uint64_t count = 0;
            if (std::size_t(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < num_queues_);

                auto const& d = data_[num_thread].data_;
                if (num_thread < num_high_priority_queues_)
                {
                    wait_time =
                        d.high_priority_queue_->get_average_thread_wait_time();
                    ++count;
                }

                if (num_thread == num_queues_ - 1)
                {
                    wait_time +=
                        low_priority_queue_.get_average_thread_wait_time();
                    ++count;
                }

                wait_time += d.queue_->get_average_thread_wait_time();
                wait_time += d.bound_queue_->get_average_thread_wait_time();
                return wait_time / (count + 1);
            }

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto const& d = data_[num_thread].data_;
                if (num_thread < num_high_priority_queues_)
                {
                    wait_time +=
                        d.high_priority_queue_->get_average_thread_wait_time();
                }
                wait_time += d.queue_->get_average_thread_wait_time();
                wait_time += d.bound_queue_->get_average_thread_wait_time();
                ++count;
            }

            return (wait_time +
                       low_priority_queue_.get_average_thread_wait_time()) /
                (count + 1);
        }

        ///////////////////////////////////////////////////////////////////////
        // Queries the current average task wait time of the queues.
        std::int64_t get_average_task_wait_time(
            std::size_t num_thread = std::size_t(-1)) const override
        {
            // Return average task wait time of one specific queue.
            // Return average thread wait time of one specific queue.
            std::uint64_t wait_time = 0;
            std::uint64_t count = 0;
            if (std::size_t(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < num_queues_);

                auto const& d = data_[num_thread].data_;
                if (num_thread < num_high_priority_queues_)
                {
                    wait_time =
                        d.high_priority_queue_->get_average_task_wait_time();
                    ++count;
                }

                if (num_thread == num_queues_ - 1)
                {
                    wait_time +=
                        low_priority_queue_.get_average_task_wait_time();
                    ++count;
                }

                wait_time += d.queue_->get_average_task_wait_time();
                wait_time += d.bound_queue_->get_average_task_wait_time();
                return wait_time / (count + 1);
            }

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                auto const& d = data_[num_thread].data_;
                if (num_thread < num_high_priority_queues_)
                {
                    wait_time +=
                        d.high_priority_queue_->get_average_task_wait_time();
                }
                wait_time += d.queue_->get_average_task_wait_time();
                wait_time += d.bound_queue_->get_average_task_wait_time();
                ++count;
            }

            return (wait_time +
                       low_priority_queue_.get_average_task_wait_time()) /
                (count + 1);
        }
#endif

        // Would the given victim answer a steal request of worker d with tasks
        // (see handle_steal_request)? Only the stealing minima that always
        // apply are considered. Bound and low priority threads are never sent
        // to other workers.
        bool has_stealable_work(
            scheduler_data const& d, std::size_t const victim) const noexcept
        {
            auto const can_steal = [&](std::int64_t const pending_count) {
                return detail::get_workrequesting_pending_steal_count(
                           pending_count,
                           thread_queue_init_.min_tasks_to_steal_pending_,
                           d.stealhalf_) != 0;
            };

            auto const& v = data_[victim].data_;
            if (d.num_thread_ < num_high_priority_queues_ &&
                victim < num_high_priority_queues_ &&
                can_steal(v.high_priority_queue_->get_pending_queue_length(
                    std::memory_order_relaxed)))
            {
                return true;
            }

            std::int64_t const pending_count =
                v.queue_->get_pending_queue_length(std::memory_order_relaxed);
            if (can_steal(pending_count))
            {
                return true;
            }

            // the victim converts its staged tasks if it has nothing to send
            std::int64_t const staged_count =
                v.queue_->get_staged_queue_length(std::memory_order_relaxed);
            return detail::has_enough_workrequesting_staged_tasks(staged_count,
                       0, thread_queue_init_.min_tasks_to_steal_staged_) &&
                can_steal(pending_count + staged_count);
        }

        // return a random victim for the current stealing operation, drawn
        // from the generator owned by the core performing the selection
        std::size_t random_victim(
            std::size_t num_thread, steal_request const& req) noexcept
        {
            std::mt19937& gen = data_[num_thread].data_.gen_;
            std::size_t result;

            {
                // generate at most 3 random numbers before resorting to more
                // expensive algorithm
                std::uniform_int_distribution<std::int16_t> uniform(
                    0, static_cast<std::int16_t>(num_queues_ - 1));

                int attempts = 0;
                do
                {
                    result = uniform(gen);
                    if (result != req.num_thread_ &&
                        !test(req.victims_, result))
                    {
                        HPX_ASSERT(result < num_queues_);
                        return result;
                    }
                } while (++attempts < 3);
            }

            // to avoid infinite trials we randomly select one of the possible
            // victims
            std::uniform_int_distribution<std::int16_t> uniform(0,
                static_cast<std::int16_t>(
                    num_queues_ - count(req.victims_) - 1));

            // generate one more random number
            std::size_t selected_victim = uniform(gen);
            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                if (!test(req.victims_, i))
                {
                    if (selected_victim == 0)
                    {
                        result = i;
                        break;
                    }
                    --selected_victim;
                }
            }

            HPX_ASSERT(result < num_queues_ && result != req.num_thread_ &&
                !test(req.victims_, result));

            return result;
        }

        // return the number of the next victim core
        std::size_t next_victim(
            scheduler_data& d, steal_request const& req) noexcept
        {
            std::size_t victim;

            // return thief if max steal attempts has been reached or no more
            // cores are available for stealing
            if (req.attempt_ == num_queues_ - 1)
            {
                // Return steal request to thief
                victim = req.num_thread_;
            }
            else
            {
                HPX_ASSERT(
                    req.num_thread_ == d.num_thread_ || req.attempt_ != 0);

#if defined(HPX_HAVE_WORKREQUESTING_LAST_VICTIM)
                if (d.last_victim_ != std::uint16_t(-1) &&
                    !test(req.victims_, d.last_victim_))
                {
                    victim = d.last_victim_;
                }
                else
#endif
                {
                    victim = random_victim(d.num_thread_, req);
                }
            }

            // couldn't find victim, return steal request to thief
            if (victim == static_cast<std::size_t>(-1))
            {
                victim = req.num_thread_;
                HPX_ASSERT(victim != d.num_thread_);
            }

            HPX_ASSERT(victim < num_queues_);
            HPX_ASSERT(req.attempt_ < num_queues_);

            return victim;
        }

        // Every worker can have at most MAXSTEAL pending steal requests. A
        // steal request with idle == false indicates that the requesting worker
        // is still busy working on some tasks. A steal request with idle ==
        // true indicates that the requesting worker is in fact idle and has
        // nothing to work on.
        void send_steal_request(scheduler_data& d,
            std::int64_t min_tasks_to_steal_staged, bool idle = true) noexcept
        {
            if (d.requested_ == 0 &&
                (d.has_local_victims_ || d.has_remote_victims_))
            {
                // Estimate work-stealing efficiency during the last interval;
                // switch strategies if the value is below a threshold (the
                // steal-half rule, see next_steal_half)
                // The fixed rules keep the code from before the rule could be
                // tuned, so that wait_or_add_new compiles to the same code.
                if constexpr (std::is_same_v<Rules, fixed_workrequesting_rules>)
                {
                    constexpr auto sh = Rules::steal_half_for(0);
                    if (d.num_recent_steals_ >= sh.interval)
                    {
                        double const ratio =
                            static_cast<double>(d.num_recent_tasks_executed_) /
                            sh.interval;

                        d.num_recent_steals_ = 0;
                        d.num_recent_tasks_executed_ = 0;

                        if (ratio >= 2.)
                        {
                            d.stealhalf_ = true;
                        }
                        else
                        {
                            if (d.stealhalf_)
                            {
                                d.stealhalf_ = false;
                            }
                            else if (ratio <= 1.)
                            {
                                d.stealhalf_ = true;
                            }
                        }
                    }
                }
                else if (auto const sh = rules_.steal_half_for(d.num_thread_);
                    sh.interval >= 1 && d.num_recent_steals_ >= sh.interval)
                {
                    // the ratio of the sample as counted: a tuner may have
                    // reduced the interval below the steals counted so far
                    d.stealhalf_ = next_steal_half(d.stealhalf_,
                        d.num_recent_tasks_executed_, d.num_recent_steals_, sh);

                    d.num_recent_steals_ = 0;
                    d.num_recent_tasks_executed_ = 0;
                }

                bool const remote = !d.has_local_victims_;
                mask_cref_type victims =
                    remote ? d.remote_victims_ : d.victims_;
                steal_request req(d.num_thread_, d.tasks_, victims, idle,
                    d.stealhalf_, d.num_thread_ < num_high_priority_queues_,
                    remote, min_tasks_to_steal_staged);
                std::size_t victim = next_victim(d, req);

                ++d.requested_;
                if constexpr (Rules::counts)
                {
                    rules_.on_request_sent(d.num_thread_);
                }
                post_steal_request(d.num_thread_, victim, HPX_MOVE(req));
#if defined(HPX_HAVE_WORKREQUESTING_STEAL_STATISTICS)
                ++d.steal_requests_sent_;
#endif
            }
        }

        // True while a bound thread created on this worker has not
        // terminated. It runs only here, so the worker must not leave its
        // scheduling loop: a thread being woken is marked pending before it
        // is queued, and in between neither the suspended threads nor the
        // queue length show it (see scheduling_loop).
        bool has_live_bound_threads(std::size_t num_thread) const
        {
            HPX_ASSERT(num_thread < num_queues_);
            return data_[num_thread].data_.bound_queue_->get_thread_count() !=
                0;
        }

        // Called by the scheduling loop of the last worker to leave during
        // shutdown while it takes over the work left (see scheduling_loop). A
        // worker that has left its scheduling loop doesn't answer steal
        // requests anymore, and nobody but its owner runs a worker's bound
        // threads: move the work left on its queues to the queues of this
        // worker. This returns true if any work was moved.
        bool take_over_work(std::size_t num_thread)
        {
            HPX_ASSERT(num_thread < num_queues_);

            auto& d = data_[num_thread].data_;
            std::size_t added = 0;

            // pending threads, without applying the stealing minimum
            auto const move_pending = [&added](thread_queue_type* from,
                                          thread_queue_type* to) {
                while (true)
                {
                    thread_id_ref_type thrd;
                    if (!from->get_next_thread(thrd, false, true))
                        return;
                    to->schedule_thread(HPX_MOVE(thrd), true);
                    ++added;
                }
            };

            for (std::size_t i = 0; i != num_queues_; ++i)
            {
                if (i == d.num_thread_ ||
                    this->get_state(i).load(std::memory_order_relaxed) !=
                        hpx::state::stopped)
                {
                    continue;
                }

                auto& victim = data_[i].data_;

                if (i < num_high_priority_queues_)
                {
                    move_pending(victim.high_priority_queue_,
                        d.num_thread_ < num_high_priority_queues_ ?
                            d.high_priority_queue_ :
                            d.queue_);
                }
                move_pending(victim.queue_, d.queue_);

                // staged threads (running == false skips the minimum)
                d.queue_->wait_or_add_new(false, added, victim.queue_, true);

                // bound threads stay bound, to this worker now
                d.bound_queue_->wait_or_add_new(
                    false, added, victim.bound_queue_, true);
                move_pending(victim.bound_queue_, d.bound_queue_);

                // only the last worker runs the low priority threads
                if (i == num_queues_ - 1)
                {
                    low_priority_queue_.wait_or_add_new(false, added);
                    move_pending(&low_priority_queue_, d.queue_);
                }
            }
            return added != 0;
        }

        // Try receiving tasks that are sent by another core as a response to
        // one of our steal requests. This returns true if new tasks were
        // received.
        bool try_receiving_tasks(scheduler_data& d, std::size_t& added,
            thread_id_ref_type* next_thrd)
        {
            task_data thrds{};
            if (d.tasks_->get(&thrds))
            {
                // keep track of number of outstanding steal requests, there
                // should have been at most one
                --d.requested_;
                HPX_ASSERT(d.requested_ == 0);

                if constexpr (Rules::counts)
                {
                    rules_.on_tasks_received(d.num_thread_,
                        static_cast<std::uint32_t>(thrds.tasks_.size()));
                    for (auto const& thrd : thrds.tasks_)
                    {
                        rules_.on_stolen(d.num_thread_, size_of(thrd));
                    }
                }

                // if at least one thrd was received
                if (!thrds.tasks_.empty())
                {
                    thread_queue_type* const task_queue =
                        thrds.from_high_priority_queue_ ?
                        d.high_priority_queue_ :
                        d.queue_;
                    HPX_ASSERT(task_queue != nullptr);

                    // Schedule all but the first received task in reverse order
                    // to maintain the sequence of tasks as pulled from the
                    // victims queue.
                    for (std::size_t i = thrds.tasks_.size() - 1; i != 0; --i)
                    {
                        HPX_ASSERT(thrds.tasks_[i]);
                        task_queue->schedule_thread(
                            HPX_MOVE(thrds.tasks_[i]), true);

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
                        task_queue->increment_num_stolen_to_pending();
#endif
                        ++added;
                    }

                    // the last of the received tasks will be either directly
                    // executed or normally scheduled
                    if (next_thrd != nullptr)
                    {
                        // directly return the last thread as it should be run
                        // immediately
                        ++d.num_recent_tasks_executed_;
                        *next_thrd = HPX_MOVE(thrds.tasks_.front());
                        count_run(d.num_thread_, *next_thrd);
                    }
                    else
                    {
                        task_queue->schedule_thread(
                            HPX_MOVE(thrds.tasks_.front()), true);

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
                        task_queue->increment_num_stolen_to_pending();
#endif
                        ++added;
                    }
                }

                if (!thrds.tasks_.empty())
                {
#if defined(HPX_HAVE_WORKREQUESTING_LAST_VICTIM)
                    // store the originating core for the next stealing
                    // operation
                    d.last_victim_ = thrds.num_thread_;
                    HPX_ASSERT(d.last_victim_ != d.num_thread_);
#endif
                    ++d.num_recent_steals_;
                    return true;
                }
            }
            return false;
        }

        // This is a function which gets called periodically by the thread
        // manager to allow for maintenance tasks to be executed in the
        // scheduler. Returns true if the OS thread calling this function has to
        // be terminated (i.e. no more work has to be done).
        bool wait_or_add_new(std::size_t num_thread, bool running,
            [[maybe_unused]] std::int64_t& idle_loop_count, bool allow_stealing,
            std::size_t& added, thread_id_ref_type* next_thrd = nullptr)
        {
            HPX_ASSERT(num_thread < num_queues_);

            added = 0;

            auto& d = data_[num_thread].data_;

            // We don't need to call wait_or_add_new for high priority or bound
            // threads as these threads are never created 'staged'.

            bool handled_request = false;
            if (running && allow_stealing && !d.requests_->is_empty())
            {
                steal_request req;
                while (try_receiving_steal_request(d, req))
                {
                    if (!handle_steal_request(d, req))
                        break;
                    handled_request = true;
                }
            }

            if (handled_request)
            {
                // Servicing a request is scheduler activity. Prevent fast idle
                // mode from advancing the idle counter as if no work happened.
                added = static_cast<std::size_t>(-1);
                return false;
            }

            bool result =
                d.queue_->wait_or_add_new(running, added, allow_stealing);

            // check if work was available
            if (0 != added)
            {
                return result;
            }

            if (num_thread == num_queues_ - 1)
            {
                result = low_priority_queue_.wait_or_add_new(running, added) &&
                    result;
            }

            // check if we have been disabled
            if (!running)
            {
                // This core is being stopped or suspended: make sure no victim
                // sends it tasks anymore, pick up whatever has been sent so
                // far, and keep other cores' steal requests moving.
                stop_accepting_tasks(d);
                if (!d.tasks_->is_empty() &&
                    try_receiving_tasks(d, added, next_thrd))
                {
                    return false;
                }

                decline_or_forward_all_steal_requests(d);
                return true;
            }

            // accept tasks from victims again (e.g. after being resumed), only
            // this core itself moves its channel out of the closed state
            using channel_state = scheduler_data::task_channel_state;
            if (d.task_channel_state_.data_.load(std::memory_order_relaxed) ==
                channel_state::closed)
            {
                d.task_channel_state_.data_.store(
                    channel_state::accepting, std::memory_order_release);
            }

            // check if no stealing is possible
            if (num_queues_ == 1)
            {
                return false;
            }

            // attempt to steal more work
            if (allow_stealing)
            {
                std::int64_t const min_tasks_to_steal_staged =
                    detail::get_workrequesting_staged_steal_minimum(
                        this->idle_loop_progress(num_thread, idle_loop_count),
                        get_max_idle_loop_count(), get_steal_staged_threshold(),
                        thread_queue_init_.min_tasks_to_steal_staged_early_);

                send_steal_request(d, min_tasks_to_steal_staged);
                HPX_ASSERT(d.requested_ != 0 ||
                    (!d.has_local_victims_ && !d.has_remote_victims_));
            }

            if (!d.tasks_->is_empty() &&
                try_receiving_tasks(d, added, next_thrd))
            {
                return false;
            }

            // if we did not receive any new task, decline or forward all
            // pending steal requests, if there are any
            if (HPX_UNLIKELY(!d.requests_->is_empty()))
            {
                decline_or_forward_all_steal_requests(d);
            }

#ifdef HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION
            // no new work is available, are we deadlocked?
            if (HPX_UNLIKELY(get_minimal_deadlock_detection_enabled() &&
                    LHPX_ENABLED(error)))
            {
                bool suspended_only = true;

                for (std::size_t i = 0; suspended_only && i != num_queues_; ++i)
                {
                    suspended_only =
                        data_[i].data_.queue_->dump_suspended_threads(
                            i, idle_loop_count, running);
                }

                if (HPX_UNLIKELY(suspended_only))
                {
                    if (running)
                    {
                        LTM_(error)    //-V128
                            << "queue(" << num_thread << "): "
                            << "no new work available, are we "
                               "deadlocked?";
                    }
                    else
                    {
                        LHPX_CONSOLE_(
                            hpx::util::logging::level::error)    //-V128
                            << "  [TM] "                         //-V128
                            << "queue(" << num_thread << "): "
                            << "no new work available, are we "
                               "deadlocked?\n";
                    }
                }
            }
#endif
            return result;
        }

        ///////////////////////////////////////////////////////////////////////
        void on_start_thread(std::size_t num_thread) override
        {
            hpx::threads::detail::set_local_thread_num_tss(num_thread);
            hpx::threads::detail::set_thread_pool_num_tss(
                parent_pool_->get_pool_id().index());

            auto& d = data_[num_thread].data_;
            d.init(num_thread, num_queues_, this->thread_queue_init_,
                num_thread < num_high_priority_queues_);

            d.queue_->on_start_thread(num_thread);
            d.bound_queue_->on_start_thread(num_thread);
            if (num_thread < num_high_priority_queues_)
            {
                d.high_priority_queue_->on_start_thread(num_thread);
            }

            if (num_thread == num_queues_ - 1)
            {
                low_priority_queue_.on_start_thread(num_thread);
            }

            auto const& topo = create_topology();
            std::call_once(worker_domains_once_, [this, &topo] {
                for (std::size_t worker = 0; worker != num_queues_; ++worker)
                {
                    std::size_t const global_worker =
                        local_to_global_thread_index(worker);
                    std::size_t const domain = topo.get_numa_node_number(
                        affinity_data_.get_pu_num(global_worker));
                    HPX_ASSERT(domain < num_numa_domains_);
                    worker_domains_[worker] = domain;
                    numa_domain_workers_[domain].push_back(worker);
                    if (worker < num_high_priority_queues_)
                    {
                        numa_domain_high_priority_workers_[domain].push_back(
                            worker);
                    }
                }
            });

            std::vector<std::size_t> remote_domains;
            if (has_scheduler_mode(
                    policies::scheduler_mode::enable_stealing_numa, num_thread))
            {
                std::size_t const global_thread =
                    local_to_global_thread_index(num_thread);
                std::size_t const num_pu =
                    affinity_data_.get_pu_num(global_thread);
                mask_cref_type numa_mask =
                    topo.get_numa_node_affinity_mask(num_pu);
                mask_cref_type pu_mask = topo.get_thread_affinity_mask(num_pu);
                std::size_t const first = find_first(numa_mask);
                bool const is_boundary_worker =
                    first == static_cast<std::size_t>(-1) ||
                    test(pu_mask, first);

                remote_domains = detail::get_numa_stealing_domains(
                    numa_sensitive_, worker_domains_[num_thread],
                    num_numa_domains_, is_boundary_worker,
                    [&topo](std::size_t from, std::size_t to) {
                        return topo.get_numa_distance(from, to);
                    });
            }

            // A set bit means "do not steal from this worker". Requests use
            // the local mask first and switch to the remote mask only after
            // all same-domain workers have been tried.
            auto masks = detail::make_workrequesting_victim_masks(
                num_thread, worker_domains_, remote_domains);
            d.victims_ = HPX_MOVE(masks.local_);
            d.remote_victims_ = HPX_MOVE(masks.remote_);
            d.has_local_victims_ = masks.has_local_victims_;
            d.has_remote_victims_ = masks.has_remote_victims_;
        }

        void on_stop_thread(std::size_t num_thread) override
        {
            if (num_thread < data_.size())
            {
                auto& d = data_[num_thread].data_;

                d.queue_->on_stop_thread(num_thread);
                d.bound_queue_->on_stop_thread(num_thread);
                if (num_thread < num_high_priority_queues_)
                {
                    d.high_priority_queue_->on_stop_thread(num_thread);
                }
            }

            if (num_thread == num_queues_ - 1)
            {
                low_priority_queue_.on_stop_thread(num_thread);
            }
        }

        void on_error(
            std::size_t num_thread, std::exception_ptr const& e) override
        {
            if (num_thread < data_.size())
            {
                auto& d = data_[num_thread].data_;

                d.queue_->on_error(num_thread, e);
                d.bound_queue_->on_error(num_thread, e);

                if (num_thread < num_high_priority_queues_)
                {
                    d.high_priority_queue_->on_error(num_thread, e);
                }
            }

            if (num_thread == num_queues_ - 1)
            {
                low_priority_queue_.on_error(num_thread, e);
            }
        }

        void reset_thread_distribution() noexcept override
        {
            curr_queue_.store(0, std::memory_order_release);
        }

        scheduler_mode adjust_scheduler_mode(
            scheduler_mode mode) noexcept override
        {
            // We should not disable stealing for this scheduler, as this could
            // lead to deadlocks. Fast idle mode lets idle workers send steal
            // requests immediately.
            return mode | policies::scheduler_mode::fast_idle_mode |
                policies::scheduler_mode::enable_stealing;
        }

    protected:
        static std::size_t get_num_numa_domains()
        {
            std::size_t const num_domains =
                create_topology().get_number_of_numa_nodes();
            return num_domains == 0 ? 1 : num_domains;
        }

        std::size_t select_worker(
            threads::thread_schedule_hint const& schedulehint,
            thread_priority priority)
        {
            if (schedulehint.mode() == thread_schedule_hint_mode::thread)
            {
                return static_cast<std::size_t>(schedulehint.hint);
            }

            if (schedulehint.mode() == thread_schedule_hint_mode::numa)
            {
                HPX_ASSERT(schedulehint.hint >= 0);
                std::size_t const requested_domain =
                    static_cast<std::size_t>(schedulehint.hint) %
                    num_numa_domains_;
                bool const high_priority =
                    priority == thread_priority::high_recursive ||
                    priority == thread_priority::high ||
                    priority == thread_priority::boost;

                auto const& domain_workers = high_priority ?
                    numa_domain_high_priority_workers_[requested_domain] :
                    numa_domain_workers_[requested_domain];
                auto& counter = high_priority ?
                    numa_domain_high_priority_queue_counters_[requested_domain]
                        .data_ :
                    numa_domain_queue_counters_[requested_domain].data_;
                std::size_t const start =
                    counter.fetch_add(1, std::memory_order_relaxed);
                return detail::select_numa_worker(
                    domain_workers, start, [this](std::size_t worker) noexcept {
                        return !has_scheduler_mode(
                                   scheduler_mode::enable_elasticity, worker) ||
                            get_state(worker).load(std::memory_order_relaxed) <=
                            hpx::state::suspended;
                    });
            }

            return static_cast<std::size_t>(-1);
        }

        std::vector<util::aligned_line_data<scheduler_data>> data_;
        thread_queue_type low_priority_queue_;

        // Round-robin counter for threads created without a placement hint.
        // It is written by every spawning thread; keep it on its own cache
        // line, away from the read-mostly members below.
        util::cache_aligned_data_derived<std::atomic<std::size_t>> curr_queue_;

        detail::affinity_data const& affinity_data_;
        std::size_t const num_numa_domains_;
        std::once_flag worker_domains_once_;
        std::vector<std::size_t> worker_domains_;
        std::vector<std::vector<std::size_t>> numa_domain_workers_;
        std::vector<std::vector<std::size_t>>
            numa_domain_high_priority_workers_;
        std::vector<util::aligned_line_data<std::atomic<std::size_t>>>
            numa_domain_queue_counters_;
        std::vector<util::aligned_line_data<std::atomic<std::size_t>>>
            numa_domain_high_priority_queue_counters_;
        numa_sensitive_mode const numa_sensitive_;
        std::size_t const num_queues_;
        std::size_t const num_high_priority_queues_;

        // The rules for idle backoff and worker wakeups (see idle_callback).
        // fixed_workrequesting_rules is empty and takes no space.
        HPX_NO_UNIQUE_ADDRESS Rules rules_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
