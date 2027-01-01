..
    Copyright (C) 2007-2026 Hartmut Kaiser

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _hpx_2_0_1:

==================
|hpx| V2.0.1 (TBD)
==================

General changes
===============

This point release fixes problems found in |hpx| V2.0.0. It consists of fixes
that were merged to the master branch after V2.0.0 and that apply to the 2.0
code base. It doesn't contain any of the new features of the master branch.

Synchronization, futures and LCOs
---------------------------------

- ``hpx::stop_callback`` now waits for a callback running on a thread that is
  not an |hpx| thread before it is destroyed, and assigning to an
  ``hpx::stop_source`` releases the old stop state correctly.
- ``hpx::condition_variable_any::wait`` with a stop token returns the result of
  the predicate when it observes a stop request.
- Calling an ``hpx::packaged_task`` a second time no longer invokes its callable
  again.
- ``hpx::unwrap`` can be used with containers of containers that hold no
  futures, which fixes ``hpx::reduce`` over ``std::string``.
- Coroutines returning an ``hpx::future`` or ``hpx::shared_future`` no longer
  use their frame after it was freed or cause a double free, and the
  asynchronous pack traversal (used by ``hpx::dataflow`` and
  ``hpx::when_all``) destroys its iterators before its frame completes.
- The result of a coroutine returning an ``hpx::future`` is destroyed only after
  the accesses of the other holders of its shared state.
- A timer no longer wakes a thread after the suspension it was set for has
  ended.
- A suspension with a timeout no longer misses its timeout when creating the
  timer thread yields.
- A timed wait on a future from a thread that is not an |hpx| thread no longer
  deadlocks the thread that makes the future ready.
- A notification of a condition variable that races with the timeout of a
  timed wait no longer wakes the next suspension of the waiting thread.
- A condition variable waited on by a thread that is not an |hpx| thread no
  longer keeps a stale wakeup that makes a later ``wait()`` time out at once.
- ``hpx::split_future`` on an ``hpx::shared_future`` no longer moves the value
  out of the shared state, which other copies of the future still see.
- ``hpx::util::traverse_pack`` visits the elements of a ``std::array``.
- ``hpx::wait_any`` and ``hpx::wait_some`` no longer crash on a future without
  a shared state.
- ``hpx::when_any`` with an empty range, or with several ranges that are all
  empty, returns a ready future instead of one that never becomes ready.
- ``hpx::when_some`` no longer misses the indices of futures that become ready
  at the same time.
- ``hpx::when_all``, ``hpx::when_any`` and ``hpx::when_some`` accept a
  ``std::forward_list`` of futures.
- ``hpx::wait_some`` and ``hpx::wait_any`` report ``bad_parameter`` if there are
  fewer futures than they are asked to wait for, instead of waiting forever.
- Setting the value of a promise from two threads at the same time no longer
  constructs both values in the same storage.
- ``hpx::packaged_task::get_future`` and ``hpx::wait_or_handle_timeout`` honor
  the error code passed to them; the latter no longer waits without bound after
  its timeout.
- A semaphore no longer loses a wakeup when its waiters request different
  counts.
- ``hpx::lcos::local::channel``, ``one_element_channel`` and ``trigger`` no
  longer deadlock when a continuation of one of their futures uses the same
  object again.
- ``hpx::shared_mutex::unlock_upgrade()`` wakes a thread queued in
  ``lock_upgrade()`` while other readers still hold the mutex.
- ``close()`` of ``hpx::lcos::local::channel_spsc`` and ``channel_mpsc`` no
  longer throws on a spurious failure of its compare-exchange.

Senders and receivers
---------------------

- Fixed races and lifetime problems in ``run_loop``, ``when_all_vector`` and
  ``async_rw_mutex`` that could lead to deadlocks, dropped continuations or
  calls to ``std::terminate``.
- A future created by ``make_future`` on a ``run_loop`` scheduler no longer
  calls ``finish()`` on the loop when it becomes ready. Waiting on the future
  runs the loop until the operation has completed. Code that runs the loop
  itself, for instance by calling ``run()`` on another thread, has to call
  ``finish()`` explicitly to make ``run()`` return.
- Errors that are not exceptions are now propagated through the bridge from
  senders to futures.
- ``when_all_vector`` can be connected as an lvalue and advertises its stopped
  completion.
- The bulk adaptors forward the environment of the downstream receiver, for
  instance its stop token, to the sender before them.
- ``sync_wait`` no longer deadlocks when the sender completes on the scheduler
  that ``sync_wait`` gives its receiver.
- The bulk operations of the thread pool scheduler use only the worker threads
  of the pool they run on.
- The bulk operations of the thread pool and parallel schedulers run in parallel
  again after ``continues_on``, and under ``starts_on`` and ``on``, instead of
  sequentially on one thread.
- ``bulk`` on the thread pool scheduler passes the elements of a range shape to
  the function instead of their positions, and can be started from a thread
  that is not an |hpx| thread.
- Bulk shapes that are too large for the thread pool scheduler are reported as
  an error instead of being cut to 32 bits, and the chunked bulk operations of
  ``parallel_scheduler`` handle 2^32 and more elements per chunk.
- ``continues_on`` to the thread pool scheduler forwards errors of any type.
- A ``read()`` of an ``async_rw_mutex`` after a ``readwrite()`` no longer hangs,
  and its senders can be destroyed without being started.

Parallel algorithms
-------------------

- Fixed wrong results of the parallel set operations (``set_union``,
  ``set_symmetric_difference``, ``set_intersection``, ``includes``), of
  ``partial_sort``, ``nth_element``, ``make_heap``, ``any_of`` and
  ``reduce_by_key``, and of the reducing algorithms used with
  ``auto_chunk_size``.
- ``inclusive_scan``, ``exclusive_scan``, their transforming versions and
  ``copy_if`` give correct results with ``auto_chunk_size``, and the chunk used
  for measuring no longer goes past the end of the range.
- ``hpx::merge`` works with ``std::move_iterator`` inputs and compiles with
  ``auto_chunk_size`` and ``persistent_auto_chunk_size``.
- The parallel ``ranges`` set operations return the ends of their inputs and
  accept sentinels of a different type. The sequential ones and ``includes`` no
  longer use temporaries returned by the iterators after they were destroyed.
- The ``hpx::ranges`` versions of ``remove``, ``remove_if``, ``replace``,
  ``replace_if``, ``replace_copy``, ``replace_copy_if``, ``find_if``,
  ``find_if_not``, ``find_last_if``, ``find_last_if_not`` and
  ``contains_subrange`` accept projections that change the type of the elements.
  ``ranges::remove_copy`` no longer converts the projected elements to the type
  of the value, and the parallel ``ranges::includes`` doesn't copy them.
