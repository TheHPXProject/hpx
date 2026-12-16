//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/collectives/config/defines.hpp>

#include <hpx/assert.hpp>
#include <hpx/collectives/detail/communicator.hpp>
#include <hpx/collectives/detail/engine/engine.hpp>
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
#include <hpx/collectives/detail/engine/shm_state.hpp>
#endif
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/type_support.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
#include <unistd.h>
#endif

namespace hpx::collectives::detail::engine {

    // Named namespace (external linkage) so HPX action registration and
    // serialization produce a stable type identity across localities.
    struct setup_hello
    {
        std::uint32_t locality_id = 0;
        std::uint64_t incarnation_id = 0;
        std::uint64_t host_hash = 0;
        std::uint64_t host_hash2 = 0;
        std::uint8_t shm_requested = 0;
        std::uint32_t slot_size = 8192;
        std::uint32_t slot_depth = 16;

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & locality_id & incarnation_id & host_hash & host_hash2 &
                shm_requested & slot_size & slot_depth;
        }
    };
}    // namespace hpx::collectives::detail::engine

namespace hpx::traits {

    namespace communication {

        struct engine_setup_all_gather_tag;

        template <>
        struct communicator_data<engine_setup_all_gather_tag>
        {
            static char const* name() noexcept
            {
                static char const* const op_name = "engine_setup_all_gather";
                return op_name;
            }
        };
    }    // namespace communication

    template <typename Communicator>
    struct communication_operation<Communicator,
        communication::engine_setup_all_gather_tag>
    {
        template <typename Result, typename T>
        static Result get(Communicator& communicator, std::size_t which,
            std::size_t generation, T&& t)
        {
            return communicator.template handle_data<std::decay_t<T>>(
                communication::communicator_data<
                    communication::engine_setup_all_gather_tag>::name(),
                which, generation,
                [&t](auto& data, std::size_t idx) {
                    data[idx] = HPX_FORWARD(T, t);
                },
                [](auto& data, auto&, std::size_t) { return data; });
        }
    };
}    // namespace hpx::traits

namespace hpx::collectives::detail {

    collective_engine::~collective_engine() = default;

