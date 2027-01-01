//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>

#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/tracing.hpp>

#include <hpx/modules/actions.hpp>
#include <hpx/parcelset/detail/held_parcels.hpp>
#include <hpx/parcelset/parcel.hpp>
#include <hpx/parcelset/parcelhandler.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parcelset::detail {

    parcel_data::parcel_data()
      : source_id_(naming::invalid_gid)
      , dest_(naming::invalid_gid)
#if defined(HPX_HAVE_PARCEL_PROFILING)
      , start_time_(0)
      , creation_time_(chrono::high_resolution_timer::now())

#endif
      , has_continuation_(false)
    {
    }

    parcel_data::parcel_data(
        naming::gid_type&& dest, naming::address&& addr, bool has_continuation)
      : source_id_(naming::invalid_gid)
      , dest_(HPX_MOVE(dest))
      , addr_(HPX_MOVE(addr))
#if defined(HPX_HAVE_PARCEL_PROFILING)
      , start_time_(0)
      , creation_time_(chrono::high_resolution_timer::now())
#endif
      , has_continuation_(has_continuation)
    {
    }

    parcel_data::parcel_data(parcel_data&& rhs) noexcept
      : source_id_(HPX_MOVE(rhs.source_id_))
      , dest_(HPX_MOVE(rhs.dest_))
      , addr_(HPX_MOVE(rhs.addr_))
#if defined(HPX_HAVE_PARCEL_PROFILING)
      , parcel_id_(HPX_MOVE(rhs.parcel_id_))
      , start_time_(rhs.start_time_)
      , creation_time_(rhs.creation_time_)
#endif
      , has_continuation_(rhs.has_continuation_)
      , counted_by_(rhs.counted_by_)
    {
        rhs.source_id_ = naming::invalid_gid;
        rhs.dest_ = naming::invalid_gid;
        rhs.addr_ = naming::address();

#if defined(HPX_HAVE_PARCEL_PROFILING)
        rhs.parcel_id_ = naming::invalid_gid;
        rhs.start_time_ = 0;
        rhs.creation_time_ = 0;
#endif
    }

    parcel_data& parcel_data::operator=(parcel_data&& rhs) noexcept
    {
        source_id_ = HPX_MOVE(rhs.source_id_);
        dest_ = HPX_MOVE(rhs.dest_);
        addr_ = HPX_MOVE(rhs.addr_);
#if defined(HPX_HAVE_PARCEL_PROFILING)
        parcel_id_ = HPX_MOVE(rhs.parcel_id_);
        start_time_ = rhs.start_time_;
        creation_time_ = rhs.creation_time_;
#endif
        has_continuation_ = rhs.has_continuation_;
        counted_by_ = rhs.counted_by_;

        rhs.source_id_ = naming::invalid_gid;
        rhs.dest_ = naming::invalid_gid;
        rhs.addr_ = naming::address();
#if defined(HPX_HAVE_PARCEL_PROFILING)
        rhs.parcel_id_ = naming::invalid_gid;
        rhs.start_time_ = 0;
        rhs.creation_time_ = 0;
#endif
        return *this;
    }

    void parcel_data::serialize(serialization::input_archive& ar, unsigned)
    {
        ar >> source_id_;
        ar >> dest_;
        ar >> addr_;

#if defined(HPX_HAVE_PARCEL_PROFILING)
        ar >> parcel_id_;
        ar >> start_time_;
        ar >> creation_time_;
#endif

        ar >> has_continuation_;
        ar >> counted_by_;
    }

    void parcel_data::serialize(
        serialization::output_archive& ar, unsigned) const
    {
        ar << source_id_;
        ar << dest_;
        ar << addr_;

#if defined(HPX_HAVE_PARCEL_PROFILING)
        ar << parcel_id_;
        ar << start_time_;
        ar << creation_time_;
#endif

        ar << has_continuation_;
        ar << counted_by_;
    }

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_DEBUG)
    bool parcel::is_valid() const
    {
        // empty parcels are always valid
#if defined(HPX_HAVE_PARCEL_PROFILING)
        if (0.0 == data_.creation_time_)    //-V550
            return true;
#endif

        // verify target destination
        if (data_.dest_ && data_.addr_.locality_)
        {
            // if we have a destination we need an action as well
            if (!action_)
            {
                return false;
            }
        }

        // verify that the action targets the correct type
        if (action_ &&
            data_.addr_.type_ !=
                to_int(hpx::components::component_enum_type::invalid))
        {
            int const type = action_->get_component_type();
            if (!components::types_are_compatible(type, data_.addr_.type_))
            {
                return false;
            }
        }

        return true;
    }
