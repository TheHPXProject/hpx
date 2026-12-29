// Copyright (c) 2018 Adrian Serio
// Copyright (c) 2018-2026 Hartmut Kaiser
//
// SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// This header defines the save_checkpoint and restore_checkpoint functions.
/// These functions are designed to help HPX application developer's checkpoint
/// their applications. Save_checkpoint serializes one or more objects and saves
/// them as a byte stream. Restore_checkpoint converts the byte stream back into
/// instances of the objects.

/// \file hpx/checkpoint/checkpoint.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/checkpoint_base.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/runtime_components.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/tag_invoke.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <iosfwd>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    // Forward declarations
    HPX_CXX_EXPORT class checkpoint;

    ///////////////////////////////////////////////////////////////////////////
    /// Operator<< Overload
    ///
    /// \param ost           Output stream to write to.
    ///
    /// \param ckp           Checkpoint to copy from.
    ///
    /// This overload is the main way to write data from a checkpoint to an
    /// object such as a file. Inside the function, the size of the checkpoint
    /// will be written to the stream before the checkpoint's data. The
    /// operator>> overload uses this to read the correct number of bytes. Be
    /// mindful of this additional write and read when you use different
    /// facilities to write out or read in data to a checkpoint!
    ///
    /// \returns Operator<< returns the ostream object.
    ///
    HPX_CXX_EXPORT HPX_EXPORT std::ostream& operator<<(
        std::ostream& ost, checkpoint const& ckp);

    ///////////////////////////////////////////////////////////////////////////
    /// Operator>> Overload
    ///
    /// \param ist           Input stream to write from.
    ///
    /// \param ckp           Checkpoint to write to.
    ///
    /// This overload is the main way to read in data from an object such as a
    /// file to a checkpoint. It is important to note that inside the function,
    /// the first variable to be read is the size of the checkpoint. This size
    /// variable is written to the stream before the checkpoint's data in the
    /// operator<< overload. Be mindful of this additional read and write when
    /// you use different facilities to read in or write out data from a
    /// checkpoint!
    ///
    /// \returns Operator>> returns the ostream object.
    ///
    HPX_CXX_EXPORT HPX_EXPORT std::istream& operator>>(
        std::istream& ist, checkpoint& ckp);

    namespace detail {

        template <typename... Args>
        struct save_funct_obj;
        struct prepare_checkpoint;
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Checkpoint Object
    ///
    /// Checkpoint is the container object which is produced by save_checkpoint
    /// and is consumed by a restore_checkpoint. A checkpoint may be moved into
    /// the save_checkpoint object to write the byte stream to the pre-created
    /// checkpoint object.
    ///
    /// Checkpoints are able to store all containers which are serializable
    /// including components.
    HPX_CXX_EXPORT class checkpoint
    {
    private:
        std::vector<char> data_;

        friend HPX_EXPORT std::ostream& operator<<(
            std::ostream& ost, checkpoint const& ckp);
        friend HPX_EXPORT std::istream& operator>>(
            std::istream& ist, checkpoint& ckp);

        // Serialization Definition
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive& arch, unsigned int const /* version */)
        {
            // clang-format off
            arch & data_;
            // clang-format on
        }

        template <typename... Args>
        friend struct detail::save_funct_obj;
        friend struct detail::prepare_checkpoint;

        template <typename T, typename... Ts>
        friend void restore_checkpoint(checkpoint const& c, T& t, Ts&... ts);

    public:
        checkpoint() = default;
        ~checkpoint() = default;

        checkpoint(checkpoint const& c) = default;
        checkpoint(checkpoint&& c) noexcept = default;

        // Other Constructors
        explicit checkpoint(std::vector<char> const& vec)
          : data_(vec)
        {
        }

        explicit checkpoint(std::vector<char>&& vec) noexcept
          : data_(HPX_MOVE(vec))
        {
        }

        // Overloads
        checkpoint& operator=(checkpoint const& c) = default;
        checkpoint& operator=(checkpoint&& c) noexcept = default;

        friend bool operator==(
            checkpoint const& lhs, checkpoint const& rhs) noexcept
        {
            return lhs.data_ == rhs.data_;
        }
        friend bool operator!=(
            checkpoint const& lhs, checkpoint const& rhs) noexcept
        {
            return !(lhs == rhs);
        }

        // Iterators
        //  expose iterators to access data held by checkpoint
        using const_iterator = std::vector<char>::const_iterator;

        const_iterator begin() const noexcept
        {
            return data_.begin();
        }
        const_iterator end() const noexcept
        {
            return data_.end();
        }

        // Functions
        std::size_t size() const noexcept
        {
            return data_.size();
        }

        char* data() noexcept
        {
            return data_.data();
        }
        char const* data() const noexcept
        {
            return data_.data();
        }
    };

    namespace detail {

        // Runs on the locality where the component lives, the only one where
        // get_ptr can resolve it. Locally the caller gets the pinned instance
        // itself; remotely the reply carries a copy of the component's state
        // (taken while it is pinned), which is then saved like a local one.
        HPX_CXX_EXPORT template <typename Component>
        std::shared_ptr<Component> get_component_state(hpx::id_type const& id)
        {
            return hpx::get_ptr<Component>(hpx::launch::sync, id);
        }

        // Not registered explicitly, like copy_component_action: both sides
        // instantiate it for the same component type
        HPX_CXX_EXPORT template <typename Component>
        struct get_component_state_action
          : hpx::actions::action<std::shared_ptr<Component> (*)(
                                     hpx::id_type const&),
                &get_component_state<Component>,
                get_component_state_action<Component>>
        {
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Customization points for the components that save_checkpoint and
    /// restore_checkpoint are given clients of.
    ///
    /// save_component_state(client) returns a future of what is written to
    /// the checkpoint for the component. By default this is a shared_ptr to
    /// the component, obtained on the locality where it lives: from another
    /// locality it holds a copy of the component's state, which needs the
    /// component to be default constructible and serializable. A component
    /// that has to be saved differently returns something else, e.g. the
    /// result of an action of its own. It has to do so wherever it is
    /// called, so that the checkpoint is the same.
    ///
    /// restore_component_state(std::type_identity<Client>, state, where)
    /// creates the component from what save_component_state has returned
    /// (the value of its future) on the given locality, and returns a client
    /// of it. By default this creates a copy of the de-serialized component.
    ///
    /// A component customizes both together, as tag_invoke overloads for its
    /// client type that ADL finds.
    HPX_CXX_EXPORT inline constexpr struct save_component_state_t final
      : hpx::functional::detail::tag_fallback<save_component_state_t>
    {
    private:
        template <typename Client>
            requires(hpx::traits::is_client_v<Client>)
        friend hpx::future<
            std::shared_ptr<typename Client::server_component_type>>
        tag_fallback_invoke(save_component_state_t, Client const& c)
        {
            // get_ptr works only where the component lives, so it is called
            // there (a local call doesn't leave this locality)
            using action_type = detail::get_component_state_action<
                typename Client::server_component_type>;
            return hpx::detail::async_colocated_impl<action_type, false>(
                c.get_id(), c.get_id());
        }
    } save_component_state{};

    HPX_CXX_EXPORT inline constexpr struct restore_component_state_t final
      : hpx::functional::detail::tag_fallback<restore_component_state_t>
    {
    private:
        template <typename Client>
            requires(hpx::traits::is_client_v<Client>)
        friend Client tag_fallback_invoke(restore_component_state_t,
            std::type_identity<Client>,
            std::shared_ptr<typename Client::server_component_type>&& state,
            hpx::id_type const& where)
        {
            // The client refers to the new instance. It is created from the
            // future: a client's constructor taking an id_type may mean
            // something else (e.g. component_storage's creates a new instance
            // on the given locality).
            return Client(hpx::new_<typename Client::server_component_type>(
                where, HPX_MOVE(*state)));
        }
    } restore_component_state{};

    namespace detail {

        // What save_component_state returns for the given client type, as it
        // is written to the checkpoint: a future of the state
        HPX_CXX_EXPORT template <typename Client>
        using component_state_future_t =
            decltype(save_component_state(std::declval<Client const&>()));
    }    // namespace detail

    // Function objects for save_checkpoint
    namespace detail {

        // Properly handle non clients
        template <typename T>
            requires(!hpx::traits::is_client_v<std::decay_t<T>>)
        constexpr T&& prepare_client(T&& t) noexcept
        {
            return HPX_FORWARD(T, t);
        }

        // Clients of components: what the component customizes (see
        // save_component_state), a shared_ptr to it by default
        template <typename Client, typename Server, typename Data>
        component_state_future_t<Client> prepare_client(
            hpx::components::client_base<Client, Server, Data> const& c)
        {
            return save_component_state(static_cast<Client const&>(c));
        }

        // Rethrows the exception of the future that stands for the state of
        // a client's component (see save_component_state): saving fails then,
        // instead of writing the exception to the checkpoint. Other futures
        // are saved as they are, also with an exception.
        template <typename Arg, typename T>
        void rethrow_if_component_failed(T const& t)
        {
            if constexpr (hpx::traits::is_client_v<std::decay_t<Arg>>)
            {
                if (t.has_exception())
                {
                    std::rethrow_exception(t.get_exception_ptr());
                }
            }
        }

        // Args are the arguments of save_checkpoint, what is saved are those
        // after prepare_client
        template <typename... Args>
        struct save_funct_obj
        {
            template <typename... Ts>
            checkpoint operator()(checkpoint&& c, Ts&&... ts) const
            {
                (rethrow_if_component_failed<Args>(ts), ...);
                hpx::util::save_checkpoint_data(
                    c.data_, HPX_FORWARD(Ts, ts)...);
                return HPX_MOVE(c);
            }
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a checkpoint
    ///                      object.
    ///
    /// \tparam U            This parameter is used to make sure that T
    ///                      is not a launch policy or a checkpoint. This forces
    ///                      the compiler to choose the correct overload.
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were inserted
    ///                      into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish to
    /// store and returns a future to a checkpoint object. This function can
    /// also store a component either by passing a shared_ptr to the component
    /// or by passing a component's client instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most notably,
    /// if a sync policy is used save_checkpoint will simply return a checkpoint
    /// object.
    ///
    /// \returns Save_checkpoint returns a future to a checkpoint with one
    ///          exception: if you pass hpx::launch::sync as the first argument.
    ///          In this case save_checkpoint will simply return a checkpoint.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!hpx::traits::is_launch_policy_v<T> &&
            !std::is_same_v<std::decay_t<T>, checkpoint>)
    hpx::future<checkpoint> save_checkpoint(T&& t, Ts&&... ts)
    {
        return hpx::dataflow(detail::save_funct_obj<T, Ts...>{}, checkpoint{},
            detail::prepare_client(HPX_FORWARD(T, t)),
            detail::prepare_client(HPX_FORWARD(Ts, ts))...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> save_checkpoint()
    {
        return hpx::make_ready_future(checkpoint{});
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint - Take a pre-initialized checkpoint
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a checkpoint
    ///                      object.
    ///
    /// \param c             Takes a pre-initialized checkpoint to copy
    ///                      data into.
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were inserted
    ///                      into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish to
    /// store and returns a future to a checkpoint object. This function can
    /// also store a component either by passing a shared_ptr to the component
    /// or by passing a component's client instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most notably,
    /// if a sync policy is used save_checkpoint will simply return a checkpoint
    /// object.
    ///
    /// \returns Save_checkpoint returns a future to a checkpoint with one
    ///          exception: if you pass hpx::launch::sync as the first argument.
    ///          In this case save_checkpoint will simply return a checkpoint.
    ///
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    hpx::future<checkpoint> save_checkpoint(checkpoint&& c, T&& t, Ts&&... ts)
    {
        return hpx::dataflow(detail::save_funct_obj<T, Ts...>{}, HPX_MOVE(c),
            detail::prepare_client(HPX_FORWARD(T, t)),
            detail::prepare_client(HPX_FORWARD(Ts, ts))...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> save_checkpoint(
        checkpoint&& c)
    {
        return hpx::make_ready_future(HPX_MOVE(c));
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint - Policy overload
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a
    ///                      checkpoint object.
    ///
    /// \param p             Takes an HPX launch policy. Allows the user
    ///                      to change the way the function is launched
    ///                      i.e. async, sync, etc.
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were
    ///                      inserted into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish
    /// to store and returns a future to a checkpoint object.
    /// This function can also store a component either by passing a
    /// shared_ptr to the component or by passing a component's client
    /// instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most
    /// notably, if a sync policy is used save_checkpoint will simply return a
    /// checkpoint object.
    ///
    /// \returns Save_checkpoint returns a future to a checkpoint with one
    ///          exception: if you pass hpx::launch::sync as the first
    ///          argument. In this case save_checkpoint will simply return
    ///          a checkpoint.
    ///
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!std::is_same_v<std::decay_t<T>, checkpoint>)
    hpx::future<checkpoint> save_checkpoint(hpx::launch p, T&& t, Ts&&... ts)
    {
        return hpx::dataflow(p, detail::save_funct_obj<T, Ts...>{},
            checkpoint{}, detail::prepare_client(HPX_FORWARD(T, t)),
            detail::prepare_client(HPX_FORWARD(Ts, ts))...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> save_checkpoint(hpx::launch)
    {
        return hpx::make_ready_future(checkpoint{});
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint - Policy overload & pre-initialized checkpoint
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a checkpoint
    ///                      object.
    ///
    /// \param p             Takes an HPX launch policy. Allows the user
    ///                      to change the way the function is launched i.e.
    ///                      async, sync, etc.
    ///
    /// \param c             Takes a pre-initialized checkpoint to copy
    ///                      data into.
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were inserted
    ///                      into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish to
    /// store and returns a future to a checkpoint object. This function can
    /// also store a component either by passing a shared_ptr to the component
    /// or by passing a component's client instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most notably,
    /// if a sync policy is used save_checkpoint will simply return a checkpoint
    /// object.
    ///
    /// \returns Save_checkpoint returns a future to a checkpoint with one
    ///          exception: if you pass hpx::launch::sync as the first argument.
    ///          In this case save_checkpoint will simply return a checkpoint.
    ///
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    hpx::future<checkpoint> save_checkpoint(
        hpx::launch p, checkpoint&& c, T&& t, Ts&&... ts)
    {
        return hpx::dataflow(p, detail::save_funct_obj<T, Ts...>{}, HPX_MOVE(c),
            detail::prepare_client(HPX_FORWARD(T, t)),
            detail::prepare_client(HPX_FORWARD(Ts, ts))...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> save_checkpoint(
        hpx::launch, checkpoint&& c)
    {
        return hpx::make_ready_future(HPX_MOVE(c));
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint - Sync_policy overload
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a
    ///                      checkpoint object.
    ///
    /// \tparam U            This parameter is used to make sure that T
    ///                      is not a checkpoint. This forces the compiler
    ///                      to choose the correct overload.
    ///
    /// \param sync_p        hpx::launch::sync_policy
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were
    ///                      inserted into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish
    /// to store and returns a future to a checkpoint object.
    /// This function can also store a component either by passing a
    /// shared_ptr to the component or by passing a component's client
    /// instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most
    /// notably, if a sync policy is used save_checkpoint will simply return a
    /// checkpoint object.
    ///
    /// \returns Save_checkpoint which is passed hpx::launch::sync_policy
    ///          will return a checkpoint which contains the serialized
    ///          values checkpoint.
    ///
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!std::is_same_v<std::decay_t<T>, checkpoint>)
    checkpoint save_checkpoint(
        hpx::launch::sync_policy sync_p, T&& t, Ts&&... ts)
    {
        hpx::future<checkpoint> f_chk =
            hpx::dataflow(sync_p, detail::save_funct_obj<T, Ts...>{},
                checkpoint{}, detail::prepare_client(HPX_FORWARD(T, t)),
                detail::prepare_client(HPX_FORWARD(Ts, ts))...);
        return f_chk.get();
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline checkpoint save_checkpoint(
        hpx::launch::sync_policy) noexcept
    {
        return checkpoint{};
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// Save_checkpoint - Sync_policy overload & pre-init. checkpoint
    ///
    /// \tparam T            Containers passed to save_checkpoint to be
    ///                      serialized and placed into a checkpoint object.
    ///
    /// \tparam Ts           More containers passed to save_checkpoint
    ///                      to be serialized and placed into a checkpoint
    ///                      object.
    ///
    /// \param sync_p        hpx::launch::sync_policy
    ///
    /// \param c             Takes a pre-initialized checkpoint to copy
    ///                      data into.
    ///
    /// \param t             A container to restore.
    ///
    /// \param ts            Other containers to restore Containers
    ///                      must be in the same order that they were inserted
    ///                      into the checkpoint.
    ///
    /// Save_checkpoint takes any number of objects which a user may wish to
    /// store and returns a future to a checkpoint object. This function can
    /// also store a component either by passing a shared_ptr to the component
    /// or by passing a component's client instance to save_checkpoint.
    /// Additionally, the function can take a policy as a first object which
    /// changes its behavior depending on the policy passed to it. Most notably,
    /// if a sync policy is used save_checkpoint will simply return a checkpoint
    /// object.
    ///
    /// \returns Save_checkpoint which is passed hpx::launch::sync_policy will
    ///          return a checkpoint which contains the serialized values
    ///          checkpoint.
    ///
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    checkpoint save_checkpoint(
        hpx::launch::sync_policy sync_p, checkpoint&& c, T&& t, Ts&&... ts)
    {
        hpx::future<checkpoint> f_chk =
            hpx::dataflow(sync_p, detail::save_funct_obj<T, Ts...>{},
                HPX_MOVE(c), detail::prepare_client(HPX_FORWARD(T, t)),
                detail::prepare_client(HPX_FORWARD(Ts, ts))...);
        return f_chk.get();
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline checkpoint save_checkpoint(
        hpx::launch::sync_policy, checkpoint&& c) noexcept
    {
        return HPX_MOVE(c);
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        struct prepare_checkpoint
        {
            template <typename... Ts>
            checkpoint operator()(checkpoint&& c, Ts const&... ts) const
            {
                std::size_t size = hpx::util::prepare_checkpoint_data(ts...);
                c.data_.resize(size);
                return HPX_MOVE(c);
            }
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// prepare_checkpoint
    ///
    /// prepare_checkpoint takes the containers which have to be filled from the
    /// byte stream by a subsequent restore_checkpoint invocation.
    /// prepare_checkpoint will calculate the necessary buffer size and will
    /// return an appropriately sized checkpoint object.
    ///
    /// \tparam T           A container to restore.
    /// \tparam Ts          Other containers to restore. Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \param t            A container to restore.
    /// \param ts           Other containers to restore Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \returns prepare_checkpoint returns a properly resized checkpoint object
    ///          that can be used for a subsequent restore_checkpoint operation.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!hpx::traits::is_launch_policy_v<T> &&
            !std::is_same_v<std::decay_t<T>, checkpoint>)
    hpx::future<checkpoint> prepare_checkpoint(T const& t, Ts const&... ts)
    {
        return hpx::dataflow(detail::prepare_checkpoint{}, checkpoint{},
            detail::prepare_client(t), detail::prepare_client(ts)...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> prepare_checkpoint()
    {
        return hpx::make_ready_future(checkpoint{});
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// prepare_checkpoint
    ///
    /// prepare_checkpoint takes the containers which have to be filled from the
    /// byte stream by a subsequent restore_checkpoint invocation.
    /// prepare_checkpoint will calculate the necessary buffer size and will
    /// return an appropriately sized checkpoint object.
    ///
    /// \tparam T           A container to restore.
    /// \tparam Ts          Other containers to restore. Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \param c            Takes a pre-initialized checkpoint to prepare
    ///
    /// \param t            A container to restore.
    /// \param ts           Other containers to restore Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \returns prepare_checkpoint returns a properly resized checkpoint object
    ///          that can be used for a subsequent restore_checkpoint operation.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    hpx::future<checkpoint> prepare_checkpoint(
        checkpoint&& c, T const& t, Ts const&... ts)
    {
        return hpx::dataflow(detail::prepare_checkpoint{}, HPX_MOVE(c),
            detail::prepare_client(t), detail::prepare_client(ts)...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> prepare_checkpoint(
        checkpoint&& c)
    {
        return hpx::make_ready_future(HPX_MOVE(c));
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// prepare_checkpoint
    ///
    /// prepare_checkpoint takes the containers which have to be filled from the
    /// byte stream by a subsequent restore_checkpoint invocation.
    /// prepare_checkpoint will calculate the necessary buffer size and will
    /// return an appropriately sized checkpoint object.
    ///
    /// \tparam T           A container to restore.
    /// \tparam Ts          Other containers to restore. Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \param p             Takes an HPX launch policy. Allows the user
    ///                      to change the way the function is launched i.e.
    ///                      async, sync, etc.
    ///
    /// \param t            A container to restore.
    /// \param ts           Other containers to restore Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \returns prepare_checkpoint returns a properly resized checkpoint object
    ///          that can be used for a subsequent restore_checkpoint operation.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!std::is_same_v<T, checkpoint>)
    hpx::future<checkpoint> prepare_checkpoint(
        hpx::launch p, T const& t, Ts const&... ts)
    {
        return hpx::dataflow(p, detail::prepare_checkpoint{}, checkpoint{},
            detail::prepare_client(t), detail::prepare_client(ts)...);
    }

    /// \cond NOINTERNAL
    HPX_CXX_EXPORT template <typename T, typename... Ts>
        requires(!std::is_same_v<T, checkpoint>)
    checkpoint prepare_checkpoint(
        hpx::launch::sync_policy sync_p, T const& t, Ts const&... ts)
    {
        return hpx::dataflow(sync_p, detail::prepare_checkpoint{}, checkpoint{},
            detail::prepare_client(t), detail::prepare_client(ts)...)
            .get();
    }

    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> prepare_checkpoint(
        hpx::launch)
    {
        return hpx::make_ready_future(checkpoint{});
    }

    HPX_CXX_EXPORT inline checkpoint prepare_checkpoint(
        hpx::launch::sync_policy) noexcept
    {
        return checkpoint{};
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    /// prepare_checkpoint
    ///
    /// prepare_checkpoint takes the containers which have to be filled from the
    /// byte stream by a subsequent restore_checkpoint invocation.
    /// prepare_checkpoint will calculate the necessary buffer size and will
    /// return an appropriately sized checkpoint object.
    ///
    /// \tparam T           A container to restore.
    /// \tparam Ts          Other containers to restore. Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \param p             Takes an HPX launch policy. Allows the user
    ///                      to change the way the function is launched i.e.
    ///                      async, sync, etc.
    ///
    /// \param c            Takes a pre-initialized checkpoint to prepare
    ///
    /// \param t            A container to restore.
    /// \param ts           Other containers to restore Containers
    ///                     must be in the same order that they were inserted
    ///                     into the checkpoint.
    ///
    /// \returns prepare_checkpoint returns a properly resized checkpoint object
    ///          that can be used for a subsequent restore_checkpoint operation.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    hpx::future<checkpoint> prepare_checkpoint(
        hpx::launch p, checkpoint&& c, T const& t, Ts const&... ts)
    {
        return hpx::dataflow(p, detail::prepare_checkpoint{}, HPX_MOVE(c),
            detail::prepare_client(t), detail::prepare_client(ts)...);
    }

    /// \cond NOINTERNAL
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    checkpoint prepare_checkpoint(hpx::launch::sync_policy sync_p,
        checkpoint&& c, T const& t, Ts const&... ts)
    {
        return hpx::dataflow(sync_p, detail::prepare_checkpoint{}, HPX_MOVE(c),
            detail::prepare_client(t), detail::prepare_client(ts)...)
            .get();
    }

    // Same as above, just nullary
    HPX_CXX_EXPORT inline hpx::future<checkpoint> prepare_checkpoint(
        hpx::launch, checkpoint&& c)
    {
        return hpx::make_ready_future(HPX_MOVE(c));
    }

    HPX_CXX_EXPORT inline checkpoint prepare_checkpoint(
        hpx::launch::sync_policy, checkpoint&& c) noexcept
    {
        return HPX_MOVE(c);
    }
    /// \endcond

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        // Properly handle non client/server restoration
        struct restore_impl
        {
            template <typename T>
                requires(!hpx::traits::is_client_v<T>)
            void operator()(hpx::serialization::input_archive& ar, T& t) const
            {
                ar >> t;
            }

            // Clients of components: the component is created on this
            // locality from what save_component_state has written
            template <typename Client, typename Server, typename Data>
            void operator()(hpx::serialization::input_archive& ar,
                hpx::components::client_base<Client, Server, Data>& c) const
            {
                component_state_future_t<Client> state;
                ar >> state;
                static_cast<Client&>(c) = restore_component_state(
                    std::type_identity<Client>{}, state.get(),
                    naming::get_id_from_locality_id(agas::get_locality_id()));
            }
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// Restore_checkpoint
    ///
    /// Restore_checkpoint takes a checkpoint object as a first argument and
    /// the containers which will be filled from the byte stream (in the same
    /// order as they were placed in save_checkpoint). Restore_checkpoint can
    /// resurrect a stored component in two ways: by passing in an instance of
    /// a component's shared_ptr or by passing in an
    /// instance of the component's client.
    ///
    /// \tparam T           A container to restore.
    ///
    /// \tparam Ts          Other containers to restore. Containers
    ///                     must be in the same order that they were
    ///                     inserted into the checkpoint.
    ///
    /// \param c            The checkpoint to restore.
    ///
    /// \param t            A container to restore.
    ///
    /// \param ts           Other containers to restore Containers
    ///                     must be in the same order that they were
    ///                     inserted into the checkpoint.
    ///
    /// \returns Restore_checkpoint returns void.
    HPX_CXX_EXPORT template <typename T, typename... Ts>
    void restore_checkpoint(checkpoint const& c, T& t, Ts&... ts)
    {
        hpx::util::restore_checkpoint_data_func(
            c.data_, detail::restore_impl{}, t, ts...);
    }

    /// \cond NOINTERNAL
    // Same as above, just nullary
    HPX_CXX_EXPORT constexpr void restore_checkpoint(checkpoint const&) noexcept
    {
    }
    /// \endcond
}    // namespace hpx::util

namespace hpx::traits {

    // the bytes of the data saved in it
    template <>
    struct needs_preprocessing<hpx::util::checkpoint> : std::false_type
    {
    };
}    // namespace hpx::traits