- ``starts_with``, ``ranges::contains``, ``ranges::partial_sort_copy``,
  ``uninitialized_copy_n``, ``uninitialized_move_n``,
  ``ranges::uninitialized_copy`` and ``ranges::uninitialized_move`` no longer
  lose elements of single-pass inputs.
- ``ends_with`` without an execution policy requires forward iterators or
  inputs of known size. It no longer accepts other single-pass iterators, for
  which it couldn't work.
- The parallel ``partial_sort`` returns the end of the whole range, and the
  parallel ``nth_element`` no longer accesses the element after the range.
- ``equal`` with a sender policy no longer reads past the end of the second
  range if it is shorter than the first one.
- ``reduce_by_key`` no longer overwrites elements after the end of its output.
- ``stable_partition`` no longer moves elements onto themselves, which could
  destroy their values.
- ``shift_left`` and ``shift_right`` with an execution policy compile with
  forward iterators.
- ``reduce`` and ``transform_reduce`` of narrow integer types no longer overflow
  while they combine partial results in the narrow type. With ``unseq`` and
  ``par_unseq`` they give correct results for large element types, and the
  version of ``transform_reduce`` with two ranges is vectorized for ``float``
  and ``double``.
- ``inclusive_scan`` and ``exclusive_scan`` compile with ``par_simd``, the
  ``fixed_size_simd`` policies vectorize with the ``STD_EXPERIMENTAL_SIMD``
  backend, and iterators to volatile elements are no longer used for SIMD.
- ``fma`` and the exclusive or of two masks compile with the emulated SIMD
  types.
- An empty range with value-initialized iterators no longer fails the checks of
  the debug mode of libstdc++.
- Fixed the iterators returned by ``reverse_copy``, ``rotate_copy`` and the
  sequential ``ranges::transform`` and ``ranges::set_intersection``.
- More ``hpx::ranges`` algorithms accept a sentinel of a different type than
  the iterator, and ``hpx::reduce`` no longer requires the dereferenced
  iterator to be convertible to the type of the initial value.
- ``rotate`` no longer reads past the end of the affinity masks when it runs
  with a sender policy.
- The segmented versions of ``equal``, ``mismatch``, ``adjacent_difference``,
  ``copy``, ``move``, ``transform`` and ``transform_reduce`` with two ranges
  handle partition boundaries correctly.
- The segmented parallel ``mismatch`` reports the exceptions thrown by a
  comparison even if an earlier comparison found a mismatch, and the segmented
  ``equal`` and ``mismatch`` accept const elements in the second range.
- The segmented ``transform`` accepts an empty second range, and
  ``find_first_of`` with a sender policy returns the end of the range if there
  is nothing to search.
- The parallel algorithms compile with ``guided_chunk_size``.
- ``for_loop_strided`` and ``for_loop_n_strided`` pass the correct induction
  values to every partition when they run with a parallel policy.

Schedulers, threads and containers
----------------------------------

- Fixed the mapping of PU masks in the scheduler mode setters, a race of the
  steal masks in the local schedulers and the counting of threads in the
  thread queues.
- The index-queue bulk executors handle failures to spawn a thread.
- Bulk executions that spawn their tasks hierarchically wait for the tasks
  already launched if launching another one fails, and run all elements on the
  requested stack size.
- ``fork_join_executor`` can be created and used from a thread outside of the
  worker threads it runs on, and places its work correctly on thread pools that
  don't start at the first worker thread.
- The bulk functions and ``sync_execute`` of ``limiting_executor`` compile, and
  it no longer hangs after bulk operations or after the underlying executor
  rejected a task.
- The SIGSEGV and termination handlers no longer deadlock on POSIX systems.
- Stack overflows of |hpx| threads are detected again on x86 Linux, a fault that
  is not a stack overflow ends the process on powerpc and s390x instead of
  looping forever, and the handler no longer leaks memory for each new stack.
- A thread created from outside a pool while its last worker leaves the
  scheduling loop is no longer stranded, which could make the runtime hang at
  shutdown.
- Move assignment of ``concurrent_unordered_map`` and
  ``concurrent_unordered_set`` is synchronized.
- The copy and move constructors of ``concurrent_vector``,
  ``concurrent_unordered_map`` and ``concurrent_unordered_set`` use the
  allocator of their source, and an exception thrown by their move assignment
  no longer terminates the application.
- Fixed use-after-free and exception safety problems of ``small_vector`` when it
  inserts copies of its own elements or a constructor throws, and moving,
  splicing and erasing from an ``intrusive_list``.
- Creating an ``hpx::unordered_map`` no longer writes to freed memory, and an
  ``hpx::partitioned_vector`` constructed from a future waits until it can be
  used.
- ``hpx::compute::vector::resize`` is implemented. It did nothing before.
- The shared-priority scheduler no longer takes thread objects from the free
  list of another worker without synchronization, and high-priority work
  staged for a worker that has stopped is still run.
- The work-requesting scheduler no longer starves normal and bound work on a
  worker while high-priority work keeps arriving, for instance from a thread
  that yields with ``pending_boost``.
- ``threadmanager::wait()`` and ``wait_for()`` suspend while other work exists
  instead of yielding, which made the shutdown hang on a single worker thread.
- A fatal error reported while the runtime runs is thrown from ``hpx::init``
  instead of hanging the application, and also ends the other localities.
- ``hpx::thread::get_future`` no longer deadlocks when the thread exits or is
  canceled, and returns a ready future for a thread that has already ended.
- A thread pool that can't create all of its worker threads reports the error
  instead of hanging.
- Fixed races of the internal timers when they are restarted, stopped or
  destroyed while one of their callbacks runs.
- ``--hpx:bind=none`` leaves the worker threads unbound again, the
  ``numa-balanced`` distribution reports the correct processing units, and the
  number of worker threads is correct if several of them share a processing
  unit.
- ``--hpx:cores=0`` is rejected instead of hanging during startup.
- ``hpx.default_scheduler_mode`` applies to the default thread pool. Invalid
  modes are rejected.
- The local scheduler steals work only if stealing is enabled.
- The callback passed to ``enumerate_os_threads`` can query the runtime for data
  about the threads without deadlocking.
- On ARM, PowerPC and s390 the internal timestamps count nanoseconds, as
  expected by their users. The waiting threads of ``fork_join_executor`` could
  block their cores for minutes before.
- A failure to format or write a log message no longer makes the logged
  operation fail.
- Threads are counted as executed only once, the idle rates of the creation and
  the cleanup of threads are correct after a reset, and the utilization of a
  thread pool that is not running is reported as zero.

Distributed runtime, parcels and collectives
--------------------------------------------

- Fixed several problems during shutdown: parcels received after the worker
  threads stopped no longer abort the application, the parcelports are stopped
  before the distributed runtime is cleared, and the global barrier is
  detached only after all shutdown functions have run. The TCP parcelport no
  longer deadlocks while it shuts down.
- The runtime no longer hangs when a startup function throws an exception, or
  when registering the message handlers or performance counters fails during
  startup.