#else
    // Only used in debug mode.
    bool parcel::is_valid() const
    {
        return true;
    }
#endif

    parcel::parcel()
      : size_(0)
      , buffer_size_(0)
      , num_chunks_(0)
    {
    }

    // A parcel that is dropped after its preprocessing, before it is encoded
    // (e.g. because no connection to its destination could be made), still
    // holds the credits split for its ids: return them, so the components
    // they refer to can go away. A parcel that is encoded has handed them to
    // the archive, a received one has none.
    parcel::~parcel()
    {
        if (!split_gids_.empty() && get_runtime_ptr() != nullptr)
        {
            serialization::detail::preprocess_gid_types::return_credits(
                split_gids_);
        }
    }

    parcel::parcel(naming::gid_type&& dest, naming::address&& addr,
        std::unique_ptr<actions::base_action> act)
      : data_(HPX_MOVE(dest), HPX_MOVE(addr), act->has_continuation())
      , action_(HPX_MOVE(act))
      , size_(0)
      , buffer_size_(0)
      , num_chunks_(0)
    {
    }

    void parcel::reset()
    {
        data_ = detail::parcel_data();
        action_.reset();
    }

    // Allocates parcels for std::allocate_shared, the parcel and the count
    // of its owners in one allocation. A friend of parcel: it constructs
    // parcels with parcel's private move constructor.
    template <typename T>
    struct received_parcel_allocator
    {
        using value_type = T;

        received_parcel_allocator() = default;

        template <typename U>
        constexpr received_parcel_allocator(
            received_parcel_allocator<U> const&) noexcept
        {
        }

        [[nodiscard]] T* allocate(std::size_t n)
        {
            return std::allocator<T>().allocate(n);
        }

        void deallocate(T* p, std::size_t n) noexcept
        {
            std::allocator<T>().deallocate(p, n);
        }

        template <typename U, typename... Ts>
        void construct(U* p, Ts&&... ts)
        {
            ::new (static_cast<void*>(p)) U(HPX_FORWARD(Ts, ts)...);
        }
    };

    template <typename T, typename U>
    constexpr bool operator==(received_parcel_allocator<T> const&,
        received_parcel_allocator<U> const&) noexcept
    {
        return true;
    }

    template <typename T, typename U>
    constexpr bool operator!=(received_parcel_allocator<T> const&,
        received_parcel_allocator<U> const&) noexcept
    {
        return false;
    }

    parcel::parcel(parcel&& rhs) noexcept
      : data_(HPX_MOVE(rhs.data_))
      , action_(HPX_MOVE(rhs.action_))
      , split_gids_(std::exchange(rhs.split_gids_, split_gids_type{}))
      , keep_alive_(std::exchange(rhs.keep_alive_, keep_alive_type{}))
      , post_receive_actions_(std::exchange(rhs.post_receive_actions_,
            serialization::detail::post_receive_actions::actions_type{}))
      , receive_completion_(HPX_MOVE(rhs.receive_completion_))
      , size_(rhs.size_)
      , buffer_size_(rhs.buffer_size_)
      , num_chunks_(rhs.num_chunks_)
    {
    }

    char const* parcel::get_action_name() const
    {
        return action_->get_action_name();
    }

    int parcel::get_component_type() const
    {
        return action_->get_component_type();
    }

    int parcel::get_action_type() const
    {
        return static_cast<int>(action_->get_action_type());
    }

    hpx::id_type parcel::source_id() const
    {
        return {data_.source_id_, hpx::id_type::management_type::unmanaged};
    }

    void parcel::set_source_id(hpx::id_type const& source_id)
    {
        if (source_id != hpx::invalid_id)
        {
            data_.source_id_ = source_id.get_gid();
        }
    }

    void parcel::set_destination_id(naming::gid_type&& dest)
    {
        data_.dest_ = dest;
        HPX_ASSERT(is_valid());
    }

    naming::gid_type const& parcel::destination() const
    {
        HPX_ASSERT(is_valid());
        return data_.dest_;
    }

    naming::address const& parcel::addr() const
    {
        return data_.addr_;
    }

    naming::address& parcel::addr()
    {
        return data_.addr_;
    }

    std::uint32_t parcel::destination_locality_id() const
    {
        // The address of a parcel that AGAS has to route is still empty. The
        // locality that created the id resolves it, the parcel goes there
        // first.
        naming::gid_type const& locality = destination_locality();
        return naming::get_locality_id_from_gid(
            locality ? locality : data_.dest_);
    }

    naming::gid_type const& parcel::destination_locality() const
    {
        return addr().locality_;
    }

    double parcel::start_time() const
    {
#if defined(HPX_HAVE_PARCEL_PROFILING)
        return data_.start_time_;
#else
        return 0.0;
#endif
    }

    void parcel::set_start_time(double time)
    {
#if defined(HPX_HAVE_PARCEL_PROFILING)
        data_.start_time_ = time;
#else
        HPX_UNUSED(time);
#endif
    }

    double parcel::creation_time() const
    {
#if defined(HPX_HAVE_PARCEL_PROFILING)
        return data_.creation_time_;
#else
        return 0.0;
#endif
    }

    threads::thread_priority parcel::get_thread_priority() const
    {
        return action_->get_thread_priority();
    }

    threads::thread_stacksize parcel::get_thread_stacksize() const
    {
        return action_->get_thread_stacksize();
    }

    std::uint32_t parcel::get_parent_locality_id() const
    {
        return action_->get_parent_locality_id();
    }

    threads::thread_id_type parcel::get_parent_thread_id() const
    {
        return action_->get_parent_thread_id();
    }

    std::uint64_t parcel::get_parent_thread_phase() const
    {
        return action_->get_parent_thread_phase();
    }

