//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//  Copyright (c)      2011 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file transfer_continuation_action.hpp

#pragma once

#include <hpx/config.hpp>

#include <hpx/async_distributed/continuation.hpp>
#include <hpx/async_distributed/traits/action_trigger_continuation.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::actions {

    /// \cond NOINTERNAL

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action>
    struct transfer_continuation_action final : transfer_base_action<Action>
    {
    public:
        transfer_continuation_action(
            transfer_continuation_action const&) = delete;
        transfer_continuation_action(transfer_continuation_action&&) = delete;
        transfer_continuation_action& operator=(
            transfer_continuation_action const&) = delete;
        transfer_continuation_action& operator=(
            transfer_continuation_action&&) = delete;

    public:
        using base_type = transfer_base_action<Action>;
        using continuation_type = base_type::continuation_type;

        // construct an empty transfer_continuation_action to avoid serialization
        // overhead
        transfer_continuation_action() = default;

        ~transfer_continuation_action() noexcept override;

        // construct an action from its arguments
        template <typename... Ts>
        explicit transfer_continuation_action(
            continuation_type&& cont, Ts&&... vs);

        template <typename... Ts>
        transfer_continuation_action(
            hpx::launch policy, continuation_type&& cont, Ts&&... vs);

        bool has_continuation() const override;

        // Sends the error to the LCO of the continuation, if it has one (see
        // base_action::trigger_continuation_error)
        bool trigger_continuation_error(std::exception_ptr const& e) override;

        naming::gid_type get_continuation_id() const override;

        /// The \a get_thread_function constructs a proper thread function for
        /// a \a thread, encapsulating the functionality and the arguments
        /// of the action it is called for.
        ///
        /// \param target
        /// \param lva    [in] This is the local virtual address of the
        ///               component the action has to be invoked on.
        /// \param comptype
        ///
        /// \returns      This function returns a proper thread function usable
        ///               for a \a thread.
        ///
        /// \note This \a get_thread_function will be invoked to retrieve the
        ///       thread function for an action which has to be invoked without
        ///       continuations.
        template <std::size_t... Is>
        threads::thread_function_type get_thread_function(
            util::index_pack<Is...>, hpx::id_type&& target,
            naming::address::address_type lva,
            naming::address::component_type comptype);

        threads::thread_function_type get_thread_function(hpx::id_type&& target,
            naming::address::address_type lva,
            naming::address::component_type comptype) override;

        template <std::size_t... Is>
        bool schedule_thread(util::index_pack<Is...>,
            naming::gid_type const& target_gid,
            naming::address::address_type lva,
            naming::address::component_type comptype, std::size_t num_thread);

        // schedule a new thread
        bool schedule_thread(naming::gid_type const& target_gid,
            naming::address::address_type lva,
            naming::address::component_type comptype,
            std::size_t num_thread) override;

        // serialization support
        // loading ...
        void load(hpx::serialization::input_archive& ar) override;

        // saving ...
        void save(hpx::serialization::output_archive& ar) override;

        bool load_schedule(serialization::input_archive& ar,
            naming::gid_type&& target, naming::address_type lva,
            naming::component_type comptype, std::size_t num_thread,
            bool& deferred_schedule) override;

    private:
        continuation_type cont_;
    };
    /// \endcond

    template <typename Action>
    template <typename... Ts>
    transfer_continuation_action<Action>::transfer_continuation_action(
        continuation_type&& cont, Ts&&... vs)
      : base_type(HPX_FORWARD(Ts, vs)...)
      , cont_(HPX_MOVE(cont))
    {
    }

    template <typename Action>
    template <typename... Ts>
    transfer_continuation_action<Action>::transfer_continuation_action(
        hpx::launch policy, continuation_type&& cont, Ts&&... vs)
      : base_type(policy, HPX_FORWARD(Ts, vs)...)
      , cont_(HPX_MOVE(cont))
    {
    }

    template <typename Action>
    bool transfer_continuation_action<Action>::has_continuation() const
    {
        return true;
    }

    template <typename Action>
    naming::gid_type transfer_continuation_action<Action>::get_continuation_id()
        const
    {
        return cont_.get_id() ? cont_.get_id().get_gid() : naming::invalid_gid;
    }

    template <typename Action>
    bool transfer_continuation_action<Action>::trigger_continuation_error(
        std::exception_ptr const& e)
    {
        // A continuation may consist of a function only, which runs on the
        // locality that executes the action: it has no LCO that could be told
        // about the error (continuation::trigger_error would throw).
        if (!cont_.get_id())
        {
            return false;
        }

        cont_.trigger_error(e);
        return true;
    }

    template <typename Action>
    template <std::size_t... Is>
    threads::thread_function_type
    transfer_continuation_action<Action>::get_thread_function(
        util::index_pack<Is...>, hpx::id_type&& target,
        naming::address::address_type lva,
        naming::address::component_type comptype)
    {
        return base_type::derived_type::construct_thread_function(
            HPX_MOVE(target), HPX_MOVE(cont_), lva, comptype,
            hpx::get<Is>(HPX_MOVE(this->arguments_))...);
    }

    template <typename Action>
    threads::thread_function_type
    transfer_continuation_action<Action>::get_thread_function(
        hpx::id_type&& target, naming::address::address_type lva,
        naming::address::component_type comptype)
    {
        return get_thread_function(
            typename util::make_index_pack<Action::arity>::type(),
            HPX_MOVE(target), lva, comptype);
    }

    template <typename Action>
    template <std::size_t... Is>
    bool transfer_continuation_action<Action>::schedule_thread(
        util::index_pack<Is...>, naming::gid_type const& target_gid,
        naming::address::address_type lva,
        naming::address::component_type comptype, std::size_t /*num_thread*/)
    {
        hpx::id_type target;
        if (naming::detail::has_credits(target_gid))
        {
            target = hpx::id_type(
                target_gid, hpx::id_type::management_type::managed);
        }

        threads::thread_init_data data;
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
        data.description = threads::thread_description(
            actions::detail::get_action_name<Action>(),
            actions::detail::get_action_name_tracing<Action>());
#endif
#if defined(HPX_HAVE_THREAD_PARENT_REFERENCE)
        data.parent_id = this->parent_id_;
        data.parent_locality_id = this->parent_locality_;
#endif
        data.timer_data = threads::thread_init_data::setup_timer_data(data);
        data.priority = this->priority_ == threads::thread_priority::default_ ?
            actions::action_priority<Action>() :
            this->priority_;
        data.stacksize =
            this->stacksize_ == threads::thread_stacksize::default_ ?
            actions::action_stacksize<Action>() :
            this->stacksize_;

        return hpx::detail::post_helper<typename base_type::derived_type>::call(
            HPX_MOVE(data), HPX_MOVE(cont_), HPX_MOVE(target), lva, comptype,
            HPX_MOVE(hpx::get<Is>(this->arguments_))...);
    }

    template <typename Action>
    bool transfer_continuation_action<Action>::schedule_thread(
        naming::gid_type const& target_gid, naming::address::address_type lva,
        naming::address::component_type comptype, std::size_t num_thread)
    {
        bool const executed = schedule_thread(
            typename util::make_index_pack<Action::arity>::type(), target_gid,
            lva, comptype, num_thread);

        // keep track of number of invocations
        this->increment_invocation_count();

        return executed;
    }

    template <typename Action>
    void transfer_continuation_action<Action>::load(
        hpx::serialization::input_archive& ar)
    {
        this->load_base(ar);
        ar >> cont_;
    }

    template <typename Action>
    void transfer_continuation_action<Action>::save(
        hpx::serialization::output_archive& ar)
    {
        this->save_base(ar);
        ar << cont_;
    }

    template <typename Action>
    bool transfer_continuation_action<Action>::load_schedule(
        serialization::input_archive& ar, naming::gid_type&& target,
        naming::address_type lva, naming::component_type comptype,
        std::size_t num_thread, bool& deferred_schedule)
    {
        // First, serialize, then schedule
        load(ar);

        if (deferred_schedule)
        {
            // If this is a direct action and deferred schedule was requested,
            // i.e. if we are not the last parcel, return immediately
            if constexpr (base_type::direct_execution::value)
            {
                return false;
            }

            // If this is not a direct action, we can safely set
            // deferred_schedule to false
            deferred_schedule = false;
        }

        return schedule_thread(HPX_MOVE(target), lva, comptype, num_thread);
    }

    template <typename Action>
    base_action* detail::register_action<Action>::create_cont()
    {
        return new transfer_continuation_action<Action>{};
    }

    template <typename Action>
    transfer_continuation_action<
        Action>::~transfer_continuation_action() noexcept
    {
        // make sure proper register action function is instantiated
        [[maybe_unused]] auto* ptr =
            &detail::register_action<Action>::create_cont;
    }
}    // namespace hpx::actions

/// \cond NOINTERNAL
namespace hpx::traits {

    template <typename Action>
    struct needs_automatic_registration<
        hpx::actions::transfer_continuation_action<Action>>
      : needs_automatic_registration<Action>
    {
    };
}    // namespace hpx::traits
/// \endcond

#include <hpx/config/warnings_suffix.hpp>

#endif
