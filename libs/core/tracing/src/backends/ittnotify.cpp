//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_ITTNOTIFY) && HPX_HAVE_ITTNOTIFY != 0

#include <hpx/config/thread_name.hpp>
#include <hpx/modules/itt_notify.hpp>
#include <hpx/tracing/tracing.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace hpx::tracing {

    ////////////////////////////////////////////////////////////////////////////
    namespace {

        struct itt_globals
        {
            util::itt::domain domain;
            util::itt::string_handle fiber;
            util::itt::string_handle fiber_suspend;
            util::itt::string_handle background;
            util::itt::string_handle os_thread_sleep;
            util::itt::string_handle task_stack_full;
            util::itt::string_handle saved_frames_full;
            util::itt::string_handle work_stolen;
            util::itt::string_handle thief;
            util::itt::string_handle victim;
            util::itt::string_handle task;
#if defined(HPX_HAVE_PARCEL_PROFILING)
            util::itt::string_handle parcel_send;
            util::itt::string_handle parcel_recv;
            util::itt::string_handle parcel_scheduled;
            util::itt::string_handle parcel_created;
            util::itt::string_handle parcel_action_done;
            util::itt::string_handle parent_thread;
            util::itt::string_handle action;
            util::itt::string_handle parcel_id_msb;
            util::itt::string_handle parcel_id_lsb;
            util::itt::string_handle size;
            util::itt::string_handle target_locality;
            util::itt::string_handle source_locality;
            util::itt::string_handle source_thread;
#endif

            itt_globals() noexcept
              : domain("hpx")
              , fiber("fiber")
              , fiber_suspend("fiber_suspend")
              , background("hpx::background")
              , os_thread_sleep("os_thread_sleep")
              , task_stack_full("task_stack_full")
              , saved_frames_full("saved_frames_full")
              , work_stolen("work_stolen")
              , thief("thief")
              , victim("victim")
              , task("task")
#if defined(HPX_HAVE_PARCEL_PROFILING)
              , parcel_send("parcel_send")
              , parcel_recv("parcel_recv")
              , parcel_scheduled("parcel_scheduled")
              , parcel_created("parcel_created")
              , parcel_action_done("parcel_action_done")
              , parent_thread("parent_thread")
              , action("action")
              , parcel_id_msb("parcel_id_msb")
              , parcel_id_lsb("parcel_id_lsb")
              , size("size")
              , target_locality("target_locality")
              , source_locality("source_locality")
              , source_thread("source_thread")
#endif
            {
            }
        };

        itt_globals const& get_itt_globals() noexcept
        {
            // While the tool is inactive, hand back a throwaway empty set so
            // the active one is never built with null handles. The active set
            // is constructed once, lazily, on the first call after
            // use_ittnotify_api is flipped on, so its handles are real.
            if (!use_ittnotify_api)
            {
                static itt_globals const empty;
                return empty;
            }
            static itt_globals const active;
            return active;
        }
    }    // namespace

    void tracing_init(char const*, int, char**, std::uint32_t, std::uint32_t,
        std::string_view) noexcept
    {
        [[maybe_unused]] auto const& _ = get_itt_globals();
    }

    ////////////////////////////////////////////////////////////////////////////
    // itt_counters map for caching counter metadata
    // Note: This map is not protected against concurrent modifications.
    // It is assumed that counters are created during startup and only
    // read/sampled concurrently during execution.
    static std::map<std::string, util::itt::counter> itt_counters_;

    ////////////////////////////////////////////////////////////////////////////
    // loop_context

    loop_context::loop_context() noexcept
      : domain(get_itt_globals().domain)
      , task_id("task_id")
      , task_phase("task_phase")
    {
    }

    loop_context::~loop_context() = default;

    ////////////////////////////////////////////////////////////////////////////
    // region

    util::itt::task region::make_task(
        loop_context& ctx, region_init_data const& data)
    {
        if (data.is_address_type)
        {
            return util::itt::task(
                ctx.domain, util::itt::string_handle("address"), data.address);
        }
        if (data.handle)
        {
            return util::itt::task(ctx.domain, data.handle);
        }
        return util::itt::task(ctx.domain, util::itt::string_handle(data.name));
    }

    region::region(loop_context& ctx, region_init_data const& data, std::size_t)
      : cctx(ctx.stack_ctx, !data.is_stackless)
      , task(make_task(ctx, data))
    {
        task.add_metadata(ctx.task_id, data.thread_ptr);
        task.add_metadata(ctx.task_phase, data.thread_phase);
    }

    region::~region() = default;

    ////////////////////////////////////////////////////////////////////////////
    // counters

    void create_counter(
        std::string const& full_name, std::string const& short_name) noexcept
    {
        if (use_ittnotify_api)
        {
            // check if the counter name already exists
            if (itt_counters_.find(full_name) == itt_counters_.end())
            {
                itt_counters_.insert(std::make_pair(full_name,
                    util::itt::counter(short_name.c_str(),
                        hpx::detail::thread_name().c_str(),
                        __itt_metadata_double)));
            }
        }
    }

    void sample_counter(
        std::string const& full_name, std::string const&, double value) noexcept
    {
        if (use_ittnotify_api)
        {
            auto it = itt_counters_.find(full_name);
            if (it != itt_counters_.end())
            {
                (*it).second.set_value(value);
            }
        }
    }

    ////////////////////////////////////////////////////////////////////////////
    // regions

    void fiber_region::start(
        fiber_region_init_data const& data, std::size_t) noexcept
    {
        task_.emplace(get_itt_globals().domain,
            data.name != nullptr ? util::itt::string_handle(data.name) :
                                   get_itt_globals().fiber);
    }

    void fiber_suspend_region::start(char const* desc) noexcept
    {
        task_.emplace(get_itt_globals().domain,
            desc != nullptr ? util::itt::string_handle(desc) :
                              get_itt_globals().fiber_suspend);
    }

    void background_work_region::start(std::size_t) noexcept
    {
        task_.emplace(get_itt_globals().domain, get_itt_globals().background);
    }

    ////////////////////////////////////////////////////////////////////////////
    // markers

    mark_event::mark_event(char const* name) noexcept
    {
        util::itt::emit_marker(get_itt_globals().domain,
            util::itt::string_handle(name != nullptr ? name : "mark"));
    }

    void frame_mark(char const* name) noexcept
    {
        util::itt::emit_marker(get_itt_globals().domain,
            util::itt::string_handle(name != nullptr ? name : "frame"));
    }

    void os_thread_sleep(std::size_t) noexcept
    {
        util::itt::emit_marker(
            get_itt_globals().domain, get_itt_globals().os_thread_sleep);
    }

    ////////////////////////////////////////////////////////////////////////////
    // task lifecycle