#if defined(HPX_HAVE_PARCEL_PROFILING)
    naming::gid_type const& parcel::parcel_id() const
    {
        return data_.parcel_id_;
    }

    naming::gid_type& parcel::parcel_id()
    {
        return data_.parcel_id_;
    }
#endif

#if defined(HPX_HAVE_NETWORKING)
    serialization::binary_filter* parcel::get_serialization_filter() const
    {
        hpx::optional<parcelset::parcel> const p =
            action_->get_embedded_parcel();
        if (!p)
        {
            return action_->get_serialization_filter();
        }
        return p->get_serialization_filter();
    }

    std::shared_ptr<policies::message_handler> parcel::get_message_handler(
        locality const& loc) const
    {
        hpx::optional<parcelset::parcel> const p =
            action_->get_embedded_parcel();
        if (!p)
        {
            return action_->get_message_handler(loc);
        }
        return p->get_message_handler(loc);
    }

    // the action's arguments decide (an embedded parcel is one of them); a
    // parcel after reset() keeps its data but has no action
    bool parcel::needs_preprocessing() const
    {
        return action_ && action_->needs_preprocessing();
    }
#endif

    std::uint32_t parcel::counted_by() const
    {
        return data_.counted_by_;
    }

    void parcel::set_counted_by(std::uint32_t const locality_id)
    {
        data_.counted_by_ = locality_id;
    }

    bool parcel::does_termination_detection() const
    {
        return action_ ? action_->does_termination_detection() : false;
    }

    parcel::split_gids_type parcel::move_split_gids() const
    {
        split_gids_type gids;
        std::swap(gids, split_gids_);
        return gids;
    }

    void parcel::set_split_gids(parcel::split_gids_type&& split_gids)
    {
        HPX_ASSERT(split_gids_.empty());
        split_gids_ = HPX_MOVE(split_gids);
    }

    parcel::keep_alive_type const& parcel::keep_alive() const
    {
        return keep_alive_;
    }

    void parcel::set_keep_alive(keep_alive_type&& keep_alive)
    {
        // a later preprocessing round starts from these buffers and hands
        // back all of them
        keep_alive_ = HPX_MOVE(keep_alive);
    }

    std::size_t parcel::num_chunks() const
    {
        return num_chunks_;
    }

    std::size_t& parcel::num_chunks()
    {
        return num_chunks_;
    }

    std::size_t parcel::size() const
    {
        return size_;
    }

    std::size_t& parcel::size()
    {
        return size_;
    }

    std::size_t parcel::buffer_size() const
    {
        return buffer_size_;
    }

    std::size_t& parcel::buffer_size()
    {
        return buffer_size_;
    }

    std::pair<naming::address_type, naming::component_type>
    parcel::determine_lva() const
    {
        int comptype = action_->get_component_type();

        // decode the local virtual address of the parcel
        naming::address::address_type lva = data_.addr_.address_;

        // by convention, a zero address references either the local
        // runtime support component or one of the AGAS components
        if (nullptr == lva)
        {
            switch (static_cast<components::component_enum_type>(comptype))
            {
            case components::component_enum_type::runtime_support:
            // A host with a zero address is a locality, i.e. its runtime
            // support component (see component_host). Other hosts, e.g. a
            // storage, have a real address.
            case components::component_enum_type::component_host:
                lva = agas::get_runtime_support_lva();
                break;

            case components::component_enum_type::agas_primary_namespace:
                lva = agas::get_primary_ns_lva();
                break;

            case components::component_enum_type::agas_symbol_namespace:
                lva = agas::get_symbol_ns_lva();
                break;

            case components::component_enum_type::plain_function:
                break;

            default:
                HPX_ASSERT(false);
            }
        }

        // make sure the component_type of the action matches the
        // component type in the destination address
        if (HPX_UNLIKELY(
                !components::types_are_compatible(data_.addr_.type_, comptype)))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_component_type,
                "parcel::determine_lva",
                " types are not compatible: destination_type({}) "
                "action_type({}) parcel ({})",
                data_.addr_.type_, comptype, *this);
        }

        // The destination may be of a type derived from the one the action
        // was defined for: report its actual type, if it is known.
        if (data_.addr_.type_ !=
            to_int(components::component_enum_type::invalid))
        {
            return std::make_pair(lva, data_.addr_.type_);
        }
        return std::make_pair(lva, comptype);
    }

    namespace {

        void set_receive_device(
            serialization::input_archive& ar, int const device)
        {
            if (device >= 0)
            {
                ar.get_extra_data<serialization::detail::receive_device>()
                    .device = device;
            }
            else if (auto* receive_device = ar.try_get_extra_data<
                         serialization::detail::receive_device>())
            {
                receive_device->device = -1;
            }
        }

        // The parcel was received, and its action is scheduled
        void count_object_parcel(parcel_data const& data)
        {
            if (data.counted_by_ == naming::invalid_locality_id)
            {
                return;
            }
            if (parcelhandler* ph = get_parcel_handler_ptr(); ph != nullptr)
            {
                ph->object_parcel_received(data.counted_by_);
            }
        }
    }    // namespace

    bool parcel::load_schedule_into(parcelset::parcel& p,
        serialization::input_archive& ar, std::size_t num_thread,
        bool& deferred_schedule, char const** action_name)
    {
        parcel received;
        loaded const result =
            received.load_and_schedule(ar, num_thread, deferred_schedule);
        if (action_name != nullptr)
        {
            *action_name = received.get_action_name();
        }

        if (result == loaded::scheduled)
        {
            p = parcelset::parcel();
            return false;
        }

        p = parcelset::parcel(std::allocate_shared<parcel>(
            received_parcel_allocator<parcel>(), HPX_MOVE(received)));
        return result == loaded::migrated;
    }

    parcel::loaded parcel::load_and_schedule(serialization::input_archive& ar,
        std::size_t num_thread, bool& deferred_schedule)
    {
        load_data(ar);

        // Emit immediately after load_data, before either early return
        // can skip it (migrated targets and zero-copy receives would
        // otherwise never appear on the receive side).
        HPX_TRACING_MARK_EVENT("recv_parcel");

#if defined(HPX_HAVE_PARCEL_PROFILING)
        hpx::tracing::recv_parcel(data_.parcel_id_.get_msb(),
            data_.parcel_id_.get_lsb(),
            naming::get_locality_id_from_gid(data_.source_id_));
#endif

        // make sure this parcel destination matches the proper locality
        HPX_ASSERT(destination_locality() == data_.addr_.locality_);

        // make sure this parcel ended up on the right locality
        std::uint32_t const here = agas::get_locality_id();
        if (hpx::get_runtime_ptr() && here != naming::invalid_locality_id &&
            naming::get_locality_id_from_gid(destination_locality()) != here)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "hpx::parcelset::decode_message",
                "parcel destination does not match locality which received "
                "the parcel ({}), {}",
                here, *this);
        }

        std::pair<naming::address_type, naming::component_type> const p =
            determine_lva();

        // make sure the target has not been migrated away
        auto const r = action_->was_object_migrated(data_.dest_, p.first);

        // device data in the arguments goes to the target's GPU, if it has
        // one; set for every parcel, an archive may hold several
        set_receive_device(
            ar, r.first ? -1 : action_->get_target_device(p.first));

        if (r.first)
        {
            // If the object was migrated, just load the action and return.
            action_->load(ar);
            take_post_receive_actions(ar);
            return loaded::migrated;
        }

        // schedule later if this is de-serialized with zero-copy semantics
        // or if a device conduit moves some of its data
        if (ar.try_get_extra_data<
                serialization::detail::allow_zero_copy_receive>() != nullptr ||
            ar.enable_device_transport())
        {
            action_->load(ar);
            take_post_receive_actions(ar);
            return loaded::kept;
        }

        // An action that needs a thread of its own can't be scheduled before
        // the thread manager runs: it is loaded only, and the caller keeps
        // the parcel (as for a direct action that is deferred) and passes it
        // to handle_received_parcels, which holds it until then (see
        // held_parcels.hpp).
        if (detail::holds_received_parcels() &&
            action_->get_action_type() != actions::action_flavor::direct_action)
        {
            action_->load(ar);
            take_post_receive_actions(ar);
            deferred_schedule = true;
            return loaded::kept;
        }

        // continuation support, this is handled in the transfer action
        [[maybe_unused]] bool const executed =
            action_->load_schedule(ar, HPX_MOVE(data_.dest_), p.first, p.second,
                num_thread, deferred_schedule);

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // report only an action that has run inline, a direct action may also
        // be deferred or run by a new thread
        if (executed)
        {
            hpx::tracing::parcel_action_done(
                data_.parcel_id_.get_msb(), data_.parcel_id_.get_lsb());
        }
