//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace hpx::collectives;

// External-linkage payload and functor types so HPX action registration sees
// stable type identities across localities.
struct pair_val
{
    int a = 0;
    double b = 0.0;

    bool operator==(pair_val const&) const noexcept = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & a & b;
    }
};

static_assert(std::is_trivially_copyable_v<pair_val>);

struct double_vec_sum
{
    std::vector<double> operator()(
        std::vector<double> const& lhs, std::vector<double> const& rhs) const
    {
        std::size_t const n = (std::max) (lhs.size(), rhs.size());
        std::vector<double> out(n, 0.0);
        for (std::size_t i = 0; i != lhs.size(); ++i)
        {
            out[i] += lhs[i];
        }
        for (std::size_t i = 0; i != rhs.size(); ++i)
        {
            out[i] += rhs[i];
        }
        return out;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// Associative and commutative string combiner that preserves every contributed
// token (catching dropped or duplicated sites regardless of reduction order).
struct string_merge_sorted
{
    static void split_tokens(
        std::string const& s, std::vector<std::string>& out)
    {
        std::size_t pos = 0;
        while (pos <= s.size())
        {
            std::size_t const next = s.find(',', pos);
            if (next == std::string::npos)
            {
                if (pos < s.size())
                {
                    out.push_back(s.substr(pos));
                }
                break;
            }
            if (next > pos)
            {
                out.push_back(s.substr(pos, next - pos));
            }
            pos = next + 1;
        }
    }

    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        std::vector<std::string> tokens;
        split_tokens(lhs, tokens);
        split_tokens(rhs, tokens);
        std::sort(tokens.begin(), tokens.end());

        std::string out;
        for (std::size_t i = 0; i != tokens.size(); ++i)
        {
            if (i != 0)
            {
                out += ',';
            }
            out += tokens[i];
        }
        return out;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// Associative non-commutative concatenation to verify exact left-to-right site
// order in reduce_here, inclusive_scan, and exclusive_scan.
struct string_concat
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        return lhs + "-" + rhs;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// Associative non-commutative concatenation for all_reduce (M1).
struct string_pipe_concat
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        return lhs + "|" + rhs;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// M8: Lvalue-taking reduction operators.
struct lvalue_rhs_plus
{
    int operator()(int a, int& b) const noexcept
    {
        return a + b;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

struct lvalue_lhs_plus
{
    int operator()(int& a, int b) const noexcept
    {
        return a + b;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// M9: Move-only item for flat and nested move-only payload checks.
struct move_only_item
{
    int value = 0;

    move_only_item() = default;
    explicit move_only_item(int const v) noexcept
      : value(v)
    {
    }

    move_only_item(move_only_item const&) = delete;
    move_only_item& operator=(move_only_item const&) = delete;
    move_only_item(move_only_item&&) noexcept = default;
    move_only_item& operator=(move_only_item&&) noexcept = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

static_assert(!std::is_copy_constructible_v<move_only_item>);
static_assert(!hpx::collectives::detail::engine::is_truly_copy_constructible_v<
    std::vector<move_only_item>>);

namespace {

    constexpr std::size_t small_vec_elems = 4;
    // 2048 doubles = 16 KiB > default 8 KiB SHM slot, forcing SHM overflow.
    constexpr std::size_t large_vec_elems = 2048;

    generation_arg make_gen(bool const use_explicit, std::size_t& counter)
    {
        if (use_explicit)
        {
            return generation_arg(++counter);
        }
        return generation_arg();
    }

    template <typename T>
    void expect_bad_parameter(hpx::future<T>&& f)
    {
        try
        {
            f.get();
            HPX_TEST(false);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }

    std::vector<double> make_double_vec(
        std::uint32_t const site, std::size_t const count, int const tag)
    {
        std::vector<double> v(count);
        for (std::size_t i = 0; i != count; ++i)
        {
            v[i] = static_cast<double>(site + 1) +
                static_cast<double>((i + static_cast<std::size_t>(tag)) % 17) *
                    0.25;
        }
        return v;
    }

    void check_double_vec(
        std::vector<double> const& actual, std::vector<double> const& expected)
    {
        HPX_TEST_EQ(actual.size(), expected.size());
        for (std::size_t i = 0; i != expected.size(); ++i)
        {
            HPX_TEST_EQ(actual[i], expected[i]);
        }
    }

    void run_all_ten_collectives_pass(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root, bool const use_explicit, std::size_t& gen_ctr)
    {
        int const pass_tag = use_explicit ? 1 : 2;
        int const n_int = static_cast<int>(num_sites);

        // 1. all_reduce: int sum, bool OR/AND, small vec, large overflow vec,
        //    and non-trivial std::string.
        {
            int const val = static_cast<int>(site) + pass_tag;
            int const res = all_reduce(comm, val, std::plus<int>{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                .get();
            int const expected = n_int * (n_int - 1) / 2 + n_int * pass_tag;
            HPX_TEST_EQ(res, expected);
        }
        {
            bool const res_or_true =
                all_reduce(comm, site == num_sites - 1, std::logical_or<bool>{},
                    this_site_arg(site), make_gen(use_explicit, gen_ctr))
                    .get();
            HPX_TEST_EQ(res_or_true, true);

            bool const res_or_false =
                all_reduce(comm, false, std::logical_or<bool>{},
                    this_site_arg(site), make_gen(use_explicit, gen_ctr))
                    .get();
            HPX_TEST_EQ(res_or_false, false);

            bool const res_and_false =
                all_reduce(comm, site != 0, std::logical_and<bool>{},
                    this_site_arg(site), make_gen(use_explicit, gen_ctr))
                    .get();
            HPX_TEST_EQ(res_and_false, false);

            bool const res_and_true =
                all_reduce(comm, true, std::logical_and<bool>{},
                    this_site_arg(site), make_gen(use_explicit, gen_ctr))
                    .get();
            HPX_TEST_EQ(res_and_true, true);
        }
        {
            auto const res = all_reduce(comm,
                make_double_vec(site, small_vec_elems, pass_tag),
                double_vec_sum{}, this_site_arg(site),
                make_gen(use_explicit, gen_ctr))
                                 .get();
            std::vector<double> expected(small_vec_elems, 0.0);
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                expected = double_vec_sum{}(
                    expected, make_double_vec(s, small_vec_elems, pass_tag));
            }
            check_double_vec(res, expected);
        }
        {
            auto const res = all_reduce(comm,
                make_double_vec(site, large_vec_elems, pass_tag),
                double_vec_sum{}, this_site_arg(site),
                make_gen(use_explicit, gen_ctr))
                                 .get();
            std::vector<double> expected(large_vec_elems, 0.0);
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                expected = double_vec_sum{}(
                    expected, make_double_vec(s, large_vec_elems, pass_tag));
            }
            check_double_vec(res, expected);
        }
        {
            std::string const val =
                "s" + std::to_string(site) + "_p" + std::to_string(pass_tag);
            std::string const res = all_reduce(comm, val, string_merge_sorted{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                        .get();
            std::string expected = "s0_p" + std::to_string(pass_tag);
            for (std::uint32_t s = 1; s != num_sites; ++s)
            {
                expected = string_merge_sorted{}(expected,
                    "s" + std::to_string(s) + "_p" + std::to_string(pass_tag));
            }
            HPX_TEST_EQ(res, expected);
        }
        // M1: Non-commutative associative all_reduce yields exact left-to-right
        // fold ("s0|s1|...") across all site counts (including non-powers of 2).
        {
            std::string const val = "s" + std::to_string(site);
            std::string const res = all_reduce(comm, val, string_pipe_concat{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                        .get();
            std::string expected = "s0";
            for (std::uint32_t s = 1; s != num_sites; ++s)
            {
                expected += "|s" + std::to_string(s);
            }
            HPX_TEST_EQ(res, expected);
        }

        // 2. reduce_here / reduce_there: int, bool, std::string,
        //    std::vector<double>.
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            int const val = static_cast<int>(site) + 10 * pass_tag;
            if (site == root)
            {
                int const res = reduce_here(
                    comm, val, std::plus<int>{}, this_site_arg(site), g)
                                    .get();
                int const expected =
                    n_int * (n_int - 1) / 2 + n_int * 10 * pass_tag;
                HPX_TEST_EQ(res, expected);
            }
            else
            {
                reduce_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            bool const val = (site == root);
            if (site == root)
            {
                bool const res = reduce_here(
                    comm, val, std::logical_or<bool>{}, this_site_arg(site), g)
                                     .get();
                HPX_TEST_EQ(res, true);
            }
            else
            {
                reduce_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            std::string const val =
                "r" + std::to_string(site) + "_" + std::to_string(pass_tag);
            if (site == root)
            {
                std::string const res = reduce_here(
                    comm, val, string_concat{}, this_site_arg(site), g)
                                            .get();
                std::string expected = "r0_" + std::to_string(pass_tag);
                for (std::uint32_t s = 1; s != num_sites; ++s)
                {
                    expected += "-r" + std::to_string(s) + "_" +
                        std::to_string(pass_tag);
                }
                HPX_TEST_EQ(res, expected);
            }
            else
            {
                reduce_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            auto const val =
                make_double_vec(site, small_vec_elems, pass_tag + 3);
            if (site == root)
            {
                auto const res = reduce_here(
                    comm, val, double_vec_sum{}, this_site_arg(site), g)
                                     .get();
                std::vector<double> expected(small_vec_elems, 0.0);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected = double_vec_sum{}(expected,
                        make_double_vec(s, small_vec_elems, pass_tag + 3));
                }
                check_double_vec(res, expected);
            }
            else
            {
                reduce_there(comm, val, this_site_arg(site), g).get();
            }
        }

        // 3. broadcast_to / broadcast_from: int, bool, large vector,
        //    std::string.
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            int const expected = 1000 + static_cast<int>(root) * 10 + pass_tag;
            int const res = (site == root) ?
                broadcast_to(comm, expected, this_site_arg(site), g).get() :
                broadcast_from<int>(comm, this_site_arg(site), g).get();
            HPX_TEST_EQ(res, expected);
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            bool const expected = (pass_tag % 2 == 1);
            bool const res = (site == root) ?
                broadcast_to(comm, expected, this_site_arg(site), g).get() :
                broadcast_from<bool>(comm, this_site_arg(site), g).get();
            HPX_TEST_EQ(res, expected);
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            auto const expected =
                make_double_vec(root, large_vec_elems, pass_tag + 5);
            auto const res = (site == root) ?
                broadcast_to(comm, expected, this_site_arg(site), g).get() :
                broadcast_from<std::vector<double>>(
                    comm, this_site_arg(site), g)
                    .get();
            check_double_vec(res, expected);
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            std::string const expected = "bcast_root_" + std::to_string(root) +
                "_pass_" + std::to_string(pass_tag);
            std::string const res = (site == root) ?
                broadcast_to(comm, expected, this_site_arg(site), g).get() :
                broadcast_from<std::string>(comm, this_site_arg(site), g).get();
            HPX_TEST_EQ(res, expected);
        }

        // 4. gather_here / gather_there: int, bool, std::string,
        //    std::vector<double>.
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            int const val = static_cast<int>(site) * 10 + pass_tag;
            if (site == root)
            {
                auto const res =
                    gather_here(comm, val, this_site_arg(site), g).get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    HPX_TEST_EQ(res[s], static_cast<int>(s) * 10 + pass_tag);
                }
            }
            else
            {
                gather_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            bool const val =
                ((site + static_cast<std::uint32_t>(pass_tag)) % 2 == 0);
            if (site == root)
            {
                auto const res =
                    gather_here(comm, val, this_site_arg(site), g).get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    bool const exp =
                        ((s + static_cast<std::uint32_t>(pass_tag)) % 2 == 0);
                    HPX_TEST_EQ(static_cast<bool>(res[s]), exp);
                }
            }
            else
            {
                gather_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            std::string const val =
                "g_" + std::to_string(site) + "_" + std::to_string(pass_tag);
            if (site == root)
            {
                auto const res =
                    gather_here(comm, val, this_site_arg(site), g).get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    HPX_TEST_EQ(res[s],
                        "g_" + std::to_string(s) + "_" +
                            std::to_string(pass_tag));
                }
            }
            else
            {
                gather_there(comm, val, this_site_arg(site), g).get();
            }
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            auto const val =
                make_double_vec(site, small_vec_elems, pass_tag + 7);
            if (site == root)
            {
                auto const res =
                    gather_here(comm, val, this_site_arg(site), g).get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    check_double_vec(res[s],
                        make_double_vec(s, small_vec_elems, pass_tag + 7));
                }
            }
            else
            {
                gather_there(comm, val, this_site_arg(site), g).get();
            }
        }

        // 5. all_gather: int, bool, std::string, trivially-copyable pair_val.
        {
            int const val = static_cast<int>(site) * 7 + pass_tag;
            auto const res = all_gather(
                comm, val, this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(res[s], static_cast<int>(s) * 7 + pass_tag);
            }
        }
        {
            bool const val =
                ((site + static_cast<std::uint32_t>(pass_tag)) % 2 == 1);
            auto const res = all_gather(
                comm, val, this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                bool const exp =
                    ((s + static_cast<std::uint32_t>(pass_tag)) % 2 == 1);
                HPX_TEST_EQ(static_cast<bool>(res[s]), exp);
            }
        }
        {
            std::string const val =
                "ag_" + std::to_string(site) + "_" + std::to_string(pass_tag);
            auto const res = all_gather(
                comm, val, this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                HPX_TEST_EQ(res[s],
                    "ag_" + std::to_string(s) + "_" + std::to_string(pass_tag));
            }
        }
        {
            pair_val const val{static_cast<int>(site) * 3 + pass_tag,
                static_cast<double>(site) +
                    0.5 * static_cast<double>(pass_tag)};
            auto const res = all_gather(
                comm, val, this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                pair_val const exp{static_cast<int>(s) * 3 + pass_tag,
                    static_cast<double>(s) +
                        0.5 * static_cast<double>(pass_tag)};
                HPX_TEST_EQ(res[s].a, exp.a);
                HPX_TEST_EQ(res[s].b, exp.b);
                HPX_TEST(res[s] == exp);
            }
        }

        // 6. scatter_to / scatter_from: int, bool, std::string.
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            int res = 0;
            if (site == root)
            {
                std::vector<int> data(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    data[s] = static_cast<int>(root * 100 + s * 5) + pass_tag;
                }
                res = scatter_to(comm, std::move(data), this_site_arg(site), g)
                          .get();
            }
            else
            {
                res = scatter_from<int>(comm, this_site_arg(site), g).get();
            }
            HPX_TEST_EQ(
                res, static_cast<int>(root * 100 + site * 5) + pass_tag);
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            bool res = false;
            if (site == root)
            {
                std::vector<bool> data(num_sites, false);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    data[s] =
                        ((s + root + static_cast<std::uint32_t>(pass_tag)) %
                                2 ==
                            0);
                }
                res = scatter_to(comm, std::move(data), this_site_arg(site), g)
                          .get();
            }
            else
            {
                res = scatter_from<bool>(comm, this_site_arg(site), g).get();
            }
            bool const exp =
                ((site + root + static_cast<std::uint32_t>(pass_tag)) % 2 == 0);
            HPX_TEST_EQ(res, exp);
        }
        {
            auto const g = make_gen(use_explicit, gen_ctr);
            std::string res;
            if (site == root)
            {
                std::vector<std::string> data;
                data.reserve(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    data.push_back("sc_" + std::to_string(root) + "_" +
                        std::to_string(s) + "_" + std::to_string(pass_tag));
                }
                res = scatter_to(comm, std::move(data), this_site_arg(site), g)
                          .get();
            }
            else
            {
                res = scatter_from<std::string>(comm, this_site_arg(site), g)
                          .get();
            }
            HPX_TEST_EQ(res,
                "sc_" + std::to_string(root) + "_" + std::to_string(site) +
                    "_" + std::to_string(pass_tag));
        }

        // 7. all_to_all: int, bool, std::string.
        {
            std::vector<int> send(num_sites);
            for (std::uint32_t dst = 0; dst != num_sites; ++dst)
            {
                send[dst] =
                    static_cast<int>(site * 100 + dst) + pass_tag * 1000;
            }
            auto const res = all_to_all(comm, std::move(send),
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t src = 0; src != num_sites; ++src)
            {
                HPX_TEST_EQ(res[src],
                    static_cast<int>(src * 100 + site) + pass_tag * 1000);
            }
        }
        {
            std::vector<bool> send(num_sites, false);
            for (std::uint32_t dst = 0; dst != num_sites; ++dst)
            {
                send[dst] =
                    (((site + 2 * dst + static_cast<std::uint32_t>(pass_tag)) %
                         3) == 0);
            }
            auto const res = all_to_all(comm, std::move(send),
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t src = 0; src != num_sites; ++src)
            {
                bool const exp =
                    (((src + 2 * site + static_cast<std::uint32_t>(pass_tag)) %
                         3) == 0);
                HPX_TEST_EQ(static_cast<bool>(res[src]), exp);
            }
        }
        {
            std::vector<std::string> send;
            send.reserve(num_sites);
            for (std::uint32_t dst = 0; dst != num_sites; ++dst)
            {
                send.push_back("a2a_" + std::to_string(site) + "_to_" +
                    std::to_string(dst) + "_" + std::to_string(pass_tag));
            }
            auto const res = all_to_all(comm, std::move(send),
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                 .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t src = 0; src != num_sites; ++src)
            {
                HPX_TEST_EQ(res[src],
                    "a2a_" + std::to_string(src) + "_to_" +
                        std::to_string(site) + "_" + std::to_string(pass_tag));
            }
        }

        // 8. inclusive_scan: int sum and non-commutative std::string concat.
        {
            int const val = static_cast<int>(site) + pass_tag;
            int const res = inclusive_scan(comm, val, std::plus<int>{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                .get();
            int expected = 0;
            for (std::uint32_t s = 0; s <= site; ++s)
            {
                expected += static_cast<int>(s) + pass_tag;
            }
            HPX_TEST_EQ(res, expected);
        }
        {
            std::string const val =
                "S" + std::to_string(site) + "_" + std::to_string(pass_tag);
            std::string const res = inclusive_scan(comm, val, string_concat{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                        .get();
            std::string expected = "S0_" + std::to_string(pass_tag);
            for (std::uint32_t s = 1; s <= site; ++s)
            {
                expected +=
                    "-S" + std::to_string(s) + "_" + std::to_string(pass_tag);
            }
            HPX_TEST_EQ(res, expected);
        }

        // 9. exclusive_scan without init: int multiplication on [2, 3, 4, ...]
        //    and non-commutative std::string.
        {
            int const val = static_cast<int>(site) + 2;
            int const res = exclusive_scan(comm, val, std::multiplies<int>{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                .get();
            int expected = 0;
            if (site > 0)
            {
                expected = 1;
                for (std::uint32_t s = 0; s != site; ++s)
                {
                    expected *= static_cast<int>(s) + 2;
                }
            }
            HPX_TEST_EQ(res, expected);
        }
        {
            std::string const val =
                "E" + std::to_string(site) + "_" + std::to_string(pass_tag);
            std::string const res = exclusive_scan(comm, val, string_concat{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                        .get();
            std::string expected;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                if (s != 0)
                {
                    expected += '-';
                }
                expected +=
                    "E" + std::to_string(s) + "_" + std::to_string(pass_tag);
            }
            HPX_TEST_EQ(res, expected);
        }

        // 10. exclusive_scan with init: int multiplication with init = 5 and
        //     std::string with init = "I".
        {
            int const val = static_cast<int>(site) + 2;
            int const res = exclusive_scan(comm, val, 5, std::multiplies<int>{},
                this_site_arg(site), make_gen(use_explicit, gen_ctr))
                                .get();
            int expected = 5;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected *= static_cast<int>(s) + 2;
            }
            HPX_TEST_EQ(res, expected);
        }
        {
            std::string const val =
                "X" + std::to_string(site) + "_" + std::to_string(pass_tag);
            std::string const res =
                exclusive_scan(comm, val, std::string("I"), string_concat{},
                    this_site_arg(site), make_gen(use_explicit, gen_ctr))
                    .get();
            std::string expected = "I";
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected +=
                    "-X" + std::to_string(s) + "_" + std::to_string(pass_tag);
            }
            HPX_TEST_EQ(res, expected);
        }

        // 11. barrier.
        barrier(comm, this_site_arg(site), make_gen(use_explicit, gen_ctr))
            .get();
    }

    void run_generation_and_root_errors(communicator const& comm_gen,
        communicator const& comm_root, std::uint32_t const num_sites,
        std::uint32_t const site)
    {
        // Default (auto) generation succeeds, then an explicit generation on
        // the same communicator must be rejected with bad_parameter.
        barrier(comm_gen, this_site_arg(site)).get();
        expect_bad_parameter(
            barrier(comm_gen, this_site_arg(site), generation_arg(10)));

        // Root-role enforcement on a communicator rooted at site 0.
        if (site != 0)
        {
            expect_bad_parameter(broadcast_to(
                comm_root, 42, this_site_arg(site), generation_arg(1)));
            expect_bad_parameter(reduce_here(comm_root, 42, std::plus<int>{},
                this_site_arg(site), generation_arg(2)));
            expect_bad_parameter(gather_here(
                comm_root, 42, this_site_arg(site), generation_arg(3)));
            expect_bad_parameter(
                scatter_to(comm_root, std::vector<int>(num_sites, 1),
                    this_site_arg(site), generation_arg(4)));
        }
        else
        {
            expect_bad_parameter(broadcast_from<int>(
                comm_root, this_site_arg(site), generation_arg(1)));
            expect_bad_parameter(reduce_there(
                comm_root, 42, this_site_arg(site), generation_arg(2)));
            expect_bad_parameter(gather_there(
                comm_root, 42, this_site_arg(site), generation_arg(3)));
            expect_bad_parameter(scatter_from<int>(
                comm_root, this_site_arg(site), generation_arg(4)));
        }

        // Rejected role calls must leave the communicator healthy.
        barrier(comm_root, this_site_arg(site), generation_arg(100)).get();
    }

    // M8: Lvalue-taking reduction operators across all_reduce, reduce_here,
    // inclusive_scan, exclusive_scan, and exclusive_scan_init.
    void run_lvalue_operator_checks(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root)
    {
        auto const eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);

        int const n_int = static_cast<int>(num_sites);
        int const s_int = static_cast<int>(site);
        int const sum_all = n_int * (n_int + 1) / 2;
        int const inc_prefix = (s_int + 1) * (s_int + 2) / 2;
        int const exc_prefix = s_int * (s_int + 1) / 2;
        int const local_val = s_int + 1;
        std::uint64_t g = 1;

        // all_reduce with int(int, int&) and int(int&, int)
        HPX_TEST_EQ(
            hpx::collectives::detail::engine::all_reduce(eng, local_val,
                lvalue_rhs_plus{}, this_site_arg(site), generation_arg(g++))
                .get(),
            sum_all);
        HPX_TEST_EQ(all_reduce(comm, local_val, lvalue_lhs_plus{},
                        this_site_arg(site), generation_arg(g++))
                        .get(),
            sum_all);

        // reduce_here with int(int, int&) and int(int&, int)
        {
            auto const gen = generation_arg(g++);
            if (site == root)
            {
                HPX_TEST_EQ(
                    hpx::collectives::detail::engine::reduce_here(eng,
                        local_val, lvalue_rhs_plus{}, this_site_arg(site), gen)
                        .get(),
                    sum_all);
            }
            else
            {
                hpx::collectives::detail::engine::reduce_there(
                    eng, local_val, this_site_arg(site), gen)
                    .get();
            }
        }
        {
            auto const gen = generation_arg(g++);
            if (site == root)
            {
                HPX_TEST_EQ(reduce_here(comm, local_val, lvalue_lhs_plus{},
                                this_site_arg(site), gen)
                                .get(),
                    sum_all);
            }
            else
            {
                reduce_there(comm, local_val, this_site_arg(site), gen).get();
            }
        }

        // inclusive_scan with int(int, int&) and int(int&, int)
        HPX_TEST_EQ(inclusive_scan(comm, local_val, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(g++))
                        .get(),
            inc_prefix);
        HPX_TEST_EQ(
            hpx::collectives::detail::engine::inclusive_scan(eng, local_val,
                lvalue_lhs_plus{}, this_site_arg(site), generation_arg(g++))
                .get(),
            inc_prefix);

        // exclusive_scan (no-init) with int(int, int&) and int(int&, int)
        HPX_TEST_EQ(exclusive_scan(comm, local_val, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(g++))
                        .get(),
            exc_prefix);
        HPX_TEST_EQ(
            hpx::collectives::detail::engine::exclusive_scan(eng, local_val,
                lvalue_lhs_plus{}, this_site_arg(site), generation_arg(g++))
                .get(),
            exc_prefix);

        // exclusive_scan_init with int(int, int&) and int(int&, int)
        HPX_TEST_EQ(exclusive_scan(comm, local_val, 100, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(g++))
                        .get(),
            100 + exc_prefix);
        HPX_TEST_EQ(hpx::collectives::detail::engine::exclusive_scan_init(eng,
                        local_val, 100, lvalue_lhs_plus{}, this_site_arg(site),
                        generation_arg(g++))
                        .get(),
            100 + exc_prefix);

        barrier(comm, this_site_arg(site), generation_arg(g++)).get();
    }

    // M9: Move-only and nested move-only payloads for all_to_all and scatter.
    void run_move_only_payload_checks(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root)
    {
        std::uint64_t g = 1;

        // all_to_all with std::vector<move_only_item>
        {
            std::vector<move_only_item> send;
            send.reserve(num_sites);
            for (std::uint32_t dst = 0; dst != num_sites; ++dst)
            {
                send.emplace_back(static_cast<int>(site * 100 + dst + 7));
            }
            auto res = all_to_all(
                comm, HPX_MOVE(send), this_site_arg(site), generation_arg(g++))
                           .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t src = 0; src != num_sites; ++src)
            {
                HPX_TEST_EQ(
                    res[src].value, static_cast<int>(src * 100 + site + 7));
            }
        }

        auto eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);

        // all_to_all with nested std::vector<std::vector<move_only_item>>.
        // Call the direct engine directly because HPX's server action
        // serialization checks brace_initializable_traits on outer
        // vector<vector<move_only>> elements.
        {
            std::vector<std::vector<move_only_item>> send;
            send.reserve(num_sites);
            for (std::uint32_t dst = 0; dst != num_sites; ++dst)
            {
                std::vector<move_only_item> elem;
                elem.emplace_back(static_cast<int>(site * 100 + dst));
                elem.emplace_back(static_cast<int>(site * 100 + dst + 50));
                send.push_back(HPX_MOVE(elem));
            }
            auto res = hpx::collectives::detail::engine::all_to_all(
                eng, HPX_MOVE(send), this_site_arg(site), generation_arg(g++))
                           .get();
            HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
            for (std::uint32_t src = 0; src != num_sites; ++src)
            {
                HPX_TEST_EQ(res[src].size(), std::size_t{2});
                if (res[src].size() == 2)
                {
                    HPX_TEST_EQ(
                        res[src][0].value, static_cast<int>(src * 100 + site));
                    HPX_TEST_EQ(res[src][1].value,
                        static_cast<int>(src * 100 + site + 50));
                }
            }
        }

        // scatter with std::vector<move_only_item>
        {
            auto const gen = generation_arg(g++);
            move_only_item res;
            if (site == root)
            {
                std::vector<move_only_item> vals;
                vals.reserve(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    vals.emplace_back(static_cast<int>(root * 100 + s * 9 + 3));
                }
                res = scatter_to(comm, HPX_MOVE(vals), this_site_arg(site), gen)
                          .get();
            }
            else
            {
                res =
                    scatter_from<move_only_item>(comm, this_site_arg(site), gen)
                        .get();
            }
            HPX_TEST_EQ(res.value, static_cast<int>(root * 100 + site * 9 + 3));
        }

        // scatter with nested std::vector<std::vector<move_only_item>>
        {
            auto const gen = generation_arg(g++);
            std::vector<move_only_item> res;
            if (site == root)
            {
                std::vector<std::vector<move_only_item>> vals;
                vals.reserve(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    std::vector<move_only_item> elem;
                    elem.emplace_back(static_cast<int>(s * 10 + 1));
                    elem.emplace_back(static_cast<int>(s * 10 + 2));
                    vals.push_back(HPX_MOVE(elem));
                }
                res = hpx::collectives::detail::engine::scatter_to(
                    eng, HPX_MOVE(vals), this_site_arg(site), gen)
                          .get();
            }
            else
            {
                res = hpx::collectives::detail::engine::scatter_from<
                    std::vector<move_only_item>>(eng, this_site_arg(site), gen)
                          .get();
            }
            HPX_TEST_EQ(res.size(), std::size_t{2});
            if (res.size() == 2)
            {
                HPX_TEST_EQ(res[0].value, static_cast<int>(site * 10 + 1));
                HPX_TEST_EQ(res[1].value, static_cast<int>(site * 10 + 2));
            }
        }

        barrier(comm, this_site_arg(site), generation_arg(g++)).get();
    }

    // M2: Root creates communicator, launches collectives, and drops its
    // communicator handle BEFORE non-root sites create their communicators.
    void test_root_drops_communicator_early_local()
    {
        constexpr std::uint32_t num_sites = 4;
        std::atomic<bool> root_dropped{false};

        std::vector<hpx::future<void>> tasks;
        tasks.reserve(num_sites);

        int const expected_sum = 10 + 11 + 12 + 13;

        for (std::uint32_t site = 0; site != num_sites; ++site)
        {
            tasks.push_back(hpx::async([site, &root_dropped, expected_sum]() {
                if (site == 0)
                {
                    hpx::future<int> f_ar;
                    hpx::future<int> f_bc;
                    {
                        auto comm = create_communicator(
                            "/test/engine_collectives/early_drop_local/",
                            num_sites_arg(num_sites), this_site_arg(0),
                            generation_arg(), root_site_arg(0));
                        f_ar = all_reduce(comm, 10, std::plus<int>{},
                            this_site_arg(0), generation_arg(1));
                        f_bc = broadcast_to(
                            comm, 777, this_site_arg(0), generation_arg(2));
                    }
                    root_dropped.store(true, std::memory_order_release);

                    HPX_TEST_EQ(f_ar.get(), expected_sum);
                    HPX_TEST_EQ(f_bc.get(), 777);
                }
                else
                {
                    while (!root_dropped.load(std::memory_order_acquire))
                    {
                        hpx::this_thread::yield();
                    }
                    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));

                    auto comm = create_communicator(
                        "/test/engine_collectives/early_drop_local/",
                        num_sites_arg(num_sites), this_site_arg(site),
                        generation_arg(), root_site_arg(0));
                    int const ar_val = all_reduce(comm,
                        10 + static_cast<int>(site), std::plus<int>{},
                        this_site_arg(site), generation_arg(1))
                                           .get();
                    int const bc_val = broadcast_from<int>(
                        comm, this_site_arg(site), generation_arg(2))
                                           .get();

                    HPX_TEST_EQ(ar_val, expected_sum);
                    HPX_TEST_EQ(bc_val, 777);
                }
            }));
        }

        for (auto& task : tasks)
        {
            task.get();
        }
    }

#if defined(HPX_HAVE_NETWORKING)
    void test_all_ten_collectives(std::uint32_t const root)
    {
        std::uint32_t const here = hpx::get_locality_id();
        std::uint32_t const num_sites =
            hpx::get_num_localities(hpx::launch::sync);
        HPX_TEST_LTE(static_cast<std::uint32_t>(2), num_sites);

        std::string const basename = "/test/engine_collectives/all_ten/root_" +
            std::to_string(root) + "/";
        auto comm = create_communicator(hpx::launch::sync, basename.c_str(),
            num_sites_arg(num_sites), this_site_arg(here), generation_arg(),
            root_site_arg(root));
        HPX_TEST(hpx::collectives::detail::engine_of(comm) != nullptr);

        // Run explicit generations first, then transition to default (auto)
        // generations on the same communicator.
        std::size_t gen_ctr = 0;
        run_all_ten_collectives_pass(
            comm, num_sites, here, root, true, gen_ctr);
        run_all_ten_collectives_pass(
            comm, num_sites, here, root, false, gen_ctr);
    }

    void test_world_communicator()
    {
        std::uint32_t const here = hpx::get_locality_id();
        std::uint32_t const num_sites =
            hpx::get_num_localities(hpx::launch::sync);
        HPX_TEST_LTE(static_cast<std::uint32_t>(2), num_sites);

        auto comm = get_world_communicator();
        HPX_TEST(hpx::collectives::detail::engine_of(comm) != nullptr);

        int const sum = all_reduce(comm, static_cast<int>(here) + 1,
            std::plus<int>{}, generation_arg(1))
                            .get();
        int const n_int = static_cast<int>(num_sites);
        HPX_TEST_EQ(sum, n_int * (n_int + 1) / 2);

        barrier(comm, generation_arg(2)).get();
    }

    void test_generation_and_root_errors()
    {
        std::uint32_t const here = hpx::get_locality_id();
        std::uint32_t const num_sites =
            hpx::get_num_localities(hpx::launch::sync);
        HPX_TEST_LTE(static_cast<std::uint32_t>(2), num_sites);

        auto comm_gen = create_communicator(hpx::launch::sync,
            "/test/engine_collectives/gen_error/", num_sites_arg(num_sites),
            this_site_arg(here), generation_arg(), root_site_arg(0));
        auto comm_root = create_communicator(hpx::launch::sync,
            "/test/engine_collectives/root_error/", num_sites_arg(num_sites),
            this_site_arg(here), generation_arg(), root_site_arg(0));
        HPX_TEST(hpx::collectives::detail::engine_of(comm_gen) != nullptr);
        HPX_TEST(hpx::collectives::detail::engine_of(comm_root) != nullptr);

        run_generation_and_root_errors(comm_gen, comm_root, num_sites, here);
    }

    void test_lvalue_and_move_only_dist()
    {
        std::uint32_t const here = hpx::get_locality_id();
        std::uint32_t const num_sites =
            hpx::get_num_localities(hpx::launch::sync);
        HPX_TEST_LTE(static_cast<std::uint32_t>(2), num_sites);

        auto comm_lv = create_communicator(hpx::launch::sync,
            "/test/engine_collectives/lvalue_dist/", num_sites_arg(num_sites),
            this_site_arg(here), generation_arg(), root_site_arg(0));
        run_lvalue_operator_checks(comm_lv, num_sites, here, 0);

        auto comm_mo = create_communicator(hpx::launch::sync,
            "/test/engine_collectives/move_only_dist/",
            num_sites_arg(num_sites), this_site_arg(here), generation_arg(),
            root_site_arg(0));
        run_move_only_payload_checks(comm_mo, num_sites, here, 0);
    }

    void test_root_drops_communicator_early_dist()
    {
        std::uint32_t const here = hpx::get_locality_id();
        std::uint32_t const num_sites =
            hpx::get_num_localities(hpx::launch::sync);
        HPX_TEST_LTE(static_cast<std::uint32_t>(2), num_sites);

        int const n_int = static_cast<int>(num_sites);
        int const expected_sum = n_int * 10 + n_int * (n_int - 1) / 2;

        if (here == 0)
        {
            hpx::future<int> f_ar;
            hpx::future<int> f_bc;
            {
                auto comm = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/early_drop_dist/",
                    num_sites_arg(num_sites), this_site_arg(0),
                    generation_arg(), root_site_arg(0));
                f_ar = all_reduce(comm, 10, std::plus<int>{}, this_site_arg(0),
                    generation_arg(1));
                f_bc = broadcast_to(
                    comm, 888, this_site_arg(0), generation_arg(2));
            }
            HPX_TEST_EQ(f_ar.get(), expected_sum);
            HPX_TEST_EQ(f_bc.get(), 888);
        }
        else
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
            auto comm =
                create_communicator("/test/engine_collectives/early_drop_dist/",
                    num_sites_arg(num_sites), this_site_arg(here),
                    generation_arg(), root_site_arg(0));
            int const ar_val = all_reduce(comm, 10 + static_cast<int>(here),
                std::plus<int>{}, this_site_arg(here), generation_arg(1))
                                   .get();
            int const bc_val = broadcast_from<int>(
                comm, this_site_arg(here), generation_arg(2))
                                   .get();
            HPX_TEST_EQ(ar_val, expected_sum);
            HPX_TEST_EQ(bc_val, 888);
        }
    }
#endif

    // Spawn 4 HPX tasks on locality 0 using create_communicator (not
    // create_local_communicator) to verify multi-site-per-locality dest_site
    // keying and automatic SHM skip even when run on a single locality.
    void test_multi_site_single_locality()
    {
        constexpr std::uint32_t num_sites = 4;
        constexpr std::uint32_t root = 1;

        std::vector<hpx::future<void>> tasks;
        tasks.reserve(num_sites);

        for (std::uint32_t site = 0; site != num_sites; ++site)
        {
            tasks.push_back(hpx::async([site]() {
                auto comm = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/multi_site_loc0/",
                    num_sites_arg(num_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(root));
                auto const eng = hpx::collectives::detail::engine_of(comm);
                HPX_TEST(eng != nullptr);
                eng->ensure_setup_async().get();
#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)
                HPX_TEST(!eng->has_shm());
#endif

                std::size_t gen_ctr = 0;
                run_all_ten_collectives_pass(
                    comm, num_sites, site, root, true, gen_ctr);
                run_all_ten_collectives_pass(
                    comm, num_sites, site, root, false, gen_ctr);

                auto comm_gen = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/multi_site_loc0_gen_err/",
                    num_sites_arg(num_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                auto comm_root = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/multi_site_loc0_root_err/",
                    num_sites_arg(num_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(0));
                HPX_TEST(
                    hpx::collectives::detail::engine_of(comm_gen) != nullptr);
                HPX_TEST(
                    hpx::collectives::detail::engine_of(comm_root) != nullptr);

                run_generation_and_root_errors(
                    comm_gen, comm_root, num_sites, site);

                auto comm_lv = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/multi_site_loc0_lvalue/",
                    num_sites_arg(num_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(root));
                run_lvalue_operator_checks(comm_lv, num_sites, site, root);

                auto comm_mo = create_communicator(hpx::launch::sync,
                    "/test/engine_collectives/multi_site_loc0_move_only/",
                    num_sites_arg(num_sites), this_site_arg(site),
                    generation_arg(), root_site_arg(root));
                run_move_only_payload_checks(comm_mo, num_sites, site, root);
            }));
        }

        for (auto& task : tasks)
        {
            task.get();
        }
    }
}    // namespace

int hpx_main()
{
#if defined(HPX_HAVE_NETWORKING)
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);
    if (num_localities > 1)
    {
        test_all_ten_collectives(0);
        test_all_ten_collectives(num_localities - 1);
        test_world_communicator();
        test_generation_and_root_errors();
        test_lvalue_and_move_only_dist();
        test_root_drops_communicator_early_dist();
    }
#endif

    if (hpx::get_locality_id() == 0)
    {
        test_multi_site_single_locality();
        test_root_drops_communicator_early_local();
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {
        "hpx.lcos.collectives.engine!=direct", "hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