    bool collective_engine::direct_engine_enabled()
    {
        std::string const mode =
            hpx::get_config_entry("hpx.lcos.collectives.engine", "server");
        if (mode == "direct")
        {
            return true;
        }
        if (mode == "server")
        {
            return false;
        }
        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
            "collective_engine::direct_engine_enabled",
            "invalid hpx.lcos.collectives.engine setting '{}' (expected "
            "'server' or 'direct')",
            mode);
    }

    namespace {

        template <typename T>
        hpx::future<std::vector<T>> setup_all_gather(hpx::id_type const& id,
            std::size_t this_site, std::size_t generation, T value)
        {
            using action_type =
                communicator_server::communication_get_direct_action<
                    traits::communication::engine_setup_all_gather_tag,
                    hpx::future<std::vector<T>>, T>;

            return hpx::async(
                action_type(), id, this_site, generation, HPX_MOVE(value));
        }

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
        constexpr std::uint32_t min_shm_slot_size = 64;
        constexpr std::uint32_t max_shm_slot_size = 64U * 1024U * 1024U;
        constexpr std::uint32_t min_shm_slot_depth = 4;
        constexpr std::uint32_t max_shm_slot_depth = 1024;

        struct shm_config
        {
            bool enabled = true;
            std::uint32_t slot_size = 8192;
            std::uint32_t slot_depth = 16;
            std::string group;
        };

        std::string_view trim_ascii(std::string_view s) noexcept
        {
            while (!s.empty() &&
                std::isspace(static_cast<unsigned char>(s.front())))
            {
                s.remove_prefix(1);
            }
            while (!s.empty() &&
                std::isspace(static_cast<unsigned char>(s.back())))
            {
                s.remove_suffix(1);
            }
            return s;
        }

        bool parse_bool_config(std::string const& raw, char const* key)
        {
            std::string normalized(trim_ascii(raw));
            for (char& ch : normalized)
            {
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            }
            if (normalized == "1" || normalized == "true")
            {
                return true;
            }
            if (normalized == "0" || normalized == "false")
            {
                return false;
            }
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "collective_engine::read_shm_config",
                "invalid {} setting '{}' (expected '0', '1', 'false', or "
                "'true')",
                key, raw);
        }

        std::uint32_t parse_clamped_u32(std::string const& raw, char const* key,
            std::uint32_t min_val, std::uint32_t max_val)
        {
            std::string_view const sv = trim_ascii(raw);
            if (sv.empty())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "collective_engine::read_shm_config",
                    "invalid {} setting '{}' (expected a non-negative integer)",
                    key, raw);
            }

            std::uint64_t value = 0;
            auto const [ptr, ec] =
                std::from_chars(sv.data(), sv.data() + sv.size(), value);
            if (ec == std::errc::result_out_of_range)
            {
                if (ptr != sv.data() + sv.size())
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "collective_engine::read_shm_config",
                        "invalid {} setting '{}' (expected a non-negative "
                        "integer)",
                        key, raw);
                }
                return max_val;
            }
            if (ec != std::errc{} || ptr != sv.data() + sv.size())
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "collective_engine::read_shm_config",
                    "invalid {} setting '{}' (expected a non-negative integer)",
                    key, raw);
            }

            if (value < min_val)
            {
                return min_val;
            }
            if (value > max_val)
            {
                return max_val;
            }
            return static_cast<std::uint32_t>(value);
        }

        shm_config read_shm_config()
        {
            shm_config cfg{};
            cfg.enabled = parse_bool_config(
                hpx::get_config_entry(
                    "hpx.lcos.collectives.shared_memory", "1"),
                "hpx.lcos.collectives.shared_memory");
            cfg.slot_size = parse_clamped_u32(
                hpx::get_config_entry(
                    "hpx.lcos.collectives.shared_memory_slot_size", "8192"),
                "hpx.lcos.collectives.shared_memory_slot_size",
                min_shm_slot_size, max_shm_slot_size);
            cfg.slot_depth = parse_clamped_u32(
                hpx::get_config_entry(
                    "hpx.lcos.collectives.shared_memory_slot_depth", "16"),
                "hpx.lcos.collectives.shared_memory_slot_depth",
                min_shm_slot_depth, max_shm_slot_depth);
            cfg.group = hpx::get_config_entry(
                "hpx.lcos.collectives.shared_memory_group", "");

            if (cfg.enabled && cfg.group.empty())
            {
                char hostname[512]{};
                if (::gethostname(hostname, sizeof(hostname) - 1) == 0)
                {
                    hostname[sizeof(hostname) - 1] = '\0';
                    if (hostname[0] != '\0')
                    {
                        cfg.group = hostname;
                    }
                    else
                    {
                        cfg.enabled = false;
                    }
                }
                else
                {
                    cfg.enabled = false;
                }
            }

            return cfg;
        }

        std::uint64_t splitmix64(std::uint64_t x) noexcept
        {
            x += 0x9e3779b97f4a7c15ULL;
            x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
            return x ^ (x >> 31U);
        }

        // Two independent deterministic 64-bit hashes (independent of
        // std::hash so all processes agree across address spaces).
        std::pair<std::uint64_t, std::uint64_t> hash_node_group(
            std::string_view group) noexcept
        {
            std::uint64_t h1 = 0xcbf29ce484222325ULL;
            for (unsigned char const c : group)
            {
                h1 ^= static_cast<std::uint64_t>(c);
                h1 *= 0x100000001b3ULL;
            }
            h1 = splitmix64(h1 ^ static_cast<std::uint64_t>(group.size()));

            std::uint64_t h2 = 0x84222325cbf29ce4ULL ^
                (static_cast<std::uint64_t>(group.size()) *
                    0x9e3779b97f4a7c15ULL);
            for (auto it = group.rbegin(); it != group.rend(); ++it)
            {
                auto const c = static_cast<unsigned char>(*it);
                h2 = (h2 * 0x100000001b3ULL) ^
                    (static_cast<std::uint64_t>(c) + 0x9e3779b97f4a7c15ULL);
                h2 = (h2 << 13U) | (h2 >> 51U);
            }
            h2 = splitmix64(h2);

            return {h1, h2};
        }

        // Guarantees the leader unlinks the POSIX rendezvous name on every
        // path (normal completion, fallback, or setup exception).
        struct shm_unlink_guard
        {
            std::shared_ptr<shm_state> state;
            bool active = false;

            shm_unlink_guard() = default;
            shm_unlink_guard(
                std::shared_ptr<shm_state> s, bool should_unlink) noexcept
              : state(HPX_MOVE(s))
              , active(should_unlink && static_cast<bool>(state))
            {
            }

            shm_unlink_guard(shm_unlink_guard const&) = delete;
            shm_unlink_guard& operator=(shm_unlink_guard const&) = delete;

            shm_unlink_guard(shm_unlink_guard&& other) noexcept
              : state(HPX_MOVE(other.state))
              , active(other.active)
            {
                other.active = false;
            }

            shm_unlink_guard& operator=(shm_unlink_guard&& other) noexcept
            {
                if (this != &other)
                {
                    unlink_now();
                    state = HPX_MOVE(other.state);
                    active = other.active;
                    other.active = false;
                }
                return *this;
            }

            void unlink_now() noexcept
            {
                if (active && state)
                {
                    state->unlink_segment_name();
                    active = false;
                }
            }

            ~shm_unlink_guard() noexcept
            {
                unlink_now();
            }
        };
