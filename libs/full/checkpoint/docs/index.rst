..
    Copyright (c) 2019-2026 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_checkpoint:

==========
checkpoint
==========

A common need of users is to periodically backup an application. This practice
provides resiliency and potential restart points in code. |hpx| utilizes the
concept of a ``checkpoint`` to support this use case.

Found in ``hpx/util/checkpoint.hpp``, ``checkpoint``\ s are defined as objects
that hold a serialized version of an object or set of objects at a particular
moment in time. This representation can be stored in memory for later use or it
can be written to disk for storage and/or recovery at a later point. In order to
create and fill this object with data, users must use a function called
``save_checkpoint``. In code the function looks like this::

    hpx::future<hpx::util::checkpoint> hpx::util::save_checkpoint(a, b, c, ...);

``save_checkpoint`` takes arbitrary data containers, such as ``int``,
``double``, ``float``, ``vector``, and ``future``, and serializes them into a
newly created ``checkpoint`` object. This function returns a ``future`` to a
``checkpoint`` containing the data. Here's an example of a simple use case::

    using hpx::util::checkpoint;
    using hpx::util::save_checkpoint;

    std::vector<int> vec{1,2,3,4,5};
    hpx::future<checkpoint> save_checkpoint(vec);

Once the future is ready, the checkpoint object will contain the ``vector``
``vec`` and its five elements.

``prepare_checkpoint`` takes arbitrary data containers (same as for
``save_checkpoint``), , such as ``int``,
``double``, ``float``, ``vector``, and ``future``, and calculates the necessary
buffer space for the checkpoint that would be created if ``save_checkpoint``
was called with the same arguments. This function returns a ``future`` to a
``checkpoint`` that is appropriately initialized. Here's an example of a
simple use case::

    using hpx::util::checkpoint;
    using hpx::util::prepare_checkpoint;

    std::vector<int> vec{1,2,3,4,5};
    hpx::future<checkpoint> prepare_checkpoint(vec);

Once the future is ready, the checkpoint object will be initialized with an
appropriately sized internal buffer.

It is also possible to modify the launch policy used by ``save_checkpoint``.
This is accomplished by passing a launch policy as the first argument. It is
important to note that passing ``hpx::launch::sync`` will cause
``save_checkpoint`` to return a ``checkpoint`` instead of a ``future`` to a
``checkpoint``. All other policies passed to ``save_checkpoint`` will return a
``future`` to a ``checkpoint``.

Sometimes ``checkpoint`` s must be declared before they are used.
``save_checkpoint`` allows users to move pre-created ``checkpoint`` s into the
function as long as they are the first container passing into the function (In
the case where a launch policy is used, the ``checkpoint`` will immediately
follow the launch policy). An example of these features can be found below:

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint.cpp
   :language: c++
   :start-after: //[check_test_1
   :end-before: //]

Once users can create ``checkpoint``\ s they must now be able to restore the
objects they contain into memory. This is accomplished by the function
``restore_checkpoint``. This function takes a ``checkpoint`` and fills its data
into the containers it is provided. It is important to remember that the
containers must be ordered in the same way they were placed into the
``checkpoint``. For clarity see the example below:

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint.cpp
   :language: c++
   :start-after: //[check_test_2
   :end-before: //]

The core utility of ``checkpoint`` is in its ability to make certain data
persistent. Often, this means that the data needs to be stored in an object,
such as a file, for later use. |hpx| has two solutions for these issues: stream
operator overloads and access iterators.

|hpx| contains two stream overloads, ``operator<<`` and ``operator>>``, to stream
data out of and into ``checkpoint``. Here is an example of the overloads in
use below:

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint.cpp
   :language: c++
   :start-after: //[check_test_3
   :end-before: //]

This is the primary way to move data into and out of a ``checkpoint``. It is
important to note, however, that users should be cautious when using a stream
operator to load data and another function to remove it (or vice versa). Both
``operator<<`` and ``operator>>`` rely on a ``.write()`` and a ``.read()``
function respectively. In order to know how much data to read from the
``std::istream``, the ``operator<<`` will write the size of the ``checkpoint``
before writing the ``checkpoint`` data. Correspondingly, the ``operator>>`` will
read the size of the stored data before reading the data into a new instance of
``checkpoint``. As long as the user employs the ``operator<<`` and
``operator>>`` to stream the data, this detail can be ignored.

.. important::

   Be careful when mixing ``operator<<`` and ``operator>>`` with other
   facilities to read and write to a ``checkpoint``. ``operator<<`` writes an
   extra variable, and ``operator>>`` reads this variable back separately. Used
   together the user will not encounter any issues and can safely ignore this
   detail.

Users may also move the data into and out of a ``checkpoint`` using the exposed
``.begin()`` and ``.end()`` iterators. An example of this use case is
illustrated below.

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint.cpp
   :language: c++
   :start-after: //[check_test_4
   :end-before: //]

Checkpointing components
------------------------

``save_checkpoint`` and ``restore_checkpoint`` are also able to store components
inside ``checkpoint``\ s. This can be done in one of two ways. First a client of
the component can be passed to ``save_checkpoint``. When the user wishes to
resurrect the component she can pass a client instance to
``restore_checkpoint``.