#if defined(HPX_HAVE_TRACING_LIFECYCLE_EVENTS)
    namespace {

        // A task's overlapped id is recomputed from its thread_data address at
        // every site rather than stored. __itt_id_make is deterministic and
        // the collector correlates begin/end/create/destroy by id value, so
        // the same address always names the same live task.
        ___itt_id task_id_value(void const* task_id) noexcept
        {
            return ::itt_id_value(task_id, 0);
        }

        // Emits a marker the first time one of the fixed limits below is hit,
        // so a trace that lost frames says so instead of looking complete.
        void report_once(std::atomic<bool>& reported,
            util::itt::string_handle const& name) noexcept
        {
            if (!reported.exchange(true, std::memory_order_relaxed))
                util::itt::emit_marker(get_itt_globals().domain, name);
        }

        // Creating a string handle can take a lock and walk a list in the ITT
        // static part, so each worker remembers the handles of the names it
        // has seen. The stored text is compared as well, in case a name
        // pointer is reused for a different string.
        // Not inlined, and with a fence: a task that was suspended can
        // continue on another worker, and has to use that one's (see #6540)
        HPX_NOINLINE ___itt_string_handle* name_handle(
            char const* name) noexcept
        {
            HPX_COMPILER_FENCE;
            struct entry
            {
                char const* name;
                ___itt_string_handle* handle;
            };
            constexpr std::size_t cache_size = 64;
            thread_local entry cache[cache_size] = {};

            entry& e = cache[(reinterpret_cast<std::uintptr_t>(name) >> 3) %
                cache_size];
            if (e.name != name || e.handle == nullptr ||
                e.handle->strA == nullptr ||
                std::strcmp(e.handle->strA, name) != 0)
            {
                e.name = name;
                e.handle = ::itt_string_handle_create(name);
            }
            return e.handle;
        }

        struct frame
        {
            void const* task;
            char const* name;
        };

        // Inline continuations nest a child inside a running parent on the
        // same worker, so each worker keeps the stack of tasks open on it.
        // Storage is fixed so a hook never allocates; frames past the capacity
        // still count towards the depth but get no segment of their own.
        constexpr std::size_t max_frames = 32;

        struct open_frames
        {
            frame frames[max_frames] = {};
            std::size_t stored = 0;
            std::size_t depth = 0;
        };

        // Not inlined, and with a fence: a task that was suspended can
        // continue on another worker, and has to use that one's (see #6540)
        HPX_NOINLINE open_frames& worker_frames() noexcept
        {
            HPX_COMPILER_FENCE;
            thread_local open_frames worker;
            return worker;
        }

        // A park takes the whole fiber, inline frames included, and it may
        // resume on another worker. The frames above the outer task wait here,
        // keyed by that task, until it begins again. Fixed size for the same
        // reason as above; when full, those frames are not reopened.
        constexpr std::size_t max_saved = 64;

        struct saved_frames
        {
            std::atomic<void const*> owner{nullptr};
            frame frames[max_frames - 1] = {};
            std::size_t stored = 0;
            std::size_t extra_depth = 0;
        };

        saved_frames saved[max_saved];
        std::atomic<std::size_t> saved_count{0};
        char const claimed = 0;

        std::atomic<bool> stack_full_reported{false};
        std::atomic<bool> table_full_reported{false};

        void push_frame(void const* task, char const* name) noexcept
        {
            open_frames& worker = worker_frames();
            if (worker.stored == max_frames)
            {
                ++worker.depth;
                report_once(
                    stack_full_reported, get_itt_globals().task_stack_full);
                return;
            }

            worker.frames[worker.stored++] = {task, name};
            ++worker.depth;

            ___itt_id id = task_id_value(task);
            ::itt_task_begin_overlapped(get_itt_globals().domain.domain_, &id,
                name_handle(name != nullptr ? name : "task"));
        }

        void save_frames() noexcept
        {
            open_frames& worker = worker_frames();
            for (auto& slot : saved)
            {
                void const* expected = nullptr;
                if (!slot.owner.compare_exchange_strong(expected, &claimed,
                        std::memory_order_acquire, std::memory_order_relaxed))
                {
                    continue;
                }

                slot.stored = worker.stored - 1;
                for (std::size_t i = 0; i != slot.stored; ++i)
                    slot.frames[i] = worker.frames[i + 1];
                slot.extra_depth = worker.depth - worker.stored;

                slot.owner.store(
                    worker.frames[0].task, std::memory_order_release);
                saved_count.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            report_once(
                table_full_reported, get_itt_globals().saved_frames_full);
        }

        saved_frames* find_saved(void const* task) noexcept
        {
            if (saved_count.load(std::memory_order_relaxed) == 0)
                return nullptr;

            for (auto& slot : saved)
            {
                if (slot.owner.load(std::memory_order_acquire) == task)
                    return &slot;
            }
            return nullptr;
        }

        void release(saved_frames& slot) noexcept
        {
            slot.owner.store(nullptr, std::memory_order_release);
            saved_count.fetch_sub(1, std::memory_order_relaxed);
        }

        void begin_task(void const* task, char const* name) noexcept
        {
            open_frames& worker = worker_frames();
            if (worker.depth != 0)
            {
                if (worker.stored == worker.depth &&
                    worker.frames[worker.stored - 1].task == task)
                {
                    return;
                }
                push_frame(task, name);
                return;
            }

            push_frame(task, name);
            if (saved_frames* slot = find_saved(task))
            {
                for (std::size_t i = 0; i != slot->stored; ++i)
                    push_frame(slot->frames[i].task, slot->frames[i].name);
                worker.depth += slot->extra_depth;
                release(*slot);
            }
        }

        // The resume hook fires from the woken fiber after the scheduler has
        // already begun its outer task. It never starts a new nesting level,
        // so it only opens a segment if nothing on this worker has yet.
        void resume_task(void const* task, char const* name) noexcept
        {
            if (worker_frames().depth == 0)
                begin_task(task, name);
        }

        // A park takes the whole fiber off this worker, so every open frame
        // is ended; the inline ones are saved to reopen with the outer task.
        void end_current_worker() noexcept
        {
            open_frames& worker = worker_frames();
            if (worker.depth == 0)
                return;
            if (worker.depth > 1)
                save_frames();

            auto const* domain = get_itt_globals().domain.domain_;
            while (worker.stored != 0)
            {
                ___itt_id id =
                    task_id_value(worker.frames[--worker.stored].task);
                ::itt_task_end_overlapped(domain, &id);
            }
            worker.depth = 0;
        }

        // Completion ends the completing task's frame and any frame still open
        // above it, and leaves the frames below it, its parents, running.
        // Past the capacity the innermost frame has no segment, and inline
        // frames unwind in order, so it is only counted down.
        void end_task(void const* task) noexcept
        {
            open_frames& worker = worker_frames();
            if (worker.depth > worker.stored)
            {
                --worker.depth;
                return;
            }

            std::size_t pos = worker.stored;
            while (pos != 0 && worker.frames[pos - 1].task != task)
                --pos;
            if (pos == 0)
                return;

            // A child runs on its parent's stack and cannot outlive it, so a
            // frame still open above the completing task missed its own end.
            // Those are closed with it instead of staying open on this worker.
            auto const* domain = get_itt_globals().domain.domain_;
            while (worker.stored >= pos)
            {
                ___itt_id id =
                    task_id_value(worker.frames[--worker.stored].task);
                ::itt_task_end_overlapped(domain, &id);
            }
            worker.depth = worker.stored;
        }
    }    // namespace

    // the callers (inline in the header) have checked use_ittnotify_api
    namespace detail {

        void task_staged(char const* name, void const*) noexcept
        {
            // A staged task has no thread_data yet, hence no id; a plain marker
            // records the enqueue without opening an overlapped task.
            util::itt::emit_marker(get_itt_globals().domain,
                util::itt::string_handle(
                    name_handle(name != nullptr ? name : "staged")));
        }

        void task_created(
            char const*, void const* task_id, void const*) noexcept
        {
            ___itt_id id = task_id_value(task_id);
            ::itt_id_create(get_itt_globals().domain.domain_, &id);
        }

        void task_executing(
            void const* task_id, char const* name, std::size_t) noexcept
        {
            begin_task(task_id, name);
        }

        void task_yielded(void const*, char const*) noexcept
        {
            end_current_worker();
        }

        void task_suspended(void const*, char const*, char const*) noexcept
        {
            end_current_worker();
        }

        void task_resumed(
            void const* task_id, char const* name, char const*) noexcept
        {
            resume_task(task_id, name);
        }

        void task_completed(void const* task_id, char const*) noexcept
        {
            end_task(task_id);
        }

        void task_deleted(void const* task_id) noexcept
        {
            // A parked task destroyed without resuming must not leave its frames
            // behind for the next task allocated at the same address.
            if (saved_frames* slot = find_saved(task_id))
                release(*slot);

            ___itt_id id = task_id_value(task_id);
            ::itt_id_destroy_value(get_itt_globals().domain.domain_, &id);
        }
    }    // namespace detail
#endif

#if defined(HPX_HAVE_TRACING_WORK_STEALING_EVENTS)
    HPX_NOINLINE void work_stolen(std::size_t thief, std::size_t victim,
        void const* task_id, char const*) noexcept
    {
        if (!use_ittnotify_api)
            return;

        // A marker id only names that marker, so each steal gets a fresh one
        // from a per-thread counter. The stolen task is carried as metadata,
        // which needs no live task id and so also works with lifecycle off.
        thread_local std::size_t steal_count = 0;
        std::size_t const n = ++steal_count;
        ___itt_id id = ::itt_id_value(&steal_count, n);

        auto const& g = get_itt_globals();
        auto const* domain = g.domain.domain_;
        std::uint64_t const thief_id = thief;
        std::uint64_t const victim_id = victim;
        std::uint64_t const task = static_cast<std::uint64_t>(
            reinterpret_cast<std::uintptr_t>(task_id));

        ::itt_id_create(domain, &id);
        ::itt_marker(domain, &id, g.work_stolen.handle_);
        ::itt_metadata_add(domain, &id, g.thief.handle_, thief_id);
        ::itt_metadata_add(domain, &id, g.victim.handle_, victim_id);
        ::itt_metadata_add(domain, &id, g.task.handle_, task);
        ::itt_id_destroy_value(domain, &id);
    }
#endif

#if defined(HPX_HAVE_PARCEL_PROFILING)
    namespace {

        // A send and its receive happen in different processes, so each
        // parcel event is a marker on a fresh id, as for a steal, and carries
        // the parcel id as metadata for pairing the two afterwards.
        HPX_NOINLINE ___itt_id begin_parcel_marker(
            util::itt::string_handle const& name, std::uint64_t msb,
            std::uint64_t lsb) noexcept
        {
            thread_local std::size_t parcel_count = 0;
            std::size_t const n = ++parcel_count;
            ___itt_id id = ::itt_id_value(&parcel_count, n);

            auto const& g = get_itt_globals();
            auto const* domain = g.domain.domain_;
            ::itt_id_create(domain, &id);
            ::itt_marker(domain, &id, name.handle_);
            ::itt_metadata_add(domain, &id, g.parcel_id_msb.handle_, msb);
            ::itt_metadata_add(domain, &id, g.parcel_id_lsb.handle_, lsb);
            return id;
        }

        void add_locality(___itt_id const& id,
            util::itt::string_handle const& key,
            std::uint64_t locality) noexcept
        {
            if (locality != detail::invalid_locality)
            {
                ::itt_metadata_add(get_itt_globals().domain.domain_, &id,
                    key.handle_, locality);
            }
        }
    }    // namespace

    void send_parcel(std::uint64_t tag_msb, std::uint64_t tag_lsb,
        std::uint64_t size, std::uint64_t target_locality_id) noexcept
    {
        if (!use_ittnotify_api)
            return;

        auto const& g = get_itt_globals();
        ___itt_id const id =
            begin_parcel_marker(g.parcel_send, tag_msb, tag_lsb);
        ::itt_metadata_add(g.domain.domain_, &id, g.size.handle_, size);
        add_locality(id, g.target_locality, target_locality_id);
        ::itt_id_destroy_value(g.domain.domain_, &id);
    }

    void recv_parcel(std::uint64_t tag_msb, std::uint64_t tag_lsb,
        std::uint64_t source_locality_id) noexcept
    {
        if (!use_ittnotify_api)
            return;

        auto const& g = get_itt_globals();
        ___itt_id const id =
            begin_parcel_marker(g.parcel_recv, tag_msb, tag_lsb);
        add_locality(id, g.source_locality, source_locality_id);
        ::itt_id_destroy_value(g.domain.domain_, &id);
    }

    void parcel_scheduled(std::uint64_t tag_msb, std::uint64_t tag_lsb,
        std::uint64_t source_locality_id,
        std::uint64_t source_thread_id) noexcept
    {
        if (!use_ittnotify_api)
            return;

        auto const& g = get_itt_globals();
        ___itt_id const id =
            begin_parcel_marker(g.parcel_scheduled, tag_msb, tag_lsb);
        add_locality(id, g.source_locality, source_locality_id);
        ::itt_metadata_add(
            g.domain.domain_, &id, g.source_thread.handle_, source_thread_id);
        ::itt_id_destroy_value(g.domain.domain_, &id);
    }

    void parcel_created(std::uint64_t tag_msb, std::uint64_t tag_lsb,
        char const* action_name, std::uint64_t target_locality_id,
        std::uint64_t parent_thread_id) noexcept
    {
        if (!use_ittnotify_api)
            return;

        auto const& g = get_itt_globals();
        ___itt_id const id =
            begin_parcel_marker(g.parcel_created, tag_msb, tag_lsb);
        add_locality(id, g.target_locality, target_locality_id);
        ::itt_metadata_add(
            g.domain.domain_, &id, g.parent_thread.handle_, parent_thread_id);
        if (action_name != nullptr)
        {
            ::itt_metadata_add(
                g.domain.domain_, &id, g.action.handle_, action_name);
        }
        ::itt_id_destroy_value(g.domain.domain_, &id);
    }

    void parcel_action_done(
        std::uint64_t tag_msb, std::uint64_t tag_lsb) noexcept
    {
        if (!use_ittnotify_api)
            return;

        auto const& g = get_itt_globals();
        ___itt_id const id =
            begin_parcel_marker(g.parcel_action_done, tag_msb, tag_lsb);
        ::itt_id_destroy_value(g.domain.domain_, &id);
    }
#endif

}    // namespace hpx::tracing

#endif
