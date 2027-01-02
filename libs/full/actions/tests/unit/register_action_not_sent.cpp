//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// HPX_REGISTER_ACTION has to register the factory of an action even if the
// program never sends it. A locality that only receives the action, like the
// one that launches the program in launch_process, has no other code that
// does this. In reflection builds the macro used to expand to nothing.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <cstring>
#include <memory>
#include <string>

///////////////////////////////////////////////////////////////////////////////
// None of these actions is sent by this program.
int plain_not_sent(int i)
{
    return i;
}
HPX_PLAIN_ACTION(plain_not_sent, plain_not_sent_action)

struct server_not_sent : hpx::components::component_base<server_not_sent>
{
    int get() const
    {
        return 42;
    }

    HPX_DEFINE_COMPONENT_ACTION(server_not_sent, get, get_action)
};

using server_not_sent_type = hpx::components::component<server_not_sent>;
HPX_REGISTER_COMPONENT(server_not_sent_type, server_not_sent)

HPX_REGISTER_ACTION_DECLARATION(
    server_not_sent::get_action, server_not_sent_get_action)
HPX_REGISTER_ACTION(server_not_sent::get_action, server_not_sent_get_action)

template <typename T, typename U>
struct templated_server_not_sent
  : hpx::components::component_base<templated_server_not_sent<T, U>>
{
    int get() const
    {
        return 43;
    }

    HPX_DEFINE_COMPONENT_ACTION(templated_server_not_sent, get, get_action)
};

// the registration macros split their arguments at commas, so a type with a
// comma is passed through an alias
using templated_server_not_sent_type =
    hpx::components::component<templated_server_not_sent<int, long>>;
HPX_REGISTER_COMPONENT(
    templated_server_not_sent_type, templated_server_not_sent)

using templated_get_action = templated_server_not_sent<int, long>::get_action;
HPX_REGISTER_ACTION_DECLARATION(templated_get_action)
HPX_REGISTER_ACTION(templated_get_action)

#if defined(HPX_HAVE_CXX26_REFLECTION)
// actions defined by reflection alone are not registered by their macros
int reflected_not_sent(int i)
{
    return i;
}
HPX_ACTION(reflected_not_sent, reflected_not_sent_action)
HPX_REGISTER_ACTION(reflected_not_sent_action)

HPX_COMPONENT_ACTION(server_not_sent, get, reflected_get_action);
HPX_REGISTER_ACTION(reflected_get_action)
#endif

///////////////////////////////////////////////////////////////////////////////
template <typename Action>
void test_factory_registered(bool with_continuation)
{
    using hpx::actions::detail::action_registry;

    std::string const name = hpx::actions::detail::get_action_name<Action>();

    // the ids of all registered actions are assigned when the runtime starts,
    // so both calls throw if the factory of the action is missing
    std::unique_ptr<hpx::actions::base_action> act;
    try
    {
        act.reset(action_registry::create(
            action_registry::get_id(name), with_continuation));
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, name + ": " + e.what());
        return;
    }

    // the factory has to create the action it is registered for
    HPX_TEST_MSG(act != nullptr, name);
    if (act != nullptr)
    {
        HPX_TEST_EQ(std::strcmp(act->get_action_name(), name.c_str()), 0);
    }
}

template <typename Action>
void test_factory_registered()
{
    test_factory_registered<Action>(false);
    test_factory_registered<Action>(true);
}

int main()
{
    test_factory_registered<plain_not_sent_action>();
    test_factory_registered<server_not_sent::get_action>();
    test_factory_registered<templated_get_action>();
#if defined(HPX_HAVE_CXX26_REFLECTION)
    test_factory_registered<reflected_not_sent_action>();
    test_factory_registered<reflected_get_action>();
#endif

    return hpx::util::report_errors();
}
#endif