- The collective operations no longer deadlock on a communicator that can't
  be resolved, or when a request for a later generation arrives before the
  earlier generations are done. Such a request now returns right away instead
  of waiting for the earlier generations.
- A pinned migratable component is destroyed only when it is unpinned for the
  last time.
- ``supervision_dispatch`` evicts peers fenced by failure detection from its
  registry, so ``snapshot_peers()`` no longer lists them, without removing a
  peer that has come back with a new epoch.
- Output written to ``hpx::cout`` after the runtime has stopped is no longer
  lost and no longer aborts the application. ``hpx::endl`` and ``hpx::flush``
  are aliases of ``std::endl`` and ``std::flush`` now, as they already were in
  builds without the distributed runtime.
- Failures of sends that the parcel handler reschedules are reported through
  the write handler instead of being lost.
- Coalesced parcels are no longer reported as failed, although they are sent
  later, when the coalescing timer can't be started anymore during shutdown.
- Disconnecting a locality no longer destroys its message handlers while other
  threads still hand parcels to them, which crashed or hung the application.
- Performance counters for a worker thread that a thread pool doesn't have are
  rejected when they are created.
- Components can be created on other localities from code compiled with nvcc.
- The exceptions thrown for MPI errors show the file, the line and the error
  message of MPI.
- A parcelport that fails while the runtime is created is reported by
  ``hpx::init``, which returns -1, instead of aborting the application. An
  error that embeds another error with the same code shows the code once.
- The futures of colocation lookups use the shared state specialized for
  ``hpx::id_type``, which fixes a crash when they are destroyed.
- A distributed runtime that fails while it is constructed no longer leaves
  the global pointers to it behind.

Utilities and serialization
---------------------------

- Loading an empty ``std::list`` or ``std::deque`` from an archive clears the
  target container.
- Deserializing a null ``std::shared_ptr`` or ``std::unique_ptr`` clears the
  target.
- Fixed ``hpx::util::format``, ``regex_from_pattern`` and
  ``parse_sed_expression`` for malformed input, and the size accounting and
  ``update_if`` of the LRU cache.
- Objects serialized through smart pointers that are created during
  serialization are no longer mixed up with other objects at the same address,
  and archives with a binary filter (for instance compression) no longer lose
  data.
- The names of Tracy plots stay valid for the whole run, tasks described by a
  function address are shown in Tracy, performance counter values printed as
  csv go to the right tracing plot, and a reused thread object no longer puts
  a new task on the fiber row of the previous one.
- Fixed the deallocation size and ``max_size`` of the ``block_allocator`` of
  ``compute_local``.

Build system and platform support
---------------------------------

- The GASNet parcelport was removed from the 2.0 releases, together with the
  options ``HPX_WITH_PARCELPORT_GASNET``, ``HPX_WITH_PARCELPORT_GASNET_CONDUIT``
  and ``HPX_WITH_FETCH_GASNET`` and the run wrappers ``gasnet`` and
  ``gasnet-smp`` of ``hpxrun.py``. |hpx| V2.1.0 has a new implementation of it.
- |hpx| builds and runs with CUDA on Windows again.
- With HIP, the first use of a device from an |hpx| thread no longer overflows
  its stack: the devices are warmed up before ``hpx_main`` runs, selected by
  the new configuration entry ``hpx.hip.warmup``.
- Fixed building with nvcc and with CUDA 13.5, building the segmented
  algorithms with gcc 16, building with Clang 23 and warnings as errors, and
  including the |hpx| startup headers in builds with C++20 modules.
- ``HPX::auto_wrap_main`` works with clang on Windows, which targets the MSVC
  ABI.
- C++20 module builds register components under their own names. With MSVC
  19.44 and newer, components, examples and tests are now also built in module
  mode.
- Static builds keep the parts of the |hpx| modules that only register
  themselves, also for applications that use the pkg-config files.
- ``find_package(HPX)`` works if |hpx| was built with ``HPX_WITH_ITTNOTIFY=ON``,
  and the build tree of an |hpx| built with Tracy can be used by other projects.
- The new CMake option ``HPX_WITH_TRACY_VERBOSE`` turns on the diagnostic
  messages of Tracy in Debug builds, which are now off by default.
- The target architecture is detected when cross-compiling.
- ``HPX_IOSTREAM_WITH_WIDE_STREAMS`` takes effect again.
- Fixed building with ``HPX_WITH_BACKGROUND_THREAD_COUNTERS=ON``, and the
  pkg-config files of modules with private dependencies on libraries.
- The modules are compiled with the TBB backend of libstdc++ disabled, like the
  applications using |hpx|.
- Fetched dependencies no longer install their source paths and empty
  directories.
- |hpx| is now compliant with the `REUSE <https://reuse.software/>`_
  specification.

Closed issues
=============

