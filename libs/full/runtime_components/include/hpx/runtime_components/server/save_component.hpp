//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/runtime_components/server/create_migrated_here.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <optional>
#include <utility>
#endif

namespace hpx::components {

    namespace detail {

        // Collects what the given function writes to an archive. The function
        // is called several times, it has to write the same every time.
        HPX_CXX_EXPORT HPX_EXPORT serialized_component serialize_component(
            hpx::function_ref<void(serialization::output_archive&)> save);

        // Serializes the given component the way a migration does: the type can
        // be re-created by de-serializing a std::shared_ptr<Component>.
        HPX_CXX_EXPORT template <typename Component>
        serialized_component serialize_component(
            std::shared_ptr<Component> const& ptr)
        {
            auto const save = [&ptr](serialization::output_archive& archive) {
                archive << ptr;
            };
            return serialize_component(
                hpx::function_ref<void(serialization::output_archive&)>(save));
        }

        // Serializes a migratable component while none of its actions is
        // running. AGAS has to hold back the requests for the component
        // already, 'addr' is where it lives (on this locality). The result is
        // empty if a local action has begun to run meanwhile.
        HPX_CXX_EXPORT template <typename Component>
        std::optional<serialized_component> save_held_back_component(
            hpx::id_type const& id, naming::address const& addr)
        {
            // Marking the component needs it to be pinned. Afterwards, wait
            // until it isn't pinned by any action either.
            std::shared_ptr<Component> pinned =
                hpx::detail::get_ptr_postproc<Component,
                    hpx::detail::get_ptr_deleter>(addr, id);
            hpx::future<void> unpinned = pinned->mark_as_migrated(id);
            Component* const component = pinned.get();

            // This drops the pin (and the deleter's copy of 'id', which
            // doesn't keep the component alive). It may destroy the component
            // only if its last credit was given back while it was pinned: the
            // destruction was deferred to the last unpin then. If that is this
            // one, the unpin fails 'unpinned' before it destroys the
            // component, the wait below throws and 'component' isn't used.
            pinned.reset();
            unpinned.get();

            // From here on the component can't be destroyed until the
            // migration the caller has begun ends: AGAS waits for that before
            // it frees a migratable component. It is unmarked again whatever
            // happens, also if allocating the shared_ptr below fails. (Not
            // before: the wait above fails if the component was destroyed
            // meanwhile.) Unmarking doesn't suspend.
            auto const unmark = hpx::experimental::scope_exit(
                [component, &id]() { component->unmark_as_migrated(id); });

            // This shared_ptr doesn't pin the component.
            std::shared_ptr<Component> const ptr =
                hpx::detail::get_ptr_for_migration<Component>(addr, id);

            if (ptr->pin_count() != 0)
            {
                return std::nullopt;
            }
            return serialize_component(ptr);
        }

        // This starts like a migration (see server::perform_migrate_component):
        // AGAS holds back the requests for the component, and the running
        // actions are waited for. Then the component is serialized and
        // released again, as after a migration that has failed.
        HPX_CXX_EXPORT template <typename Component>
        serialized_component save_migratable_component(hpx::id_type const& id)
        {
            std::optional<serialized_component> result;
            while (!result)
            {
                // From here on AGAS holds back all requests for the component.
                // The component must not be pinned yet: another operation that
                // was faster would wait for it to be unpinned, while this one
                // would wait for the other one to end.
                auto const [host, addr, attempt] =
                    agas::detail::begin_migration(id, true).get();
                if (!host)
                {
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "hpx::components::detail::save_migratable_component",
                        "AGAS can't hold back the requests for the component "
                        "{}: it couldn't be resolved, or this locality was "
                        "recorded as lost",
                        id);
                }

                // It may have migrated away before AGAS got the request, or to
                // a component storage: the host is not a locality then.
                bool const is_here = host.get_gid() ==
                    naming::get_gid_from_locality_id(agas::get_locality_id());

                std::exception_ptr error;
                if (is_here)
                {
                    try
                    {
                        result = save_held_back_component<Component>(id, addr);
                    }
                    catch (...)
                    {
                        error = std::current_exception();
                    }
                }

                // Whatever has happened, the requests have to be released. This
                // may suspend, which must not be done while handling an
                // exception: the thread may be resumed by another OS thread.
                agas::detail::end_migration(id, attempt);

                if (error)
                {
                    std::rethrow_exception(HPX_MOVE(error));
                }
                if (!is_here)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "hpx::components::detail::save_migratable_component",
                        "the component {} doesn't live on this locality", id);
                }
            }
            return HPX_MOVE(*result);
        }
    }    // namespace detail

    namespace server {

        ///////////////////////////////////////////////////////////////////////
        // Serializes the component with the given id, which has to live on this
        // locality, using the serialization function of the component. The
        // component isn't changed and goes on living.
        //
        // The component has to be migratable: its actions don't run while it
        // is serialized. Must not be called from one of them, as this waits
        // for all running actions.
        //
        // This is registered for all types that can be saved to a checkpoint,
        // see components::saver and traits::component_supports_checkpoint.
        HPX_CXX_EXPORT template <typename Component>
        serialized_component save_component(hpx::id_type const& id)
        {
            static_assert(
                traits::component_supports_migration<Component>::call(),
                "only migratable components can be saved this way");
            return components::detail::save_migratable_component<Component>(id);
        }

        ///////////////////////////////////////////////////////////////////////
        // Creates a new instance of the component on this locality from its
        // serialized state, as save_component or a migration has written it,
        // with the given id assigned but not bound (see create_migrated_here).
        // Returns the address of the new instance.
        //
        // The caller creates the archive: it may need what the archive
        // records while it reads, e.g. the managed ids that were loaded (see
        // serialization::detail::loaded_gid_types). A component storage does,
        // to give back the credits nobody took over.
        //
        // This is registered for the same types as save_component, see
        // components::loader.
        HPX_CXX_EXPORT template <typename Component>
        naming::address load_component(
            serialization::input_archive& ar, naming::gid_type const& id)
        {
            static_assert(
                traits::component_supports_migration<Component>::call(),
                "only migratable components can be loaded this way");

            std::shared_ptr<Component> p;
            ar >> p;
            return create_migrated_here(p, id);
        }
    }    // namespace server
}    // namespace hpx::components