#endif

        // a direct action that is deferred isn't scheduled yet
        if (deferred_schedule)
        {
            return loaded::kept;
        }

        count_object_parcel(data_);
        return loaded::scheduled;
    }

    // The action holds the continuation. A parcel whose action was
    // scheduled has handed the continuation on, a reset parcel has no action.
    naming::gid_type parcel::continuation_id() const
    {
        return action_ ? action_->get_continuation_id() : naming::invalid_gid;
    }

    bool parcel::trigger_continuation_error(std::exception_ptr const& e)
    {
        return action_ && action_->trigger_continuation_error(e);
    }

    bool parcel::trigger_destination_error(std::exception_ptr const& e)
    {
        return action_ && action_->trigger_destination_error(data_.dest_, e);
    }

    bool parcel::schedule_action(std::size_t num_thread)
    {
        // make sure this parcel destination matches the proper locality
        HPX_ASSERT(destination_locality() == data_.addr_.locality_);

        // the arguments must be complete (see on_receive_complete)
        HPX_ASSERT(post_receive_actions_.empty());

        std::pair<naming::address_type, naming::component_type> const p =
            determine_lva();

        // make sure the target has not been migrated away
        auto const r = action_->was_object_migrated(data_.dest_, p.first);
        if (r.first)
        {
            // If the object was migrated, just route. No parcel_scheduled
            // emit here: the AGAS re-route may deliver the same parcel to
            // another schedule_action call, and emitting on both would
            // double-count. Only the terminating call, below, emits.
            return true;
        }

        // Emit only when we actually schedule -- migration returns above
        // do not fire parcel_scheduled.
        HPX_TRACING_MARK_EVENT("parcel_scheduled");

#if defined(HPX_HAVE_PARCEL_PROFILING)
        hpx::tracing::parcel_scheduled(data_.parcel_id_.get_msb(),
            data_.parcel_id_.get_lsb(),
            naming::get_locality_id_from_gid(data_.source_id_),
            reinterpret_cast<std::uint64_t>(
                action_->get_parent_thread_id().get()));
#endif

        // dispatch action, register work item either with or without
        // continuation support, this is handled in the transfer action
        [[maybe_unused]] bool const executed = action_->schedule_thread(
            HPX_MOVE(data_.dest_), p.first, p.second, num_thread);

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // report only an action that has run inline, a direct action may also
        // be run by a new thread
        if (executed)
        {
            hpx::tracing::parcel_action_done(
                data_.parcel_id_.get_msb(), data_.parcel_id_.get_lsb());
        }
#endif
        count_object_parcel(data_);
        return false;
    }

    void parcel::take_post_receive_actions(serialization::input_archive& ar)
    {
        // also without steps of its own: the parcel may use objects that an
        // earlier parcel in the same archive has loaded and whose data that
        // parcel's steps complete (see take_parcel_steps)
        auto* actions = ar.try_get_extra_data<
            serialization::detail::post_receive_actions>();
        if (actions != nullptr)
        {
            HPX_ASSERT(post_receive_actions_.empty());
            auto steps = actions->take_parcel_steps();
            post_receive_actions_ = HPX_MOVE(steps.actions);
            receive_completion_ = HPX_MOVE(steps.completion);
        }
    }

    void parcel::on_receive_complete(hpx::move_only_function<void()> f)
    {
        auto actions = HPX_MOVE(post_receive_actions_);
        post_receive_actions_.clear();
        auto completion = HPX_MOVE(receive_completion_);
        if (!completion)
        {
            HPX_ASSERT(actions.empty());
            f();
            return;
        }

        // f is called once the steps of this parcel (and of the parcels
        // before it whose objects it uses) have finished, by the thread that
        // finished the last one; if one of them failed, the arguments are
        // incomplete and the action isn't scheduled (the waiter is called by
        // 'completion')
        //
        // All steps finish (the parcels after this one wait for them), also
        // if the waiter can't be set up or a waiter that runs while a step is
        // started throws; that error is passed on afterwards.
        std::exception_ptr error;
        try
        {
            auto shared_f =
                std::make_shared<hpx::move_only_function<void()>>(HPX_MOVE(f));
            std::uint32_t const source =
                naming::get_locality_id_from_gid(data_.source_id_);
            completion->when_done([shared_f, source, c = completion.get()]() {
                if (std::exception_ptr const failed = c->error())
                {
                    // no fault of this locality if the one the data comes
                    // from has left before all of it was here: the parcel is
                    // dropped
                    if (hpx::get_error(failed) ==
                            hpx::error::locality_was_disconnected ||
                        parcelset::locality_was_disconnected(source))
                    {
                        LPT_(warning).format(
                            "parcel::on_receive_complete: dropped a parcel "
                            "from locality {}, its data wasn't received: {}",
                            source, hpx::get_error_what(failed));
                        return;
                    }
                    hpx::report_error(failed);
                    return;
                }
                (*shared_f)();
            });
        }
        catch (...)
        {
            error = std::current_exception();
        }
        bool const no_waiter = static_cast<bool>(error);

        // each step finishes exactly once, also if starting it throws
        for (auto& action : actions)
        {
            if (no_waiter)
            {
                // not started: nothing would use its data
                completion->step_done(error);
                continue;
            }

            // also setting the step up may throw: the step finishes with
            // that error
            std::shared_ptr<std::atomic<bool>> finished;
            try
            {
                finished = std::make_shared<std::atomic<bool>>(false);
                serialization::detail::receive_step_done const done(
                    [completion, finished](std::exception_ptr e) {
                        if (!finished->exchange(true))
                        {
                            completion->step_done(HPX_MOVE(e));
                        }
                    });
                action(done);
            }
            catch (...)
            {
                if (finished && finished->exchange(true))
                {
                    // the step had finished already: a waiter of the
                    // completion has thrown, passed on once all steps have
                    // started
                    if (!error)
                    {
                        error = std::current_exception();
                    }
                }
                else
                {
                    completion->step_done(std::current_exception());
                }
            }
        }

        if (error)
        {
            std::rethrow_exception(error);
        }
    }

    void parcel::load_data(serialization::input_archive& ar)
    {
        using hpx::actions::detail::action_registry;
        ar >> data_;

        std::uint32_t id;
        ar >> id;

#if !defined(HPX_DEBUG)
        action_.reset(action_registry::create(id, data_.has_continuation_));
#else
        std::string name;
        ar >> name;
        action_.reset(
            action_registry::create(id, data_.has_continuation_, &name));
#endif
    }

    void parcel::load(serialization::input_archive& ar, unsigned)
    {
        load_data(ar);
        action_->load(ar);
    }

    void parcel::save_data(serialization::output_archive& ar) const
    {
        using hpx::serialization::access;
        ar << data_;

        std::uint32_t const id = action_->get_action_id();
        ar << id;

#if defined(HPX_DEBUG)
        std::string const name(action_->get_action_name());
        ar << name;
#endif
    }

    void parcel::save(serialization::output_archive& ar, unsigned) const
    {
        save_data(ar);
        action_->save(ar);
    }

    std::ostream& operator<<(std::ostream& os, parcel const& p)
    {
        return hpx::util::format_to(
            os, "({}:{}:{})", p.destination(), p.addr(), p.get_action_name());
    }
}    // namespace hpx::parcelset::detail

#endif
