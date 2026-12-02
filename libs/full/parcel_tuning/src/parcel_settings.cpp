//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/tuning.hpp>
#include <hpx/parcel_tuning/parcel_settings.hpp>
#include <hpx/parcel_tuning/transfers.hpp>

#include <algorithm>
#include <cstddef>
#include <iomanip>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace hpx::tuning {

    namespace {

        // a point's time for get and set together
        struct cost
        {
            double q1 = 0.0;
            double median = 0.0;
            double q3 = 0.0;
        };

        cost cost_of(transfer_point const& p)
        {
            return cost{p.get_us.q1 + p.set_us.q1,
                p.get_us.median + p.set_us.median, p.get_us.q3 + p.set_us.q3};
        }

        bool is_faster(cost const& a, cost const& b, double const min_gain)
        {
            // lower by more than the margin, and below the bulk of the other
            // (its lower quartile): a skewed curve whose upper quartile
            // reaches into the other's still counts (on the V100 nodes at
            // 1 MiB: 1.21 against 1.46 ms, upper quartile 1.437 ms against a
            // lower quartile of 1.431 ms)
            return a.median < b.median * (1.0 - min_gain) && a.median < b.q1;
        }

        // slower in one direction: higher by more than the margin, and above
        // the bulk of the other (its upper quartile), the mirror of is_faster
        bool is_slower(
            summary const& a, summary const& b, double const min_gain)
        {
            return a.median > b.median * (1.0 + min_gain) && a.median > b.q3;
        }

        // faster for get and set together, and slower for neither: the
        // conduit may gain on reads and lose on writes at the same size
        // (across the sockets of a node: get 1.79 times faster, set 0.91
        // times as fast at 512 KiB, chapter 10 of the tuner study), and an
        // application that mostly writes would lose
        bool is_faster(transfer_point const& a, transfer_point const& b,
            double const min_gain)
        {
            return is_faster(cost_of(a), cost_of(b), min_gain) &&
                !is_slower(a.get_us, b.get_us, min_gain) &&
                !is_slower(a.set_us, b.set_us, min_gain);
        }

        // the points of both curves at the sizes both measured, ascending
        std::vector<std::pair<transfer_point, transfer_point>> common_points(
            std::vector<transfer_point> const& a,
            std::vector<transfer_point> const& b)
        {
            std::map<std::size_t, transfer_point> by_size;
            for (transfer_point const& p : b)
            {
                by_size[p.size] = p;
            }
            std::vector<std::pair<transfer_point, transfer_point>> common;
            for (transfer_point const& p : a)
            {
                auto const it = by_size.find(p.size);
                if (it != by_size.end())
                {
                    common.emplace_back(p, it->second);
                }
            }
            std::sort(
                common.begin(), common.end(), [](auto const& x, auto const& y) {
                    return x.first.size < y.first.size;
                });
            return common;
        }

        std::string size_text(std::size_t const size)
        {
            if (size >= (std::size_t(1) << 20) &&
                size % (std::size_t(1) << 20) == 0)
            {
                return std::to_string(size >> 20) + " MiB";
            }
            if (size >= 1024 && size % 1024 == 0)
            {
                return std::to_string(size >> 10) + " KiB";
            }
            return std::to_string(size) + " bytes";
        }

        // microseconds as milliseconds with about three significant digits
        std::string ms_text(double const us)
        {
            double const ms = us / 1000.0;
            int const decimals = ms >= 100.0 ? 0 :
                ms >= 10.0                   ? 1 :
                ms >= 1.0                    ? 2 :
                                               3;
            std::ostringstream os;
            os << std::fixed << std::setprecision(decimals) << ms << " ms";
            return os.str();
        }

        std::string compare_text(
            transfer_point const& a, transfer_point const& b)
        {
            return size_text(a.size) + ": " + ms_text(cost_of(a).median) +
                " against " + ms_text(cost_of(b).median);
        }

        bool has_errors(std::vector<transfer_point> const& curve)
        {
            return std::any_of(curve.begin(), curve.end(),
                [](transfer_point const& p) { return p.errors != 0; });
        }

        // whether the conduit moved the chunks of the curve at the given size
        // and above
        bool conduit_moved_from(std::vector<transfer_point> const& curve,
            std::size_t const from, double const min_chunks)
        {
            bool any = false;
            for (transfer_point const& p : curve)
            {
                if (p.size >= from)
                {
                    any = true;
                    if (p.conduit_chunks_per_round < min_chunks)
                    {
                        return false;
                    }
                }
            }
            return any;
        }
    }    // namespace

    std::size_t faster_from(std::vector<transfer_point> const& faster,
        std::vector<transfer_point> const& slower, double const min_gain)
    {
        auto const common = common_points(faster, slower);
        std::size_t from = 0;
        for (auto it = common.rbegin(); it != common.rend(); ++it)
        {
            if (!is_faster(it->first, it->second, min_gain))
            {
                break;
            }
            from = it->first.size;
        }
        return from;
    }

    namespace {

        // rule 2 for one parcelport: on from a threshold, off, or not
        // written (with the report's line saying why)
        struct rule2_outcome
        {
            enum state_type
            {
                not_written,
                off,
                on
            };
            state_type state = not_written;
            std::size_t threshold = 0;    // where on
            tuned_setting setting;        // where written
            std::string report;           // where not written
        };

        rule2_outcome rule2(parcelport_measurements const& m,
            parcel_rule_options const& options)
        {
            rule2_outcome out;
            std::string const key =
                "hpx.parcel." + m.parcelport + ".conduit_host_chunks";
            std::string const name = "rule 2 (" + m.parcelport + "): ";

            if (m.plain.empty() || m.conduit.empty())
            {
                out.report = name +
                    (m.plain.empty() ? "no measurement through the parcelport" :
                                       "no measurement with the conduit") +
                    ", " + key + " not written";
                return out;
            }
            if (has_errors(m.plain) || has_errors(m.conduit) ||
                m.plain_errors != 0 || m.conduit_errors != 0)
            {
                out.report = name + "data arrived wrong in some rounds, " +
                    key + " not written";
                return out;
            }

            auto const common = common_points(m.conduit, m.plain);
            if (common.empty())
            {
                out.report = name + "no size measured both ways, " + key +
                    " not written";
                return out;
            }

            std::size_t const from =
                faster_from(m.conduit, m.plain, options.min_gain);
            transfer_point const& largest_conduit = common.back().first;
            transfer_point const& largest_plain = common.back().second;

            // the range the rule decides on: from the crossover (or the
            // largest size compared) up; a size left out of it because the
            // passes disagreed leaves the decision open
            std::size_t const decided_from =
                from != 0 ? from : largest_conduit.size;

            // the sizes left out of either curve, each once and in order
            std::vector<std::size_t> unstable = m.unstable;
            std::sort(unstable.begin(), unstable.end());
            unstable.erase(
                std::unique(unstable.begin(), unstable.end()), unstable.end());

            std::string unstable_text;
            for (std::size_t const size : unstable)
            {
                if (size >= decided_from)
                {
                    unstable_text +=
                        (unstable_text.empty() ? "" : ", ") + size_text(size);
                }
            }
            if (!unstable_text.empty())
            {
                out.report = name + "the passes disagree at " + unstable_text +
                    ", in the range the rule decides on, " + key +
                    " not written";
                return out;
            }

            if (from != 0)
            {
                // a size left out below the crossover, above the largest
                // size compared where the conduit isn't faster (and large
                // enough to reach the conduit), may be faster too: the
                // crossover is then only an upper bound of the threshold
                std::size_t not_faster_below = 0;
                for (auto const& c : common)
                {
                    if (c.first.size < from)
                    {
                        not_faster_below = c.first.size;
                    }
                }
                std::string below_text;
                for (std::size_t const size : unstable)
                {
                    if (size < from && size > not_faster_below &&
                        size >= options.zero_copy_threshold)
                    {
                        below_text +=
                            (below_text.empty() ? "" : ", ") + size_text(size);
                    }
                }
                if (!below_text.empty())
                {
                    out.report = name + "the conduit is faster from " +
                        size_text(from) + " on, but the passes disagree at " +
                        below_text +
                        ", below it: the size from which the conduit is "
                        "faster isn't known, " +
                        key + " not written";
                    return out;
                }

                if (!conduit_moved_from(
                        m.conduit, from, options.min_conduit_chunks))
                {
                    out.report = name +
                        "faster with the conduit, but the conduit didn't "
                        "move the chunks, " +
                        key + " not written";
                    return out;
                }
                std::size_t const threshold =
                    (std::max) (from, options.zero_copy_threshold);
                out.state = rule2_outcome::on;
                out.threshold = threshold;

                auto const at_from = std::find_if(common.begin(), common.end(),
                    [&](auto const& c) { return c.first.size == from; });
                out.setting = tuned_setting{key, "1",
                    "the conduit is faster from " + size_text(from) +
                        " on (get and set, " +
                        compare_text(at_from->first, at_from->second) +
                        (at_from->first.size != largest_conduit.size ?
                                ", " +
                                    compare_text(
                                        largest_conduit, largest_plain) :
                                std::string()) +
                        ")",
                    true};
                return out;
            }

            // not faster at the largest size: off, if the conduit did move
            // the chunks there (otherwise the curve says nothing about it)
            if (largest_conduit.conduit_chunks_per_round <
                options.min_conduit_chunks)
            {
                out.report = name +
                    "the conduit didn't move the host chunks (no host chunk "
                    "support in this HPX, or the destination isn't "
                    "reachable through it), " +
                    key + " not written";
                return out;
            }
            out.state = rule2_outcome::off;
            out.setting = tuned_setting{key, "0",
                "the conduit isn't faster at the largest size (get and set, " +
                    compare_text(largest_conduit, largest_plain) + ")",
                false};
            return out;
        }

        // rule 3: the threshold, one for the process, from the parcelports
        // with host chunks on
        void rule3(std::vector<std::pair<std::string, std::size_t>> const& on,
            parcel_rule_options const& options, parcel_rules_result& result)
        {
            std::string const threshold_key =
                "hpx.parcel.conduit_host_threshold";
            if (on.empty())
            {
                result.report.push_back("rule 3: no parcelport has host chunks "
                                        "through the conduit, " +
                    threshold_key + " not written");
            }
            else
            {
                std::size_t threshold = 0;
                std::string reason =
                    "the size from which the conduit is faster";
                for (auto const& [parcelport, from] : on)
                {
                    threshold = (std::max) (threshold, from);
                    reason += ", " + parcelport + " " + size_text(from);
                }
                if (threshold == options.zero_copy_threshold)
                {
                    reason += " (at least the zero-copy threshold)";
                }
                result.settings.push_back(
                    tuned_setting{threshold_key, std::to_string(threshold),
                        reason, threshold == options.default_host_threshold});
            }
        }
    }    // namespace

    parcel_rules_result derive_parcel_settings(
        std::vector<parcelport_measurements> const& measured,
        parcel_rule_options const& options)
    {
        parcel_rules_result result;
        std::vector<std::pair<std::string, std::size_t>> host_chunks_on;

        // rule 2: host chunks through the conduit, per parcelport
        for (parcelport_measurements const& m : measured)
        {
            rule2_outcome const out = rule2(m, options);
            if (out.state == rule2_outcome::not_written)
            {
                result.report.push_back(out.report);
                continue;
            }
            if (out.state == rule2_outcome::on)
                host_chunks_on.emplace_back(m.parcelport, out.threshold);
            result.settings.push_back(out.setting);
        }

        // rule 3: the threshold, one for the process
        rule3(host_chunks_on, options, result);

        // rule 1, reported only: the fastest configuration by size
        std::map<std::size_t, std::pair<std::string, double>> fastest;
        auto const consider = [&](std::string const& configuration,
                                  std::vector<transfer_point> const& curve) {
            for (transfer_point const& p : curve)
            {
                double const c = cost_of(p).median;
                auto const it = fastest.find(p.size);
                if (it == fastest.end() || c < it->second.second)
                {
                    fastest[p.size] = {configuration, c};
                }
            }
        };
        for (parcelport_measurements const& m : measured)
        {
            if (!has_errors(m.plain) && m.plain_errors == 0)
            {
                consider(m.parcelport, m.plain);
            }
            if (!m.conduit.empty() && !has_errors(m.conduit) &&
                m.conduit_errors == 0)
            {
                consider(m.parcelport + " with the conduit", m.conduit);
            }
        }
        if (!fastest.empty())
        {
            std::string line = "rule 1 (reported only): fastest for host data";
            auto it = fastest.begin();
            while (it != fastest.end())
            {
                auto last = it;
                auto next = std::next(it);
                while (next != fastest.end() &&
                    next->second.first == it->second.first)
                {
                    last = next++;
                }
                line += (it == fastest.begin() ? ": " : "; ") +
                    size_text(it->first) +
                    (last != it ? " to " + size_text(last->first) : "") + " " +
                    it->second.first;
                it = next;
            }
            result.report.push_back(line);
        }

        return result;
    }

    parcel_rules_result derive_parcel_settings(
        std::vector<layout_measurements> const& layouts,
        parcel_rule_options const& options)
    {
        if (layouts.size() == 1)
            return derive_parcel_settings(layouts.front().measured, options);

        parcel_rules_result result;
        if (layouts.empty())
        {
            result.report.push_back("no layout measured, no setting written");
            return result;
        }

        // the parcelports in the order of the first layout that has them
        std::vector<std::string> parcelports;
        for (layout_measurements const& l : layouts)
        {
            for (parcelport_measurements const& m : l.measured)
            {
                if (std::find(parcelports.begin(), parcelports.end(),
                        m.parcelport) == parcelports.end())
                {
                    parcelports.push_back(m.parcelport);
                }
            }
        }

        // rule 2 in every layout, combined: on only where on in all of them
        // (from the largest of their sizes), off where off in any, not
        // written where any layout's rule writes nothing
        std::vector<std::pair<std::string, std::size_t>> host_chunks_on;
        for (std::string const& pp : parcelports)
        {
            std::string const key = "hpx.parcel." + pp + ".conduit_host_chunks";
            std::string const name = "rule 2 (" + pp + "): ";

            // the outcomes are counted, the names are for the report only
            // (a layout's name may be empty)
            std::size_t not_written_count = 0;
            std::size_t off_count = 0;
            std::string not_written;    // the layouts that write nothing
            std::string off;            // the layouts with the chunks off
            std::string off_reason;     // the first of those, why
            std::string on;             // the layouts with the chunks on
            std::size_t threshold = 0;
            for (layout_measurements const& l : layouts)
            {
                std::string const layout_name =
                    l.layout.empty() ? std::string("(unnamed)") : l.layout;
                auto const it = std::find_if(l.measured.begin(),
                    l.measured.end(), [&](parcelport_measurements const& m) {
                        return m.parcelport == pp;
                    });
                if (it == l.measured.end())
                {
                    result.report.push_back(
                        "layout " + layout_name + ": " + name + "not measured");
                    ++not_written_count;
                    not_written +=
                        (not_written.empty() ? "" : ", ") + layout_name;
                    continue;
                }
                rule2_outcome const out = rule2(*it, options);
                switch (out.state)
                {
                case rule2_outcome::not_written:
                    result.report.push_back(
                        "layout " + layout_name + ": " + out.report);
                    ++not_written_count;
                    not_written +=
                        (not_written.empty() ? "" : ", ") + layout_name;
                    break;
                case rule2_outcome::off:
                    result.report.push_back("layout " + layout_name + ": " +
                        name + "off, " + out.setting.reason);
                    if (off_count++ == 0)
                        off_reason = out.setting.reason;
                    off += (off.empty() ? "" : ", ") + layout_name;
                    break;
                case rule2_outcome::on:
                    result.report.push_back("layout " + layout_name + ": " +
                        name + "on, " + out.setting.reason);
                    threshold = (std::max) (threshold, out.threshold);
                    on += (on.empty() ? "" : ", ") + layout_name + " from " +
                        size_text(out.threshold);
                    break;
                }
            }

            if (not_written_count != 0)
            {
                result.report.push_back(name + "open in the layout(s) " +
                    not_written + ", " + key + " not written");
            }
            else if (off_count != 0)
            {
                result.settings.push_back(tuned_setting{key, "0",
                    "the conduit isn't faster in the layout(s) " + off + " (" +
                        off_reason + ")",
                    false});
            }
            else
            {
                host_chunks_on.emplace_back(pp, threshold);
                result.settings.push_back(tuned_setting{key, "1",
                    "the conduit is faster in every layout (" + on + ")",
                    true});
            }
        }

        // rule 3 from the combined rule 2
        rule3(host_chunks_on, options, result);
        return result;
    }

    std::vector<tuned_setting> settings_per_class(
        std::vector<tuned_setting> const& same_node,
        std::vector<tuned_setting> const& other_nodes)
    {
        // the key of a setting in a class's section: the class's name before
        // the last part (hpx.parcel.tcp.conduit_host_chunks becomes
        // hpx.parcel.tcp.same_node.conduit_host_chunks)
        auto const key_for_class = [](std::string const& key, char const* cls) {
            auto const dot = key.rfind('.');
            return dot == std::string::npos ?
                std::string(cls) + "." + key :
                key.substr(0, dot) + "." + cls + key.substr(dot);
        };
        auto const find = [](std::vector<tuned_setting> const& in,
                              std::string const& key) {
            return std::find_if(in.begin(), in.end(),
                [&](tuned_setting const& s) { return s.key == key; });
        };

        std::vector<tuned_setting> written;
        for (tuned_setting s : other_nodes)
        {
            if (find(same_node, s.key) == same_node.end())
            {
                if (s.is_default)
                    continue;
                s.key = key_for_class(s.key, "other_nodes");
            }
            written.push_back(HPX_MOVE(s));
        }
        for (tuned_setting s : same_node)
        {
            auto const other = find(other_nodes, s.key);
            if (other != other_nodes.end() ? other->value == s.value :
                                             s.is_default)
            {
                continue;
            }
            s.key = key_for_class(s.key, "same_node");
            written.push_back(HPX_MOVE(s));
        }
        return written;
    }

    std::vector<ini_section> to_sections(
        std::vector<tuned_setting> const& settings)
    {
        std::vector<ini_section> sections;
        for (tuned_setting const& s : settings)
        {
            auto const dot = s.key.rfind('.');
            std::string const name = dot == std::string::npos ?
                std::string("hpx") :
                s.key.substr(0, dot);
            auto it = std::find_if(sections.begin(), sections.end(),
                [&](ini_section const& section) {
                    return section.name == name;
                });
            if (it == sections.end())
            {
                sections.push_back(ini_section{name, {}});
                it = std::prev(sections.end());
            }
            it->settings.push_back(s);
        }
        return sections;
    }
}    // namespace hpx::tuning

#endif