* :hpx-issue:`8986` - find_package(HPX) fails if HPX was built with HPX_WITH_ITTNOTIFY=ON
* :hpx-issue:`8938` - intrusive_list: move operations do not clear source, self-splice corrupts list, and erase(nullptr) asserts on empty list
* :hpx-issue:`8889` - Static builds: --whole-archive around module libraries is empty, unreferenced objects are dropped
* :hpx-issue:`8878` - hpx::merge doesn't compile with auto_chunk_size or persistent_auto_chunk_size
* :hpx-issue:`8770` - small_vector::emplace and insert invalidate self-aliasing arguments and leave uninitialized holes on throw
* :hpx-issue:`8694` - small_vector::emplace_back reallocates before reading arguments and increments size before construction
* :hpx-issue:`8637` - set_difference: -Wmaybe-uninitialized warning in set_difference.hpp:224 with GCC 15.1.0
* :hpx-issue:`8601` - Inconsistent synchronization of timer state in interval_timer::restart
* :hpx-issue:`8600` - local_queue_scheduler does not consistently respect work-stealing configuration
* :hpx-issue:`8598` - enumerate_os_threads can hang when callbacks query thread metadata
* :hpx-issue:`8597` - `when_some` may return incomplete results during concurrent future completion
* :hpx-issue:`8574` - bulk after starts_on/on(thread_pool_scheduler) runs sequentially; thread_pool_bulk_sender adds set_error(std::exception_ptr)
* :hpx-issue:`8573` - thread_pool_scheduler_bulk narrows shape to std::uint32_t
* :hpx-issue:`8530` - ranges::uninitialized_copy and ranges::uninitialized_move consume single-pass input with an empty destination
* :hpx-issue:`8528` - uninitialized_copy_n and uninitialized_move_n skip elements with single-pass input iterators
* :hpx-issue:`8526` - bulk after continues_on(thread_pool_scheduler) runs sequentially on one OS thread
* :hpx-issue:`8518` - Parallel ranges::includes unnecessarily copies move-only projected keys
* :hpx-issue:`8517` - Parallel shift_left and shift_right fail to compile with forward-only iterators
* :hpx-issue:`8516` - ranges::partial_sort_copy loses elements from single-pass input with a distinct sentinel
* :hpx-issue:`8515` - limiting_executor::wait_all hangs after a rejected single-task submission
* :hpx-issue:`8507` - thread_pool_init_parameters keeps references to temporaries (ASan stack-use-after-scope)
* :hpx-issue:`8484` - auto_chunk_size(n) with n >= range length writes past the range or crashes with SIGFPE
* :hpx-issue:`8483` - inclusive_scan, exclusive_scan and copy_if give wrong results with auto_chunk_size()
* :hpx-issue:`8480` - Partial OS thread creation failure can deadlock scheduled thread pool startup
* :hpx-issue:`8458` - HPX_IOSTREAM_WITH_WIDE_STREAMS has no effect
* :hpx-issue:`8457` - counting_semaphore_var: signal() can leave a waiter blocked when waiters request different counts (lost wakeup)
* :hpx-issue:`8450` - UBSan: invalid downcast after destroy() in future_data_allocator::destroy()
* :hpx-issue:`8431` - A segfault in an HPX thread hangs instead of crashing on powerpc and s390x Debug builds
* :hpx-issue:`8388` - numa-balanced returns incorrect PU IDs for workers on later NUMA nodes
* :hpx-issue:`8386` - POSIX ucontext makes an unnecessary madvise call on the first shallow stack recycle
* :hpx-issue:`8377` - hpx::compute::vector::resize() is a no-op
* :hpx-issue:`8360` - starts_with no-policy implementation consumes single-pass input iterators
* :hpx-issue:`8359` - ends_with no-policy overloads accept unsized single-pass input iterators
* :hpx-issue:`8351` - Fix one-shot weak compare-exchange in SPSC and MPSC channel close()
* :hpx-issue:`8344` - pool_timer races between timer_handler and public state operations
* :hpx-issue:`8335` - [Bug] async_rw_mutex: permanent deadlock on read() after readwrite() and Debug assertion failures on unstarted senders
* :hpx-issue:`8306` - hpx::ranges::find_last_if and find_last_if_not reject predicates over projected values
* :hpx-issue:`8262` - hpx::util::traverse_pack does not compile for std::array
* :hpx-issue:`8260` - Coroutine stack overflow detection doesn't detect overflows, and its tests haven't been built since 2017
* :hpx-issue:`8249` - Parallel ranges set operations (set_union, set_intersection, set_difference, set_symmetric_difference) do not compile with a sentinel of a different type
* :hpx-issue:`8237` - Parallel partial_sort returns an iterator inside the range for large inputs
* :hpx-issue:`8218` - Stale wakeup of a std::thread waiter makes a later condition_variable::wait() return timeout
* :hpx-issue:`8217` - Timed suspension can lose its timeout if creating the timer thread yields
* :hpx-issue:`8208` - Binary segmented transform_reduce mishandles partition boundaries and different localities
* :hpx-issue:`8200` - hpx::ranges::remove_if and remove do not compile with a projection that changes the value type
* :hpx-issue:`8179` - Deserializing a null shared_ptr/unique_ptr does not clear the existing target
* :hpx-issue:`8156` - hpx::ranges::find_if, find_if_not, and contains_subrange check predicate invocability against unprojected iterator value_type instead of projected type
* :hpx-issue:`8155` - hpx::ranges::replace, replace_if, replace_copy, and replace_copy_if fail to compile with value-type-changing projections (and replace_copy rejects output iterators)
* :hpx-issue:`8135` - Policy-based segmented move mishandles partition boundaries and different localities
* :hpx-issue:`8129` - hpx::ranges::contains and the two-range hpx::ranges::transform don't compile with a sentinel of a different type
* :hpx-issue:`8127` - Segmented copy traversal mishandles partition boundaries and different localities
* :hpx-issue:`8124` - Unary segmented traversal mishandles partition boundaries and foreign localities
* :hpx-issue:`8115` - Several parallel algorithms don't compile with guided_chunk_size
* :hpx-issue:`8105` - hpx::heap_until (par) 6% slower since #7963
* :hpx-issue:`8070` - Runtime hangs, busy, when a startup function throws on one of two localities
* :hpx-issue:`8064` - Parallel set operations lose results when a chunk size is set
* :hpx-issue:`8041` - hpx::util::format never returns for a replacement field with an explicit index and no closing '}'
* :hpx-issue:`8039` - parse_sed_expression throws std::out_of_range when the search part has no closing '/'
* :hpx-issue:`8037` - Shared priority scheduler takes thread objects from another worker's free list without synchronization
* :hpx-issue:`8030` - Prevent fenced eviction from removing a self-joined peer that starts a new epoch
* :hpx-issue:`8017` - Thread count of a scheduler can miss a thread that moves between queues
* :hpx-issue:`8013` - packaged_task::operator() invokes the callable again when called a second time
* :hpx-issue:`8011` - regex_from_pattern reads past the end of the string when the pattern ends in '['
* :hpx-issue:`8003` - Several hpx::ranges algorithms don't compile when the end of a range is a sentinel of a different type
* :hpx-issue:`7999` - Binary segmented traversal mishandles partition boundaries and crashes with different localities
* :hpx-issue:`7995` - hpx::stop_source copy/move assignment doesn't release the old stop state's source count
* :hpx-issue:`7990` - Make HPX compatible with https://reuse.software/
* :hpx-issue:`7971` - std::list and std::deque deserialization doesn't clear the target when the archive holds an empty container
* :hpx-issue:`7969` - reduce_by_key ignores the user-supplied comparator for the last key
* :hpx-issue:`7960` - hpx::ranges::is_partitioned fails to compile with distinct C++20 sentinels (e.g., std::views::take_while)
* :hpx-issue:`7950` - Credit decrement to a disconnected locality can still throw when put_parcel() reschedules the send
* :hpx-issue:`7945` - hpx::unwrap fails to compile for a container of containers without futures, which breaks hpx::reduce of std::string
* :hpx-issue:`7943` - count_direct_children_7830 sometimes counts one extra executed thread
* :hpx-issue:`7940` - Sequential ranges::transform (two ranges) and ranges::set_intersection return the wrong in1/in2 iterators
* :hpx-issue:`7935` - Parallel set_union and set_symmetric_difference silently drop elements of the second range
* :hpx-issue:`7932` - Parallel ranges set operations (set_union, set_intersection, set_difference, set_symmetric_difference) return the wrong in1/in2 iterators
* :hpx-issue:`7929` - partial_sort and nth_element return wrong results when the recursion depth limit is reached: the heap fallback selects the largest elements
* :hpx-issue:`7924` - Coordinate lifecycle epoch transitions with fenced-peer eviction
* :hpx-issue:`7921` - Work-requesting scheduler: a thread yielding with pending_boost starves other work on its worker thread
* :hpx-issue:`7916` - condition_variable: a timed wait can still receive a late wakeup
* :hpx-issue:`7915` - A timed wait on a future from a non-HPX thread deadlocks the thread that makes it ready
* :hpx-issue:`7913` - hpx::ranges::reverse_copy and rotate_copy with par return the wrong input iterator
* :hpx-issue:`7906` - Uncatchable std::terminate() and dropped continuations in async_rw_mutex
* :hpx-issue:`7905` - make_heap with par can produce an invalid heap for sizes 2^k and 2^k + 1
* :hpx-issue:`7890` - State Machine Race and Permanent Deadlock in run_loop::push_back
* :hpx-issue:`7881` - hpx::adjacent_difference doesn't handle values at segmented partition boundaries
* :hpx-issue:`7870` - includes returns true with a parallel policy if the second range contains a run of equal elements that is not in the first range
* :hpx-issue:`7861` - rotate_sender test aborts with std::bad_array_new_length
* :hpx-issue:`7851` - Unsynchronized Move-Assignment in concurrent_unordered_map and concurrent_unordered_set
* :hpx-issue:`7814` - Segmented equal and mismatch mishandle unaligned ranges and partition placement
* :hpx-issue:`7811` - Scheduler mode setters apply PU masks to the wrong workers, and write past modes\_ with several pools
* :hpx-issue:`7806` - Critical concurrency and safety defects in P2300 execution algorithms and async combinators
* :hpx-issue:`7788` - stop_callback destructor doesn't wait for a callback running on another non-HPX thread
* :hpx-issue:`6647` - Incorrect reduce implementation
* :hpx-issue:`6430` - HPX distributed barrier runs into assertion error

