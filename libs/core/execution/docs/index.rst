..
    Copyright (c) 2019 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_execution:

=========
execution
=========

This library implements executors and execution policies for use with parallel
algorithms and other facilities related to managing the execution of tasks.

See the :ref:`API reference <modules_execution_api>` of the module for more
details.

.. _policy_traits:

Describing execution policies with ``policy_traits``
====================================================

``hpx::execution::policy_traits<Policy>`` reports the properties of an
execution policy: ``is_policy``, ``is_rebound``, ``is_parallel``,
``is_sequenced``, ``is_unsequenced``, ``is_async`` and ``is_vectorpack``. With
datapar enabled it also reports ``num_lanes``. The ``is_*_execution_policy``
traits are defined in terms of it.

A policy can provide these properties in either of two ways.

* Declare ``static constexpr bool`` members with these names on the policy
  type. Declare only the true ones; missing members are ``false``.
* Specialize ``policy_traits<Policy>`` for a type you cannot modify, deriving
  from ``hpx::execution::detail::policy_traits_default``.

.. code-block:: c++

   struct my_policy
   {
       static constexpr bool is_policy = true;
       static constexpr bool is_parallel = true;
   };

   static_assert(hpx::execution::policy_traits<my_policy>::is_parallel);
   static_assert(!hpx::execution::policy_traits<my_policy>::is_async);

Fixed-size SIMD policies (for example ``simd_fixed_size<N>``) set
``num_lanes = N``. A value of ``0`` selects the native pack width.

.. _policy_datapar_backend:

Choosing the datapar backend of an execution policy
===================================================

With datapar enabled, an execution policy runs its vector kernels on a datapar
backend. Each backend has a tag, ``hpx::execution::datapar_backend::eve``,
``std_simd``, ``std_experimental_simd``, ``sve``, ``rvv`` or ``emulate``; only
the tags of the backends a build enables exist.
``hpx::parallel::traits::policy_datapar_backend_t<Policy>`` names the backend
of a policy, the first that applies:

* the tag passed to ``with()``: the tags are executor parameters, so
  ``par_simd.with(datapar_backend::eve)`` chooses EVE, and they combine with
  other parameters, joined (``par_simd.with(datapar_backend::eve,
  num_cores(4))``) or rebound onto the policy's parameters
  (``rebind_executor_parameters(policy.parameters(), datapar_backend::eve)``);
* the backend the policy's executor declares, a member type
  ``datapar_backend`` (an executor whose work runs on other hardware);
* the configured backend (``HPX_WITH_DATAPAR_BACKEND``).

The backend is part of the policy type: the mappings of a policy (to its task
version, ``to_simd``, ``to_non_simd`` and the others) keep it. On the policies
other than the vectorpack ones (``seq``, ``par``, ...) it decides whether the
algorithms may take their vector kernels: only where the backend's pack
operations are fast
(``datapar_backend_traits<Backend>::has_fast_pack_operations``), and only for
the operations, iterators and value types an algorithm has a kernel for.

The algorithms use the packs of the policy's backend
(``hpx::parallel::traits::policy_datapar_packs_t<Policy>``), in their loops as
well as in the kernels of the individual algorithms, such as the searches,
reductions and sorts. Which value types and iterators they can use packs for is
the backend's decision, too.

A backend from outside HPX gives its tag a specialization of
``hpx::parallel::traits::is_datapar_backend``, of
``hpx::parallel::traits::datapar_backend_traits`` and of
``hpx::parallel::traits::backend_vector_pack_type``, which names its packs.