#endif

        engine::setup_hello make_setup_hello(bool is_root)
        {
            static std::atomic<std::uint64_t> next_incarnation{1};

            engine::setup_hello hello{};
            hello.locality_id = hpx::agas::get_locality_id();
            if (is_root)
            {
                hello.incarnation_id =
                    next_incarnation.fetch_add(1, std::memory_order_relaxed);
            }
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
            shm_config const cfg = read_shm_config();
            hello.slot_size = cfg.slot_size;
            hello.slot_depth = cfg.slot_depth;
            if (cfg.enabled && !cfg.group.empty())
            {
                auto const [h1, h2] = hash_node_group(cfg.group);
                hello.host_hash = h1;
                hello.host_hash2 = h2;
                hello.shm_requested = 1;
            }
#endif
            return hello;
        }
    }    // namespace

    void collective_engine::clear_pending_server_id() noexcept
    {
        hpx::id_type stale_id;
        {
            std::lock_guard lock(mutex_);
            stale_id = HPX_MOVE(pending_.server_id);
            pending_.server_id = hpx::id_type{};
        }
        // Destroy stale_id outside mutex_ so AGAS release never runs locked.
    }

    void collective_engine::finish_setup() noexcept
    {
        clear_pending_server_id();
        setup_ready_.store(true, std::memory_order_release);
    }

    hpx::shared_future<void> collective_engine::ensure_setup_async()
    {
        if (setup_ready_.load(std::memory_order_acquire))
        {
            return hpx::make_ready_future().share();
        }

        hpx::id_type server_id;
        engine::comm_key base_key{};
        engine::setup_hello hello{};
        std::uint32_t num_sites = 0;
        std::uint32_t this_site = 0;
        std::uint32_t root_site = 0;
        std::shared_ptr<hpx::promise<void>> setup_promise;
        hpx::shared_future<void> result;

        {
            std::lock_guard lock(mutex_);
            if (setup_ready_.load(std::memory_order_relaxed))
            {
                return hpx::make_ready_future().share();
            }
            if (setup_future_.valid())
            {
                return setup_future_;
            }

            setup_promise = std::make_shared<hpx::promise<void>>();
            result = setup_promise->get_future().share();
            setup_future_ = result;

            server_id = pending_.server_id;
            base_key = pending_.base_key;
            hello.locality_id = pending_.locality_id;
            hello.incarnation_id = pending_.incarnation_id;
            hello.host_hash = pending_.host_hash;
            hello.host_hash2 = pending_.host_hash2;
            hello.shm_requested = pending_.shm_requested;
            hello.slot_size = pending_.slot_size;
            hello.slot_depth = pending_.slot_depth;
            num_sites = num_sites_;
            this_site = this_site_;
            root_site = root_site_;
        }

        auto self = shared_from_this();
        try
        {
            // Round 1: exchange locality ids, root incarnation, and SHM
            // capabilities on the communicator's own server (generation 1).
            auto f1 =
                setup_all_gather(server_id, this_site, 1, HPX_MOVE(hello));

            // Run continuations asynchronously so they never execute under
            // communicator_server::mtx_.
            auto chain = f1.then(hpx::launch::async,
                [self, server_id = HPX_MOVE(server_id), base_key, num_sites,
                    this_site, root_site](
                    hpx::future<std::vector<engine::setup_hello>>&&
                        fut1) mutable -> hpx::future<void> {
                    auto const all_hellos = fut1.get();
                    if (all_hellos.size() != num_sites)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "collective_engine::ensure_setup_async",
                            "setup round 1 returned unexpected site count");
                    }

                    // Combine the root locality's stripped GID prefix with a
                    // monotonic per-locality incarnation so recycled
                    // communicator_server heap addresses never collide with
                    // retired registry keys or SHM names.
                    engine::comm_key const key{
                        base_key.msb, all_hellos[root_site].incarnation_id};

                    self->key_ = key;
                    self->site_to_locality_.resize(num_sites);
                    self->site_locality_ids_.resize(num_sites);

                    for (std::uint32_t s = 0; s < num_sites; ++s)
                    {
                        self->site_to_locality_[s] = all_hellos[s].locality_id;
                        self->site_locality_ids_[s] =
                            hpx::naming::get_id_from_locality_id(
                                all_hellos[s].locality_id);
                    }

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                    shm_topology topo{};
                    topo.comm = key;
                    topo.num_sites = num_sites;
                    topo.this_site = this_site;
                    topo.root_site = root_site;
                    topo.site_to_node.resize(num_sites);
                    topo.site_to_local_rank.resize(num_sites);

                    bool all_shm_requested = true;
                    std::uint32_t agreed_slot_size = all_hellos[0].slot_size;
                    std::uint32_t agreed_slot_depth = all_hellos[0].slot_depth;

                    std::map<std::pair<std::uint64_t, std::uint64_t>,
                        std::uint32_t>
                        host_to_node;

                    for (std::uint32_t s = 0; s < num_sites; ++s)
                    {
                        if (all_hellos[s].shm_requested != 1)
                        {
                            all_shm_requested = false;
                        }
                        agreed_slot_size = (std::min) (agreed_slot_size,
                            all_hellos[s].slot_size);
                        agreed_slot_depth = (std::min) (agreed_slot_depth,
                            all_hellos[s].slot_depth);

                        auto const host_key = std::make_pair(
                            all_hellos[s].host_hash, all_hellos[s].host_hash2);
                        auto [it, inserted] = host_to_node.emplace(host_key,
                            static_cast<std::uint32_t>(
                                topo.node_members.size()));
                        if (inserted)
                        {
                            topo.node_leaders.push_back(s);
                            topo.node_members.emplace_back();
                        }

                        std::uint32_t const node_id = it->second;
                        auto& members = topo.node_members[node_id];
                        topo.site_to_node[s] = node_id;
                        topo.site_to_local_rank[s] =
                            static_cast<std::uint32_t>(members.size());
                        members.push_back(s);
                    }

                    topo.num_nodes =
                        static_cast<std::uint32_t>(topo.node_members.size());
                    topo.this_node = topo.site_to_node[this_site];
                    topo.root_node = topo.site_to_node[root_site];
                    topo.local_rank = topo.site_to_local_rank[this_site];
                    topo.local_size = static_cast<std::uint32_t>(
                        topo.node_members[topo.this_node].size());
                    topo.slot_size =
                        static_cast<std::size_t>(std::clamp(agreed_slot_size,
                            min_shm_slot_size, max_shm_slot_size));
                    topo.slot_depth =
                        static_cast<std::size_t>(std::clamp(agreed_slot_depth,
                            min_shm_slot_depth, max_shm_slot_depth));

                    // Nodes are assigned in order of first appearance, so
                    // site_to_node is non-decreasing iff every node's members
                    // form a contiguous ascending range.
                    bool nodes_contiguous = true;
                    for (std::uint32_t s = 1; s < num_sites; ++s)
                    {
                        if (topo.site_to_node[s] < topo.site_to_node[s - 1])
                        {
                            nodes_contiguous = false;
                            break;
                        }
                    }
                    topo.nodes_contiguous = nodes_contiguous;

                    bool has_multi_rank_node = false;
                    bool distinct_localities_on_nodes = true;
                    for (auto const& members : topo.node_members)
                    {
                        if (members.size() >= 2)
                        {
                            has_multi_rank_node = true;
                        }
                        std::unordered_set<std::uint32_t> seen_localities;
                        seen_localities.reserve(members.size());
                        for (std::uint32_t const s : members)
                        {
                            if (!seen_localities
                                    .insert(all_hellos[s].locality_id)
                                    .second)
                            {
                                distinct_localities_on_nodes = false;
                                break;
                            }
                        }
                        if (!distinct_localities_on_nodes)
                        {
                            break;
                        }
                    }

                    bool const want_shm = all_shm_requested &&
                        has_multi_rank_node && distinct_localities_on_nodes;

                    if (!want_shm)
                    {
                        self->finish_setup();
                        return hpx::make_ready_future();
                    }

                    std::shared_ptr<shm_state> local_shm;
                    if (topo.local_size >= 2 && topo.local_rank == 0)
                    {
                        local_shm = shm_state::create_leader(topo);
                    }
                    else if (topo.local_size == 1)
                    {
                        try
                        {
                            local_shm = shm_state::create_singleton_node(topo);
                        }
                        catch (...)
                        {
                            local_shm.reset();
                        }
                    }

                    std::uint8_t const leader_ok =
                        ((topo.local_size >= 2 && topo.local_rank > 0) ||
                            local_shm != nullptr) ?
                        1 :
                        0;

                    shm_unlink_guard guard(
                        HPX_MOVE(local_shm), topo.local_rank == 0);

                    // Round 2: synchronize leader segment creation before
                    // followers open segments (generation 2).
                    auto f2 = setup_all_gather<std::uint8_t>(
                        server_id, this_site, 2, leader_ok);

                    return f2.then(hpx::launch::async,
                        [self = HPX_MOVE(self), server_id = HPX_MOVE(server_id),
                            topo = HPX_MOVE(topo), guard = HPX_MOVE(guard),
                            this_site, num_sites](
                            hpx::future<std::vector<std::uint8_t>>&&
                                fut2) mutable -> hpx::future<void> {
                            auto const leader_results = fut2.get();
                            bool const all_leaders_ok =
                                leader_results.size() == num_sites &&
                                std::all_of(leader_results.begin(),
                                    leader_results.end(),
                                    [](std::uint8_t const x) {
                                        return x == 1;
                                    });

                            if (all_leaders_ok && topo.local_size >= 2 &&
                                topo.local_rank > 0)
                            {
                                guard.state = shm_state::attach_follower(topo);
                            }

                            std::uint8_t const attach_ok =
                                (all_leaders_ok && guard.state != nullptr) ? 1 :
                                                                             0;

                            // Round 3: agree globally on attachment before
                            // leaders unlink segment names (generation 3).
                            auto f3 = setup_all_gather<std::uint8_t>(
                                server_id, this_site, 3, attach_ok);

                            return f3.then(hpx::launch::async,
                                [self = HPX_MOVE(self), topo = HPX_MOVE(topo),
                                    guard = HPX_MOVE(guard), num_sites](
                                    hpx::future<std::vector<std::uint8_t>>&&
                                        fut3) mutable -> void {
                                    auto const attach_results = fut3.get();
                                    guard.unlink_now();

                                    bool const all_attached =
                                        attach_results.size() == num_sites &&
                                        std::all_of(attach_results.begin(),
                                            attach_results.end(),
                                            [](std::uint8_t const x) {
                                                return x == 1;
                                            });

                                    if (all_attached && guard.state)
                                    {
                                        self->shm_ = HPX_MOVE(guard.state);
                                        self->nodes_contiguous_ =
                                            topo.nodes_contiguous;
                                        self->this_node_ = topo.this_node;
                                        self->root_node_ = topo.root_node;
                                        self->node_leaders_ =
                                            HPX_MOVE(topo.node_leaders);
                                    }
                                    else
                                    {
                                        guard.state.reset();
                                    }

                                    self->finish_setup();
                                });
                        });
#else
                    HPX_UNUSED(server_id);
                    HPX_UNUSED(this_site);
                    self->finish_setup();
                    return hpx::make_ready_future();
#endif
                });

            HPX_UNUSED(chain.then(hpx::launch::sync,
                [self, setup_promise](hpx::future<void>&& done) mutable {
                    try
                    {
                        done.get();
                        setup_promise->set_value();
                    }
                    catch (...)
                    {
                        self->clear_pending_server_id();
                        setup_promise->set_exception(std::current_exception());
                    }
                }));
        }
        catch (...)
        {
            clear_pending_server_id();
            if (!result.is_ready())
            {
                setup_promise->set_exception(std::current_exception());
            }
        }

        return result;
    }

    hpx::future<communicator> collective_engine::attach_async_future(
        communicator c)
    {
        if (!c.valid())
        {
            return hpx::make_ready_future(HPX_MOVE(c));
        }
        if (c.has_exception())
        {
            return hpx::make_exceptional_future<communicator>(
                c.get_exception_ptr());
        }

        return detail::then_on_communicator(
            c, [](communicator&& target) -> hpx::future<communicator> {
                try
                {
                    hpx::id_type const id = target.get_id();
                    auto const [num_sites_raw, this_site_raw, root_site_raw] =
                        target.get_info_ex();

                    if (num_sites_raw.is_default() || num_sites_raw <= 1)
                    {
                        return hpx::make_ready_future(HPX_MOVE(target));
                    }

                    if (this_site_raw.is_default() ||
                        this_site_raw >= num_sites_raw ||
                        root_site_raw >= num_sites_raw)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                            "collective_engine::attach_async",
                            "communicator has invalid site metadata");
                    }

                    if (static_cast<std::size_t>(num_sites_raw) >
                        (std::numeric_limits<std::uint32_t>::max)())
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "collective_engine::attach_async",
                            "communicator site count exceeds engine limit");
                    }

                    auto const num_sites =
                        static_cast<std::uint32_t>(num_sites_raw);
                    auto const this_site =
                        static_cast<std::uint32_t>(this_site_raw);
                    auto const root_site =
                        static_cast<std::uint32_t>(root_site_raw);

                    // Capture INI/SHM settings and root incarnation at
                    // create_communicator time so later config edits do not
                    // affect this communicator when lazy setup runs.
                    engine::setup_hello const hello =
                        make_setup_hello(this_site == root_site);
                    auto const base_key = engine::comm_key::from_id(id);

                    auto engine = std::shared_ptr<collective_engine>(
                        new collective_engine());
                    engine->num_sites_ = num_sites;
                    engine->this_site_ = this_site;
                    engine->root_site_ = root_site;
                    engine->pending_.server_id = id;
                    engine->pending_.base_key = base_key;
                    engine->pending_.locality_id = hello.locality_id;
                    engine->pending_.incarnation_id = hello.incarnation_id;
                    engine->pending_.host_hash = hello.host_hash;
                    engine->pending_.host_hash2 = hello.host_hash2;
                    engine->pending_.shm_requested = hello.shm_requested;
                    engine->pending_.slot_size = hello.slot_size;
                    engine->pending_.slot_depth = hello.slot_depth;

                    target.get_extra_data<communicator_data>().engine_ =
                        HPX_MOVE(engine);
                    return hpx::make_ready_future(HPX_MOVE(target));
                }
                catch (...)
                {
                    return hpx::make_exceptional_future<communicator>(
                        std::current_exception());
                }
            });
    }

    communicator collective_engine::attach_async(communicator c)
    {
        if (!c.valid() || c.has_exception())
        {
            return c;
        }
        return communicator(attach_async_future(HPX_MOVE(c)));
    }

    communicator collective_engine::attach_sync(communicator c)
    {
        if (!c.valid())
        {
            return c;
        }
        // Setup runs lazily on the first valid collective so root sites can
        // construct a communicator synchronously before spawning peer sites.
        return attach_async_future(HPX_MOVE(c)).get();
    }

    std::uint64_t collective_engine::resolve_generation(
        generation_arg gen, char const* op_name)
    {
        std::lock_guard lock(mutex_);
        if (gen.is_default())
        {
            // Reserve ~uint64_t{0} for SHM slot writing_state sentinel.
            if (high_water_ >= (std::numeric_limits<std::uint64_t>::max)() - 1)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                    "collective generation counter exhausted");
            }
            automatic_ = true;
            ++high_water_;
            if (high_water_ == contiguous_gen_ + 1)
            {
                contiguous_gen_ = high_water_;
            }
            else
            {
                seen_above_watermark_.insert(high_water_);
            }
            return high_water_;
        }

        if (gen == 0)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                "the generation number must not be zero");
        }

        if (automatic_)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                "cannot pass explicit generation after automatic generation");
        }

        auto const value = static_cast<std::uint64_t>(gen);
        if (value == (std::numeric_limits<std::uint64_t>::max)())
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter, op_name,
                "generation number exceeds engine limit");
        }

        if (value <= contiguous_gen_ ||
            seen_above_watermark_.find(value) != seen_above_watermark_.end())
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status, op_name,
                "duplicate or retired collective generation");
        }

        if (value == contiguous_gen_ + 1)
        {
            contiguous_gen_ = value;
            while (!seen_above_watermark_.empty() &&
                *seen_above_watermark_.begin() == contiguous_gen_ + 1)
            {
                seen_above_watermark_.erase(seen_above_watermark_.begin());
                ++contiguous_gen_;
            }
        }
        else
        {
            seen_above_watermark_.insert(value);
        }

        if (value > high_water_)
        {
            high_water_ = value;
        }
        return value;
    }

    namespace {

        engine::program make_program(engine::op_kind kind, std::uint32_t n,
            std::uint32_t me, std::uint32_t root)
        {
            using engine::op_kind;
            switch (kind)
            {
            case op_kind::barrier:
                return engine::dissemination_barrier(n, me);
            case op_kind::broadcast:
                return engine::binomial_broadcast(n, me, root);
            case op_kind::reduce:
            case op_kind::gather:
                return engine::star_gather(n, me, root);
            case op_kind::all_reduce:
                return engine::recursive_multiplying(n, me);
            case op_kind::all_gather:
            case op_kind::all_to_all:
                return engine::all_pairs(n, me, kind == op_kind::all_to_all);
            case op_kind::scatter:
                return engine::star_scatter(n, me, root);
            case op_kind::inclusive_scan:
                return engine::kogge_stone_inclusive_scan(n, me);
            case op_kind::exclusive_scan:
                return engine::kogge_stone_exclusive_scan(n, me);
            }
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "collective_engine::program_for", "unknown collective");
        }

        template <typename Cache>
        std::shared_ptr<engine::program const> get_program(Cache& cache,
            engine::op_kind kind, std::uint32_t n, std::uint32_t me,
            std::uint32_t root)
        {
            auto& entry = cache[kind];
            if (!entry)
            {
                entry = std::make_shared<engine::program const>(
                    make_program(kind, n, me, root));
            }
            return entry;
        }
    }    // namespace

    std::shared_ptr<engine::program const> collective_engine::program_for(
        engine::op_kind kind)
    {
        std::lock_guard lock(mutex_);
        return get_program(programs_, kind, num_sites_, this_site_, root_site_);
    }

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
    std::shared_ptr<engine::program const>
    collective_engine::leader_program_for(engine::op_kind kind)
    {
        HPX_ASSERT(has_shm() && this_node_ < node_leaders_.size() &&
            node_leaders_[this_node_] == this_site_);
        std::lock_guard lock(mutex_);
        return get_program(
            leader_programs_, kind, num_nodes(), this_node_, root_node_);
    }
#endif
}    // namespace hpx::collectives::detail

#endif    // !HPX_COMPUTE_DEVICE_CODE