Closed pull requests
====================

* :hpx-pr:`9085` - Remove the GASNet parcelport from the 2.0 releases
* :hpx-pr:`8994` - Create Amplifier::amplifier in HPXConfig.cmake for ITT builds
* :hpx-pr:`8988` - Keep reduce_by_key from overwriting values past the returned iterator
* :hpx-pr:`8983` - propagate the disabled TBB backend to HPX modules
* :hpx-pr:`8968` - Check for an hpx::exception when a timer registration comes too late
* :hpx-pr:`8964` - Don't start a pool_timer too late during shutdown, flush coalesced parcels then
* :hpx-pr:`8939` - datastructures: fix move semantics, self-splice, and erase(nullptr) in intrusive_list
* :hpx-pr:`8915` - Bump lukka/get-cmake from 4.5.1 to 4.5.2
* :hpx-pr:`8914` - fix static module registration when linking HPX
* :hpx-pr:`8908` - Reject --hpx:cores=0 before affinity setup
* :hpx-pr:`8897` - Take the worker count of thread pool tests from the process mask
* :hpx-pr:`8891` - Fix merge not compiling with auto_chunk_size
* :hpx-pr:`8846` - Name the dependency's file for private dependencies in pkgconfig files
* :hpx-pr:`8840` - Prevent narrowing in the parallel scheduler's chunked backend
* :hpx-pr:`8836` - Keep projected values intact in ranges remove_copy
* :hpx-pr:`8835` - Honor error codes in packaged_task::get_future
* :hpx-pr:`8834` - Allow const synchronous execution through limiting_executor
* :hpx-pr:`8809` - Don't wait without bound in wait_or_handle_timeout with an error code
* :hpx-pr:`8798` - algorithms: Return original end iterator from nth_element scheduler-executor path
* :hpx-pr:`8774` - Fix a race in the wait_for_7915 regression test
* :hpx-pr:`8773` - Fix self-aliasing and exception safety in small_vector::emplace and insert
* :hpx-pr:`8747` - Export Tracy targets in build-tree HPX packages
* :hpx-pr:`8746` - Don't move the iterators in the constructors of the chunk iterators
* :hpx-pr:`8744` - Keep Tracy Debug diagnostics opt-in
* :hpx-pr:`8712` - Keep the shift of the sentinel tests of shift_right within the range
* :hpx-pr:`8710` - Fix the reset of the creation and cleanup idle rates
* :hpx-pr:`8708` - algorithms: Guard against self-move-assignment in stable_partition_seq
* :hpx-pr:`8707` - Don't bind worker threads with --hpx:bind=none
* :hpx-pr:`8699` - Fix bulk sender scheduling under starts_on and on
* :hpx-pr:`8695` - Construct the new element before reallocating in small_vector::emplace_back
* :hpx-pr:`8692` - Bump github/codeql-action from 4.39.6 to 4.39.7
* :hpx-pr:`8691` - Run all elements of hierarchical bulk operations on the requested stack size
* :hpx-pr:`8677` - Fix dangling references in the sequential set operations
* :hpx-pr:`8662` - Fix fma and operator^ of masks in the emulated simd types
* :hpx-pr:`8659` - Make the generic timestamp count nanoseconds
* :hpx-pr:`8658` - Cache vcpkg.exe for the Windows CI jobs and retry its download
* :hpx-pr:`8657` - Fix the number of threads for shared PUs and four failing tests
* :hpx-pr:`8655` - Wait for the launched tasks if hierarchical spawning fails
* :hpx-pr:`8649` - Check the count in all versions of wait_some
* :hpx-pr:`8648` - Release the thread mapper lock before enumeration callbacks
* :hpx-pr:`8647` - Synchronize when_some index publication
* :hpx-pr:`8644` - Prevent silent overflow in bulk scheduler shape handling
* :hpx-pr:`8631` - Check the worker index of pool-qualified thread counters
* :hpx-pr:`8629` - Fix equal reading past end of second range on sender policies
* :hpx-pr:`8626` - Detect the target architecture when cross-compiling
* :hpx-pr:`8624` - Check the sign-off of all commits of large pull requests
* :hpx-pr:`8620` - Keep a vcpkg cache per version of the runner image
* :hpx-pr:`8619` - Fix the initialization of unordered_map and partitioned_vector
* :hpx-pr:`8609` - algorithms: Fix out-of-bounds access in parallel nth_element on 1-element subranges
* :hpx-pr:`8608` - Honor work-stealing configuration in the local scheduler
* :hpx-pr:`8606` - Synchronize the state check in interval_timer::restart
* :hpx-pr:`8593` - Fill the vcpkg cache with the CMake the Windows workflows use
* :hpx-pr:`8585` - Bump github/codeql-action from 4.39.5 to 4.39.6
* :hpx-pr:`8579` - Support a std::forward_list of futures in when_all, when_any and when_some
* :hpx-pr:`8576` - Add scoped_background_timer.hpp to the thread_pools module header
* :hpx-pr:`8570` - Wait for a pool timer's running callbacks before its owner goes away
* :hpx-pr:`8561` - Allow installed HPX test configuration with default options
* :hpx-pr:`8557` - futures: fix overlapping construction in concurrent set_value
* :hpx-pr:`8555` - Own thread pool initialization values
* :hpx-pr:`8541` - Fix bulk after continues_on on thread_pool and parallel schedulers
* :hpx-pr:`8533` - Fix input consumption in bounded uninitialized transfers
* :hpx-pr:`8532` - Fix single-pass input handling in counted uninitialized transfers
* :hpx-pr:`8525` - Release limiting executor slots after rejected submission
* :hpx-pr:`8523` - Preserve references to projected includes keys
* :hpx-pr:`8522` - Dispatch forward-only shifts to the compatible implementation
* :hpx-pr:`8521` - Consume single-pass partial_sort_copy input once
* :hpx-pr:`8498` - Make adding to and writing a log message never throw
* :hpx-pr:`8495` - Fix HPX_IOSTREAM_WITH_WIDE_STREAMS handling
* :hpx-pr:`8493` - Count executed threads only after running their queue entry
* :hpx-pr:`8488` - Return a ready future from when_any if all ranges are empty
* :hpx-pr:`8486` - Keep the auto_chunk_size test chunk inside the range
* :hpx-pr:`8485` - Fix scan algorithms returning wrong results with auto_chunk_size
* :hpx-pr:`8482` - Fix thread-pool startup deadlock after partial OS worker creation failure
* :hpx-pr:`8465` - Allow the condition_variable2 minimal wait check 5 seconds of slack
* :hpx-pr:`8459` - synchronization: don't lose a wakeup in counting_semaphore::signal
* :hpx-pr:`8456` - Fix unseq reduce and transform_reduce for types larger than a lane
* :hpx-pr:`8455` - Fix the block size of the unseq binary transform_reduce
* :hpx-pr:`8454` - executors: Pass shape elements instead of positions for range shapes in thread_pool_scheduler bulk
* :hpx-pr:`8451` - Avoid downcasting a destroyed object in future_data_allocator::destroy
* :hpx-pr:`8438` - Exclude volatile iterators from datapar SIMD compatibility
* :hpx-pr:`8432` - Don't loop forever in the POSIX SIGSEGV handler on non-overflow faults
* :hpx-pr:`8417` - Return a ready future from when_any for an empty range
* :hpx-pr:`8416` - Fix reduce and transform_reduce of narrow integer types
* :hpx-pr:`8404` - Fix noexcept on concurrent container move assignment
* :hpx-pr:`8399` - Guard against division by zero in scheduled_thread_pool::get_scheduler_utilization()
* :hpx-pr:`8398` - Fix allocator construction in concurrent unordered containers
* :hpx-pr:`8397` - lcos_local: Release spinlock before fulfilling promises in channel and trigger
* :hpx-pr:`8390` - Fix concurrent_vector construction with stateful allocators
* :hpx-pr:`8389` - Fix PU IDs for NUMA-balanced worker placement
* :hpx-pr:`8387` - Initialize the stack watermark for fresh POSIX ucontext stacks
* :hpx-pr:`8385` - Implement hpx::compute::vector::resize
* :hpx-pr:`8381` - Fix ranges::replace and replace_copy with a projection
* :hpx-pr:`8376` - Apply hpx.default_scheduler_mode to the default pool
* :hpx-pr:`8372` - Fix starts_with for single-pass input iterators
* :hpx-pr:`8371` - threading: Fix deadlock and use-after-free in thread::get_future()
* :hpx-pr:`8361` - Fix ends_with constraints for single-pass iterators
* :hpx-pr:`8358` - Fix async_rw_mutex read() after readwrite() and dropped senders
* :hpx-pr:`8357` - synchronization: Wake queued upgraders in shared_mutex::unlock_upgrade()
* :hpx-pr:`8353` - Fix channel close compare-exchange
* :hpx-pr:`8345` - Fix pool_timer state races
* :hpx-pr:`8342` - Check ranges find_if, find_if_not and contains_subrange predicates against projected types
* :hpx-pr:`8336` - nth_element_range test: keep nth inside the range that ends before the last element
* :hpx-pr:`8331` - Don't bound how late a semaphore's timed wait returns in its tests
* :hpx-pr:`8329` - Deploy the documentation of tags and branches where it belongs
* :hpx-pr:`8318` - executors: Fix argument order and in-flight counting in limiting_executor bulk operations
* :hpx-pr:`8309` - Fix projected predicates in ranges find_last_if and find_last_if_not
* :hpx-pr:`8303` - async_combinators: Guard null shared state in wait_some and wait_any
* :hpx-pr:`8301` - Don't wait for threads nobody will run after a fatal error
* :hpx-pr:`8298` - Publish a timed suspension tag after the timer thread is created
* :hpx-pr:`8296` - Make the condition_variable test independent of timing
* :hpx-pr:`8292` - Give the workers time to steal in the work-requesting stealing tests
* :hpx-pr:`8288` - Use one alternate signal stack per OS thread for the coroutine SIGSEGV handler
* :hpx-pr:`8287` - executors: Forward arbitrary error types in thread_pool_continues_on_sender
* :hpx-pr:`8284` - async_combinators: Avoid moving out of shared_future state in split_future
* :hpx-pr:`8282` - Fix stale wakeups in non-HPX condition variable waits
* :hpx-pr:`8266` - Bump github/codeql-action from 4.39.4 to 4.39.5
* :hpx-pr:`8263` - Let traverse_pack visit the elements of a std::array
* :hpx-pr:`8261` - Fix stackoverflow test option
* :hpx-pr:`8250` - Accept a sentinel of a different type in the parallel ranges set operations
* :hpx-pr:`8246` - Recognize std::experimental fixed_size_simd packs as vector packs
* :hpx-pr:`8243` - Fix hpx::merge with std::move_iterator inputs
* :hpx-pr:`8238` - Return the end of the whole range from the parallel partial_sort
* :hpx-pr:`8230` - executors: Fix out-of-bounds region_data\_ access and worker placement in fork_join_executor
* :hpx-pr:`8228` - executors: Guard against sentinel worker index in thread_pool_scheduler_bulk
* :hpx-pr:`8226` - Let threadmanager::wait_for(stop_token, timeout) suspend as well
* :hpx-pr:`8222` - Bump lukka/get-cmake from 4.5.0 to 4.5.1
* :hpx-pr:`8219` - Make tests from the 2.0.1 review more robust, and fix error code trimming and supervision docs
* :hpx-pr:`8215` - Fix review findings in the bulk scheduler and the distributed runtime
* :hpx-pr:`8214` - Acquire the last worker's departure before checking that the pool stops
* :hpx-pr:`8213` - Fix review findings in segmented copy, transform, adjacent_difference, and find_first_of
* :hpx-pr:`8211` - Fix review findings in coroutines, contains, and segmented comparisons
* :hpx-pr:`8209` - Fix segmented binary transform_reduce across partition boundaries
* :hpx-pr:`8205` - Fix the random test data of the algorithm tests and honor --seed
* :hpx-pr:`8204` - Bump github/codeql-action from 4.39.3 to 4.39.4
* :hpx-pr:`8201` - Apply the predicate of ranges::remove_if and remove to the projected type
* :hpx-pr:`8197` - Fix two warnings that fail Clang builds with warnings as errors
* :hpx-pr:`8194` - Report parcelport failures at startup instead of terminating
* :hpx-pr:`8193` - execution: Drive run_loop in sync_wait_domain to prevent receiver scheduler deadlock
* :hpx-pr:`8189` - Let threadmanager::wait() and wait_for() suspend while other work exists
* :hpx-pr:`8185` - execution/executors: Forward get_env in bulk_receiver and executor_bulk_receiver
* :hpx-pr:`8184` - Use specialized id future state for colocation lookups
* :hpx-pr:`8181` - Fix deserializing a null smart pointer not clearing the target
* :hpx-pr:`8180` - Make the segmented dataflow lambdas that move their captures mutable
* :hpx-pr:`8178` - Fix copy_if, the scans and merge not compiling with guided_chunk_size
* :hpx-pr:`8177` - Fix Tracy fiber names of reused HPX threads
* :hpx-pr:`8172` - Fix serializing into archives with a binary filter
* :hpx-pr:`8171` - Support HPX::auto_wrap_main with clang targeting the MSVC ABI
* :hpx-pr:`8169` - Leave out the tests MSVC 19.52 doesn't compile in the VS2026 modules CI
* :hpx-pr:`8168` - algorithms: fix par_simd execution in parallel scan and add datapar benchmarks and tests
* :hpx-pr:`8164` - Fix cross-worker free-list race in shared-priority scheduler
* :hpx-pr:`8163` - Fix late condition variable notifications after timeout
* :hpx-pr:`8162` - Prevent pending boost from starving normal scheduler work
* :hpx-pr:`8160` - Let CI test jobs of modules builds use the MSVC toolset of the build job
* :hpx-pr:`8158` - Fix unreadable task names in Tracy with full thread descriptions
* :hpx-pr:`8153` - Stub out runtime_support::create_component only in device compilation
* :hpx-pr:`8151` - execution: Fix lvalue connect and set_stopped completion signature in when_all_vector
* :hpx-pr:`8149` - Send csv counter values to the right tracing plot
* :hpx-pr:`8148` - Don't pass the overloaded cudaMemcpyAsync to the CUDA executors by name
* :hpx-pr:`8147` - Let CI test jobs use a build archive made with another MSVC toolset
* :hpx-pr:`8145` - Format the MPI error messages
* :hpx-pr:`8144` - Keep objects alive while the output pointer tracker records their address
* :hpx-pr:`8143` - Fix lost terminate request in the thread_rescheduling test
* :hpx-pr:`8142` - Warm up the HIP runtime before hpx_main runs
* :hpx-pr:`8140` - Don't hang when a startup function throws
* :hpx-pr:`8139` - Retry a failed CI build one compile at a time
* :hpx-pr:`8136` - Fix policy-based segmented move across partition boundaries
* :hpx-pr:`8131` - compute_local: fix block_allocator deallocation byte size and max_size overflow
* :hpx-pr:`8130` - Accept a sentinel of a different type in ranges::contains and the two-range ranges::transform
* :hpx-pr:`8128` - Fix segmented copy across partition boundaries
* :hpx-pr:`8126` - Fix use after free of coroutine frames returning hpx::future
* :hpx-pr:`8125` - Fix segmented unary transform across partition boundaries
* :hpx-pr:`8123` - Fix parallel algorithms not compiling with guided_chunk_size
* :hpx-pr:`8121` - Build the C++20 modules CI with clang 23
* :hpx-pr:`8120` - build(deps): bump lukka/get-cmake from 4.4.5 to 4.5.0
* :hpx-pr:`8118` - Don't strand a thread created while the last worker leaves
* :hpx-pr:`8116` - Fix distributed bootstrap hangs on registration failures
* :hpx-pr:`8113` - Fix a run_loop future deadlock and an async_rw_mutex assertion
* :hpx-pr:`8112` - Fix TCP parcelport shutdown deadlocks
* :hpx-pr:`8111` - Check the local state again before evict_fenced() removes a self-joined peer
* :hpx-pr:`8110` - executors: combine caller and local chunk completion
* :hpx-pr:`8109` - Repeat the workrequesting_steal round until a task is stolen
* :hpx-pr:`8108` - Don't let a timer wake a thread after its suspension has ended
* :hpx-pr:`8107` - Fix use after scope in the algorithm_as_sender test
* :hpx-pr:`8101` - Fix the DCO check, bound the backfill queue wait, and fix legend labels and contracts examples [without the contracts examples]
* :hpx-pr:`8100` - Split the segmented merge regression test into five smaller tests
* :hpx-pr:`8097` - Fix size accounting and update_if of lru_cache, don't evict for failing local_cache inserts
* :hpx-pr:`8095` - Break ties between lru_entry access times
* :hpx-pr:`8094` - Measure condition variable wake time in its waiter
* :hpx-pr:`8093` - Keep swap_ranges test values distinct from sentinels
* :hpx-pr:`8092` - Fix runtime hang when a startup or pre-startup functions throw [startup functions only] (fixes #8070)
* :hpx-pr:`8087` - Fix sender support for loop algorithms [strided induction fix only]
* :hpx-pr:`8079` - Stop the parcelports before the distributed runtime is cleared
* :hpx-pr:`8078` - Destroy a pinned migratable component at its last unpin
* :hpx-pr:`8077` - Check the sign-offs of pull requests without passing the commits as input
* :hpx-pr:`8073` - Don't abort on parcels received after the worker threads have stopped
* :hpx-pr:`8072` - Keep the external build test binaries in their own directories
* :hpx-pr:`8069` - Keep iostreams output after shutdown on all paths, restore hpx::endl and hpx::flush
* :hpx-pr:`8068` - Keep hpx::cout output written after the runtime has stopped
* :hpx-pr:`8067` - Don't use the distributed runtime in parcel callbacks once it has stopped
* :hpx-pr:`8066` - Shard the C++20 modules workflows for Windows and Linux
* :hpx-pr:`8065` - Don't drop set operation results for chunk sizes larger than one
* :hpx-pr:`8063` - Return shared_future from get_return_object of shared_future coroutines
* :hpx-pr:`8062` - Keep the child thread alive while checking it after running it directly
* :hpx-pr:`8061` - Work around MSVC problems with C++20 modules and enable module builds for MSVC 19.44 and newer
* :hpx-pr:`8059` - Register components built with C++20 modules under their own name
* :hpx-pr:`8058` - Run the Linux hwloc fetch workflow in the build_env container
* :hpx-pr:`8057` - Fix a livelock in the freelist test
* :hpx-pr:`8056` - Exclude command_line_handling from the C++20 modules CI for now
* :hpx-pr:`8055` - collectives: keep a request for a later generation instead of waiting for it
* :hpx-pr:`8054` - Build and run only the examples in the macOS fetch workflows
* :hpx-pr:`8053` - Build and test macOS Debug in shards
* :hpx-pr:`8052` - Add a reusable workflow for the sharded build and test scheme
* :hpx-pr:`8051` - Make the sharded CI build steps portable to macOS and Windows
* :hpx-pr:`8050` - collectives: detach the global barrier after all shutdown functions
* :hpx-pr:`8047` - Fix the C++20 modules CI and compile more tests with modules on Clang
* :hpx-pr:`8045` - collectives: apply the unresolved communicator fix to all collectives
* :hpx-pr:`8044` - Keep Tracy plot names alive for the whole run
* :hpx-pr:`8042` - Fix hpx::util::format not rejecting a replacement field without a closing brace
* :hpx-pr:`8040` - Fix parse_sed_expression throwing when the search part is not closed
* :hpx-pr:`8031` - Bump github/codeql-action from 4.39.2 to 4.39.3
* :hpx-pr:`8027` - Don't let evict_fenced() remove a peer that came back with a new epoch
* :hpx-pr:`8026` - Construct reinitializable_static in the host pass of nvcc
* :hpx-pr:`8024` - Check the thread count again after suspending all workers
* :hpx-pr:`8023` - execution: Type-erase non-exception errors in sender_future bridge
* :hpx-pr:`8021` - Add missing runs to the performance history from every master build
* :hpx-pr:`8016` - Read the thread queue counters in a race-free order
* :hpx-pr:`8015` - Fix intermittent failure of supervision_await_terminal on remote localities
* :hpx-pr:`8014` - Don't invoke the callable again when a packaged_task is called twice
* :hpx-pr:`8012` - Fix regex_from_pattern reading past the end on a trailing '['
* :hpx-pr:`8010` - collectives: fix barrier deadlock on an unresolved communicator
* :hpx-pr:`8009` - Preserve options after a missing queuing value
* :hpx-pr:`8008` - Fix PU lookup and steal mask race in local schedulers
* :hpx-pr:`8007` - Fix warnings when building docs
* :hpx-pr:`8006` - Suppress use-after-move warning in stop_token test
* :hpx-pr:`8004` - Accept a sentinel of a different type in several ranges algorithms
* :hpx-pr:`8002` - Bump github/codeql-action from 4.39.1 to 4.39.2
* :hpx-pr:`8000` - Fix segmented binary transform across partition boundaries
* :hpx-pr:`7998` - execution: Fix critical lifecycle and race conditions in when_all_vector
* :hpx-pr:`7996` - Fix stop_source assignment leaking the old stop state's source count
* :hpx-pr:`7993` - Keep the legends of the performance history graphs within the README width
* :hpx-pr:`7992` - Restrict permissions and credentials of the Check Formatting workflow
* :hpx-pr:`7991` - Make HPX compliant with the REUSE specification
* :hpx-pr:`7989` - tests: add regression tests for partial_sort early return
* :hpx-pr:`7987` - Don't deadlock in the SIGSEGV and termination handlers on POSIX systems
* :hpx-pr:`7986` - Destroy the iterators of the async pack traversal before its frame completes
* :hpx-pr:`7985` - Let performance tests choose their warmup, use 2 steps in the scheduler latency report
* :hpx-pr:`7984` - Mark the releases on the performance history graphs
* :hpx-pr:`7982` - Support unsized sentinels in make_heap
* :hpx-pr:`7981` - Fix partial_sort's sorted-prefix fast path
* :hpx-pr:`7979` - Bump dawidd6/action-download-artifact from 27 to 28
* :hpx-pr:`7976` - Don't make processing_units_count of num_cores and task_size_chunk_size noexcept
* :hpx-pr:`7975` - Bump lukka/get-cmake from 4.4.4 to 4.4.5
* :hpx-pr:`7974` - Fix building and running HPX with CUDA on Windows
* :hpx-pr:`7972` - Clear std::list and std::deque when loading an empty archive
* :hpx-pr:`7970` - Fix reduce_by_key ignoring the comparator for the last key
* :hpx-pr:`7965` - parcelset: report rescheduled put_parcel failures through the write handler
* :hpx-pr:`7963` - Handle spawn failures in the index-queue bulk executors
* :hpx-pr:`7961` - Make hpx::ranges::is_partitioned support distinct C++20 sentinels
* :hpx-pr:`7959` - Don't install the source paths and empty directories of fetched dependencies
* :hpx-pr:`7958` - Include <ios> where std::streamsize is used
* :hpx-pr:`7952` - Fix deadlock when non-HPX threads perform timed waits on HPX futures
* :hpx-pr:`7951` - Make hpx::unwrap SFINAE-friendly for nested containers without futures
* :hpx-pr:`7941` - Fix the input iterators returned by sequential ranges::transform and set_intersection
* :hpx-pr:`7934` - Fix reducing algorithms with auto_chunk_size and parallel_executor
* :hpx-pr:`7933` - Fix parallel set operations returning the wrong result iterators
* :hpx-pr:`7930` - Fix the heap fallback of partial_sort and nth_element
* :hpx-pr:`7922` - Evict peers fenced by failure detection from the registry
* :hpx-pr:`7914` - Return last as the input iterator from reverse_copy and rotate_copy
* :hpx-pr:`7910` - Fix hpx::make_heap for power-of-two sized ranges
* :hpx-pr:`7907` - Fix uncatchable std::terminate and dropped continuations in async_rw_mutex
* :hpx-pr:`7902` - synchronization: return pred() when condition_variable_any wait observes stop
* :hpx-pr:`7891` - Fix state machine race and deadlock in run_loop
* :hpx-pr:`7882` - Fix segmented adjacent_difference across partition boundaries
* :hpx-pr:`7880` - Fix any_of returning true for an empty range with parallel policies
* :hpx-pr:`7877` - Fix startup header redefinition with C++ modules
* :hpx-pr:`7871` - Fix includes returning true for a run of equal elements not in the first range
* :hpx-pr:`7869` - algorithms: do not require \*first convertible to T in parallel reduce
* :hpx-pr:`7862` - algorithms: bind core count onto scheduler in rotate
* :hpx-pr:`7852` - Fix unsynchronized move-assignment in concurrent unordered containers
* :hpx-pr:`7844` - algorithms: do not skip leading elements of the second range in parallel set operations
* :hpx-pr:`7815` - fix: handle segmented comparison alignment
* :hpx-pr:`7812` - Fix scheduler mode setters mapping of PU masks across pools
* :hpx-pr:`7808` - Fix unconditional std::terminate in run_loop destructor (#7806)
* :hpx-pr:`7798` - Fix stop_callback destructor not waiting on another non-HPX thread
* :hpx-pr:`7795` - Stop dereferencing a null pointer in lambda_to_action