This technique is demonstrated below:

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint_component.cpp
   :language: c++
   :start-after: //[client_example
   :end-before: //]

The second way a user can save a component is by passing a ``shared_ptr`` to the
component to ``save_checkpoint``. This component can be resurrected by creating
a new instance of the component type and passing a ``shared_ptr`` to the new
instance to ``restore_checkpoint``.

This technique is demonstrated below:

.. literalinclude:: ../../../../../libs/full/checkpoint/tests/unit/checkpoint_component.cpp
   :language: c++
   :start-after: //[shared_ptr_example
   :end-before: //]

Components on other localities
------------------------------

A client can be passed to ``save_checkpoint`` on any locality. The state of
its component is taken on the locality where the component lives, as
``hpx::get_ptr`` can resolve it only there, and sent back if that is another
locality. This needs the component to be default constructible and
serializable. ``restore_checkpoint`` creates the component on the locality it
is called on. If the state of a client's component can't be taken,
``save_checkpoint`` fails.

To write the checkpoint of a component where it lives, without its bytes
traveling, use ``hpx::util::save_checkpoint_to_file``. It takes the checkpoint
on the component's locality and writes it to a file there.
``hpx::util::restore_checkpoint_from_file`` reads such a file on a given
locality and creates the component there::

    // written on the locality where the component of c lives
    hpx::util::save_checkpoint_to_file(c, "data.ckp").get();

    // read on the locality `where`, the component is created there
    data_client d =
        hpx::util::restore_checkpoint_from_file<data_client>(where, "data.ckp")
            .get();

A path that isn't absolute is relative to the working directory of the
locality that writes or reads the file. A file that can't be written or read
is reported as ``hpx::error::filesystem_error``. The file is written with
``operator<<`` of ``checkpoint``, so ``operator>>`` reads it as well.

Customizing what is saved for a component
-----------------------------------------

What ``save_checkpoint`` writes for a client and how ``restore_checkpoint``
creates the component again are customization points:
``hpx::util::save_component_state(client)`` returns a future of what is
written, by default a ``shared_ptr`` to the component (see above), and
``hpx::util::restore_component_state(std::type_identity<Client>, state,
where)`` creates the component on the given locality from it and returns a
client of it. A component customizes both together, as ``tag_invoke``
overloads for its client type::

    struct my_client
      : hpx::components::client_base<my_client, my_server>
    {
        // ...

    private:
        // what is saved, wherever save_checkpoint is called
        friend hpx::future<my_state> tag_invoke(
            hpx::util::save_component_state_t, my_client const& c);

        // creates the component on `where` from what was saved
        friend my_client tag_invoke(hpx::util::restore_component_state_t,
            std::type_identity<my_client>, my_state&& state,
            hpx::id_type const& where);
    };

``save_component_state`` has to return the same wherever it is called, so
that the checkpoint is the same. ``save_checkpoint_to_file`` and
``restore_checkpoint_from_file`` use the customization as well.

Checkpointing a component storage
---------------------------------

A ``hpx::components::component_storage`` holds components that were moved
into it with ``hpx::components::migrate_to_storage``. It customizes the above:
its checkpoint is taken on its locality, and holds the components it stores
and the living components they refer to (those go on living). Only
migratable components with a serialization function are saved.

Restoring creates a new storage that holds the saved components, none of them
with an id yet. ``bind_restored`` gives each of them a new id and replaces the
ids in their data, so they refer to each other as the saved ones did. It
returns a ``restored_ids``: ``find(saved)`` gives the new id of the component
saved under the given id, and iterating over it gives all of them. Anything
else the components refer to has to be given its id in this run, except the
console and the localities that have an explicit name: a saved reference to a
locality started with ``hpx.locality_name`` (e.g.
``--hpx:ini=hpx.locality_name=model``) stands for the locality with that name
in this run, and the console for the console of this run. ``bind_restored``
takes a ``restored_ids`` as well, filled with ``add(saved, now)``, which wins
over a name. Without a name, a saved reference to locality 1 can be given, for
example, the id of locality 1 of this run::

    hpx::components::server::restored_ids translations;
    translations.add(hpx::naming::get_id_from_locality_id(1),
        hpx::find_all_localities()[1]);
    auto ids = restored.bind_restored(translations).get();

The components can then be created again with
``hpx::components::migrate_from_storage``. Without a template argument, it
re-creates a component with the type the storage has recorded for it, so the
code restoring a checkpoint doesn't need to know the types of the components in
it; the module of the type has to be loaded on the target locality. A
checkpoint can be restored by another run of the application as well.

The example below saves a storage on another locality to a file there:

.. literalinclude:: ../../../../../components/component_storage/examples/checkpoint_storage.cpp
   :language: c++
   :start-after: //[checkpoint_storage_save
   :end-before: //]

and restores it from that file:

.. literalinclude:: ../../../../../components/component_storage/examples/checkpoint_storage.cpp
   :language: c++
   :start-after: //[checkpoint_storage_restore
   :end-before: //]

Several storages whose components refer to each other are restored together
with the free function ``hpx::components::bind_restored(storages,
translations)``.
