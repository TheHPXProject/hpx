//  Copyright (c) 2026 Ujjwal Shekhar
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_CXX26_REFLECTION)

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#endif
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#endif

/// \file
/// Portable, compiler independent names of types and entities, built from
/// C++26 reflection. Unlike the result of std::meta::display_string_of, the
/// names are the same for every compiler, so they can identify a type in
/// places where two different compilers have to agree, such as serialization
/// between localities or functions of a program for an accelerator that is
/// built by another compiler than the host's code.

namespace hpx::util {

    HPX_CXX_CORE_EXPORT template <typename T>
    struct qualified_name_of;
}    // namespace hpx::util

namespace hpx::util::detail {

    // A simple wrapper around a char array that can be constructed
    // and concatenated at compile time.
    template <std::size_t N>
    struct fixed_string
    {
        char data[N + 1]{};    // +1 for null terminator
        static constexpr std::size_t size = N;

        consteval fixed_string(std::string_view sv) noexcept
        {
            for (std::size_t i = 0; i < sv.size(); ++i)
                data[i] = sv[i];

            data[sv.size()] = '\0';
        }

        consteval fixed_string(char const (&s)[N + 1]) noexcept
        {
            for (std::size_t i = 0; i < N; ++i)
                data[i] = s[i];

            data[N] = '\0';
        }

        template <std::size_t M>
        consteval auto operator+(fixed_string<M> const& other) const noexcept
        {
            fixed_string<N + M> res("");
            for (std::size_t i = 0; i < N; ++i)
                res.data[i] = data[i];
            for (std::size_t i = 0; i < M; ++i)
                res.data[N + i] = other.data[i];

            res.data[N + M] = '\0';
            return res;
        }
    };

    // Deduction guide for fixed_string
    template <std::size_t N>
    fixed_string(char const (&)[N]) -> fixed_string<N - 1>;

    template <typename T>
    using base_type_t = std::remove_cv_t<
        std::remove_pointer_t<std::remove_reference_t<std::remove_cv_t<T>>>>;

    // The name of an integer type: the fixed width type of the same
    // signedness and size, for instance "std::uint32_t". The names of the
    // integer types differ between platforms (std::uint32_t is 'unsigned int'
    // on x86-64, 'long unsigned int' on 32-bit RISC-V), their sizes don't.
    // Types of the same size, such as long and long long on LP64 platforms,
    // have the same name. The names are in namespace std, where users may not
    // declare anything, so they can't collide with the name of a user's type.
    template <typename T>
    consteval std::string_view integer_name() noexcept
    {
        constexpr bool is_signed = std::is_signed_v<T>;
        if constexpr (sizeof(T) == 1)
            return is_signed ? "std::int8_t" : "std::uint8_t";
        else if constexpr (sizeof(T) == 2)
            return is_signed ? "std::int16_t" : "std::uint16_t";
        else if constexpr (sizeof(T) == 4)
            return is_signed ? "std::int32_t" : "std::uint32_t";
        else if constexpr (sizeof(T) == 8)
            return is_signed ? "std::int64_t" : "std::uint64_t";
        else
            return is_signed ? "std::int128_t" : "std::uint128_t";
    }

    // The name of a class template specialization whose template arguments
    // aren't all types, defined below; the name of a type nested in a
    // specialization starts with it.
    template <std::meta::info Specialization>
    struct specialization_name;

    // Helper to recursively build the enclosing namespaces of a type
    template <std::meta::info Scope>
    struct scope_builder
    {
        static consteval auto fundamental_type_name() noexcept
        {
            static constexpr std::pair<std::meta::info, std::string_view>
                lookup_table[] = {
                    // integer types by their size, see integer_name
                    std::pair{^^signed char, integer_name<signed char>()},
                    std::pair{^^unsigned char, integer_name<unsigned char>()},
                    std::pair{^^short int, integer_name<short int>()},
                    std::pair{^^unsigned short int,
                        integer_name<unsigned short int>()},
                    std::pair{^^int, integer_name<int>()},
                    std::pair{^^unsigned int, integer_name<unsigned int>()},
                    std::pair{^^long int, integer_name<long int>()},
                    std::pair{
                        ^^unsigned long int, integer_name<unsigned long int>()},
                    std::pair{^^long long int, integer_name<long long int>()},
                    std::pair{^^unsigned long long int,
                        integer_name<unsigned long long int>()},
                    // a type of its own, whose signedness differs between
                    // platforms
                    std::pair{^^char, "char"},
                    std::pair{^^char8_t, "char8_t"},
                    std::pair{^^char16_t, "char16_t"},
                    std::pair{^^char32_t, "char32_t"},
                    std::pair{^^wchar_t, "wchar_t"},
                    std::pair{^^bool, "bool"},
                    std::pair{^^float, "float"},
                    std::pair{^^double, "double"},
                    std::pair{^^long double, "long double"},
                    std::pair{^^void, "void"},
                    std::pair{^^std::nullptr_t, "std::nullptr_t"},
                };

            constexpr auto result = []() {
                struct search_result
                {
                    bool found = false;
                    std::string_view name = "<unknown>";
                };
                for (auto const& [type_info, name] : lookup_table)
                {
                    if (dealias(type_info) ==
                        dealias(^^base_type_t<typename[:Scope:]>))
                    {
                        return search_result{true, name};
                    }
                }
                return search_result{};
            }();

            static_assert(result.found,
                "Unknown fundamental type: qualified_name_of doesn't "
                "support this type yet.");
            return result.name;
        }

        static consteval auto get_value() noexcept
        {
            if constexpr (Scope == ^^::)
            {
                return fixed_string("");
            }
            else if constexpr (!std::meta::has_identifier(Scope))
            {
                if constexpr (std::meta::is_type(Scope) &&
                    std::is_fundamental_v<base_type_t<typename[:Scope:]>>)
                {
                    // Reconstructs the qualified name of a fundamental type by
                    // recursively handling pointers and references, and finally
                    // fetching the base name for the core fundamental type.
                    // Ex: const volatile int *const&
                    using T = typename[:Scope:];
                    if constexpr (std::is_lvalue_reference_v<T>)
                    {
                        return scope_builder<dealias(
                                   ^^std::remove_reference_t<T>)>::value +
                            fixed_string("&");
                    }
                    else if constexpr (std::is_rvalue_reference_v<T>)
                    {
                        return scope_builder<dealias(
                                   ^^std::remove_reference_t<T>)>::value +
                            fixed_string("&&");
                    }
                    else if constexpr (std::is_pointer_v<T>)
                    {
                        constexpr auto base = scope_builder<dealias(
                            ^^std::remove_pointer_t<T>)>::value;
                        if constexpr (std::is_const_v<T> &&
                            std::is_volatile_v<T>)
                            return base + fixed_string("* const volatile");
                        else if constexpr (std::is_const_v<T>)
                            return base + fixed_string("* const");
                        else if constexpr (std::is_volatile_v<T>)
                            return base + fixed_string("* volatile");
                        else
                            return base + fixed_string("*");
                    }
                    else
                    {
                        constexpr auto ftype_sv = fundamental_type_name();
                        constexpr auto ftype_name =
                            fixed_string<ftype_sv.size()>(ftype_sv);

                        if constexpr (std::is_const_v<T> &&
                            std::is_volatile_v<T>)
                            return fixed_string("const volatile ") + ftype_name;
                        else if constexpr (std::is_const_v<T>)
                            return fixed_string("const ") + ftype_name;
                        else if constexpr (std::is_volatile_v<T>)
                            return fixed_string("volatile ") + ftype_name;
                        else
                            return ftype_name;
                    }
                }
                else
                {
                    // Fallback for missed types such as functions, lambdas, etc.
                    constexpr auto name_view =
                        std::meta::display_string_of(Scope);
                    return fixed_string<name_view.size()>(name_view);
                }
            }
            else
            {
                // the enclosing scope; a specialization, for a member of a
                // class template, keeps its template arguments, so that
                // outer<int>::inner and outer<long>::inner differ
                constexpr auto parent = std::meta::parent_of(Scope);
                constexpr auto prefix = []() {
                    if constexpr (std::meta::is_type(parent) &&
                        std::meta::has_template_arguments(parent))
                        return specialization_name<parent>::value;
                    else
                        return scope_builder<parent>::value;
                }();
                constexpr auto id = std::meta::identifier_of(Scope);
                constexpr auto name = fixed_string<id.size()>(id);

                if constexpr (prefix.size > 0)
                {
                    return prefix + fixed_string("::") + name;
                }
                else
                {
                    return name;
                }
            }
        }
        static constexpr auto value = get_value();
    };

    template <auto StringGetter>
    consteval auto make_fixed() noexcept
    {
        constexpr std::string_view sv = StringGetter();
        return fixed_string<sv.size()>(sv);
    }

    // Turns a string computed at compile time into a fixed_string.
    // std::define_static_string gives the string static storage, so that its
    // size can be used as a template argument.
    template <std::string_view const& Str>
    consteval auto to_fixed() noexcept
    {
        return fixed_string<Str.size()>(Str);
    }

    // The decimal digits of an integral value. Template arguments of a
    // character type are written as numbers as well, so that the name never
    // needs escapes.
    template <typename T>
    consteval std::string to_decimal(T value)
    {
        using unsigned_type = std::make_unsigned_t<T>;

        bool negative = false;
        unsigned_type magnitude = static_cast<unsigned_type>(value);
        if constexpr (std::is_signed_v<T>)
        {
            if (value < 0)
            {
                // computed in the unsigned type, which also works for the
                // smallest value of T
                negative = true;
                magnitude = static_cast<unsigned_type>(
                    unsigned_type(0) - static_cast<unsigned_type>(value));
            }
        }

        std::string digits;
        do
        {
            digits.insert(
                digits.begin(), static_cast<char>('0' + magnitude % 10));
            magnitude /= 10;
        } while (magnitude != 0);

        if (negative)
            digits.insert(digits.begin(), '-');
        return digits;
    }

    // The enumerator of an enumeration that has the given value, or a null
    // reflection if there is none (for instance for a combination of flags,
    // or for an opaque enumeration, whose enumerators aren't known).
    template <typename Enum>
    consteval std::meta::info find_enumerator(Enum value)
    {
        if (!std::meta::is_enumerable_type(^^Enum))
            return std::meta::info{};

        for (auto e : std::meta::enumerators_of(^^Enum))
        {
            if (std::meta::extract<Enum>(e) == value)
                return e;
        }
        return std::meta::info{};
    }

    template <std::meta::info Value>
    struct value_name
    {
        using value_type =
            typename[:std::meta::remove_cv(std::meta::type_of(Value)):];
        static constexpr value_type value =
            std::meta::extract<value_type>(Value);

        static consteval auto get_value() noexcept
        {
            if constexpr (std::is_same_v<value_type, bool>)
            {
                if constexpr (value)
                    return fixed_string("true");
                else
                    return fixed_string("false");
            }
            else if constexpr (std::is_integral_v<value_type>)
            {
                return to_fixed<digits>();
            }
            else if constexpr (std::is_enum_v<value_type>)
            {
                // the enumerator's qualified name if there is one, otherwise
                // the enumeration's name and the value as a number
                constexpr auto e = find_enumerator<value_type>(value);
                if constexpr (e != std::meta::info{})
                {
                    return scope_builder<e>::value;
                }
                else
                {
                    return fixed_string("(") +
                        make_fixed<qualified_name_of<value_type>::get>() +
                        fixed_string(")") + to_fixed<digits>();
                }
            }
            else
            {
                // Fallback for other values (floating point numbers, class
                // types, pointers): this name depends on the compiler.
                return to_fixed<display>();
            }
        }

        static consteval std::string_view make_digits() noexcept
        {
            if constexpr (std::is_integral_v<value_type>)
                return std::define_static_string(to_decimal(value));
            else if constexpr (std::is_enum_v<value_type>)
                // the unary + promotes an underlying type of bool, which
                // to_decimal can't take, to int
                return std::define_static_string(to_decimal(
                    +static_cast<std::underlying_type_t<value_type>>(value)));
            else
                return {};
        }

        static constexpr std::string_view digits = make_digits();
        static constexpr std::string_view display =
            std::define_static_string(std::meta::display_string_of(Value));

        static constexpr auto storage = get_value();
    };

    // Whether a function type takes C variadic arguments, for any qualifiers
    // of a member function (std::meta::has_ellipsis_parameter isn't
    // available everywhere yet).
    template <typename F>
    struct is_c_variadic : std::false_type
    {
    };

#define HPX_DETAIL_C_VARIADIC(qualifiers)                                      \
    template <typename R, typename... Args>                                    \
    struct is_c_variadic<R(Args..., ...) qualifiers> : std::true_type          \
    {                                                                          \
    };                                                                         \
    template <typename R, typename... Args>                                    \
    struct is_c_variadic<R(Args..., ...) qualifiers noexcept> : std::true_type \
    {                                                                          \
    };

    HPX_DETAIL_C_VARIADIC()
    HPX_DETAIL_C_VARIADIC(const)
    HPX_DETAIL_C_VARIADIC(volatile)
    HPX_DETAIL_C_VARIADIC(const volatile)
    HPX_DETAIL_C_VARIADIC(&)
    HPX_DETAIL_C_VARIADIC(const&)
    HPX_DETAIL_C_VARIADIC(volatile&)
    HPX_DETAIL_C_VARIADIC(const volatile&)
    HPX_DETAIL_C_VARIADIC(&&)
    HPX_DETAIL_C_VARIADIC(const&&)
    HPX_DETAIL_C_VARIADIC(volatile&&)
    HPX_DETAIL_C_VARIADIC(const volatile&&)

#undef HPX_DETAIL_C_VARIADIC

    // The parameter types of a function, as "(std::int32_t,double)", which
    // tell overloads of a function apart (overloads can't differ in their
    // return types only). They are taken from the function's parameters, so
    // that C variadic arguments ("(char const*,...)") and the qualifiers of a
    // member function (" const", " &&"), by which overloads can differ as
    // well, are named the same way by every compiler.
    template <std::meta::info F>
    struct parameters_name
    {
        static constexpr auto params =
            std::define_static_array(std::meta::parameters_of(F));

        template <std::size_t I>
        static consteval auto fragment() noexcept
        {
            using param_type = typename[:std::meta::type_of(params[I]):];
            if constexpr (I == 0)
                return make_fixed<qualified_name_of<param_type>::get>();
            else
                return fixed_string(",") +
                    make_fixed<qualified_name_of<param_type>::get>();
        }

        static consteval auto get_args_name() noexcept
        {
            if constexpr (params.size() == 0)
            {
                return fixed_string("");
            }
            else
            {
                return ([]<std::size_t... Is>(std::index_sequence<Is...>) {
                    return (fragment<Is>() + ...);
                })(std::make_index_sequence<params.size()>{});
            }
        }

        static consteval auto get_ellipsis() noexcept
        {
            if constexpr (!is_c_variadic<
                              typename[:std::meta::type_of(F):]>::value)
                return fixed_string("");
            else if constexpr (params.size() == 0)
                return fixed_string("...");
            else
                return fixed_string(",...");
        }

        // the cv and reference qualifiers of a member function
        static consteval auto get_qualifiers() noexcept
        {
            constexpr auto cv = []() {
                if constexpr (std::meta::is_const(F) &&
                    std::meta::is_volatile(F))
                    return fixed_string(" const volatile");
                else if constexpr (std::meta::is_const(F))
                    return fixed_string(" const");
                else if constexpr (std::meta::is_volatile(F))
                    return fixed_string(" volatile");
                else
                    return fixed_string("");
            }();

            if constexpr (std::meta::is_lvalue_reference_qualified(F))
                return cv + fixed_string(" &");
            else if constexpr (std::meta::is_rvalue_reference_qualified(F))
                return cv + fixed_string(" &&");
            else
                return cv;
        }

        static constexpr auto value = fixed_string("(") + get_args_name() +
            get_ellipsis() + fixed_string(")") + get_qualifiers();
    };

    // The name of a function type, as "std::int32_t(std::int32_t,double)",
    // with its return and parameter types named as qualified_name_of names
    // them. Function types with qualifiers (the types of member functions)
    // fall back to the name std::meta::display_string_of gives.
    template <typename F>
    struct function_type_name
    {
        static constexpr std::string_view display =
            std::define_static_string(std::meta::display_string_of(^^F));
        static constexpr auto value = to_fixed<display>();
    };

    template <typename R, typename... Args>
    struct function_type_name<R(Args...)>
    {
        template <std::size_t I, typename Arg>
        static consteval auto fragment() noexcept
        {
            if constexpr (I == 0)
                return make_fixed<qualified_name_of<Arg>::get>();
            else
                return fixed_string(",") +
                    make_fixed<qualified_name_of<Arg>::get>();
        }

        static consteval auto get_args_name() noexcept
        {
            if constexpr (sizeof...(Args) == 0)
            {
                return fixed_string("");
            }
            else
            {
                return ([]<std::size_t... Is>(std::index_sequence<Is...>) {
                    return (fragment<Is, Args>() + ...);
                })(std::make_index_sequence<sizeof...(Args)>{});
            }
        }

        static constexpr auto value = make_fixed<qualified_name_of<R>::get>() +
            fixed_string("(") + get_args_name() + fixed_string(")");
    };

    template <typename R, typename... Args>
    struct function_type_name<R(Args..., ...)>
    {
        using plain = function_type_name<R(Args...)>;

        static consteval auto get_ellipsis() noexcept
        {
            if constexpr (sizeof...(Args) == 0)
                return fixed_string("...");
            else
                return fixed_string(",...");
        }

        static constexpr auto value = make_fixed<qualified_name_of<R>::get>() +
            fixed_string("(") + plain::get_args_name() + get_ellipsis() +
            fixed_string(")");
    };

    template <typename R, typename... Args>
    struct function_type_name<R(Args...) noexcept>
    {
        static constexpr auto value =
            function_type_name<R(Args...)>::value + fixed_string(" noexcept");
    };

    template <typename R, typename... Args>
    struct function_type_name<R(Args..., ...) noexcept>
    {
        static constexpr auto value =
            function_type_name<R(Args..., ...)>::value +
            fixed_string(" noexcept");
    };

    // The name of a function: its qualified name, the template arguments of a
    // function template specialization (pick<1> and pick<2> differ), and its
    // parameter types, as it may be one of several overloads; for a function
    // template specialization its return type as well ("->std::int32_t"). Functions are
    // named this way both as template arguments and as named entities, so
    // that one function has one name.
    template <std::meta::info F>
    consteval auto function_name() noexcept
    {
        // specializations of two function templates can differ in their
        // return types only (template <class T> int f(T) and
        // template <class T> double f(T)), so theirs is part of the name
        if constexpr (std::meta::has_template_arguments(F))
            return specialization_name<F>::value + parameters_name<F>::value +
                fixed_string("->") +
                make_fixed<qualified_name_of<
                    typename[:std::meta::return_type_of(F):]>::get>();
        else
            return scope_builder<F>::value + parameters_name<F>::value;
    }

    // The name of one template argument: a type, a value, or an entity that
    // is named directly (a variable or a function given to a reference or
    // pointer template parameter).
    template <std::meta::info Arg>
    consteval auto template_argument_name() noexcept
    {
        if constexpr (std::meta::is_type(Arg))
        {
            return make_fixed<qualified_name_of<typename[:Arg:]>::get>();
        }
        else if constexpr (std::meta::is_function(Arg))
        {
            return function_name<Arg>();
        }
        else if constexpr (std::meta::is_variable(Arg))
        {
            return scope_builder<Arg>::value;
        }
        else if constexpr (std::meta::is_value(Arg) ||
            std::meta::is_object(Arg))
        {
            return value_name<Arg>::storage;
        }
        else
        {
            // template template arguments and others
            constexpr auto name_view = std::meta::display_string_of(Arg);
            return fixed_string<name_view.size()>(name_view);
        }
    }

    // The name of a class template specialization whose template arguments
    // aren't all types, for instance times<2> or std::array<int,4>. The
    // arguments are separated by ',' without spaces, as the partial
    // specialization of qualified_name_of for type arguments does.
    template <std::meta::info Specialization>
    struct specialization_name
    {
        static constexpr auto args = std::define_static_array(
            std::meta::template_arguments_of(Specialization));

        template <std::size_t I>
        static consteval auto fragment() noexcept
        {
            if constexpr (I == 0)
                return template_argument_name<args[I]>();
            else
                return fixed_string(",") + template_argument_name<args[I]>();
        }

        static consteval auto get_args_name() noexcept
        {
            if constexpr (args.size() == 0)
            {
                return fixed_string("");
            }
            else
            {
                return ([]<std::size_t... Is>(std::index_sequence<Is...>) {
                    return (fragment<Is>() + ...);
                })(std::make_index_sequence<args.size()>{});
            }
        }

        static constexpr auto value =
            scope_builder<std::meta::template_of(Specialization)>::value +
            fixed_string("<") + get_args_name() + fixed_string(">");
    };
}    // namespace hpx::util::detail

namespace hpx::util {

    /// The qualified name of the type \a T, the same for every compiler and
    /// platform: for instance "app::request", "app::times<2>" or
    /// "app::wrap<app::request,std::int32_t>". Integer types are named by the
    /// fixed width type of their signedness and size ("std::uint64_t" for
    /// unsigned long on LP64 platforms), as the names of these types differ
    /// between platforms. Types without a name of their own
    /// (closure types, unnamed classes) fall back to
    /// std::meta::display_string_of, which depends on the compiler; name a
    /// lambda through the variable that holds it, with
    /// qualified_name_of_entity, instead.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct qualified_name_of
    {
    private:
        static constexpr auto dT = dealias(^^T);

        static consteval auto make() noexcept
        {
            // function types, with their return and parameter types named
            // the same way as other types
            if constexpr (std::is_function_v<T>)
                return detail::function_type_name<T>::value;
            // specializations with arguments that aren't types; those with
            // only type arguments use the partial specialization below
            else if constexpr (std::meta::has_template_arguments(dT))
                return detail::specialization_name<dT>::value;
            else
                return detail::scope_builder<dT>::value;
        }

        static constexpr auto storage = make();

    public:
        /// \returns the qualified name as a null terminated string with
        ///          static storage duration
        [[nodiscard]] static constexpr char const* get() noexcept
        {
            return storage.data;
        }
    };

    // Partial specialization for templates with type arguments only
    HPX_CXX_CORE_EXPORT template <template <typename...> typename T,
        typename... Args>
    struct qualified_name_of<T<Args...>>
    {
    private:
        static constexpr auto dT = dealias(^^T);
        static constexpr auto scoped_name = detail::scope_builder<dT>::value;

        template <std::size_t I, typename Arg>
        static consteval auto fragment() noexcept
        {
            if constexpr (I == 0)
                return detail::make_fixed<qualified_name_of<Arg>::get>();
            else
                return detail::fixed_string(",") +
                    detail::make_fixed<qualified_name_of<Arg>::get>();
        }

        static consteval auto make_args_list() noexcept
        {
            return ([]<std::size_t... Is>(std::index_sequence<Is...>) {
                return (fragment<Is, Args>() + ...);
            })(std::make_index_sequence<sizeof...(Args)>{});
        }

        // Recursively call qualified_name_of for each arg
        static consteval auto get_args_name() noexcept
        {
            if constexpr (sizeof...(Args) == 0)
            {
                return detail::fixed_string("");
            }
            else
            {
                // The lambda templ param trick allows this computation
                // to be done at compile time.
                return make_args_list();
            }
        }

        // Final string
        static constexpr auto storage = scoped_name +
            detail::fixed_string("<") + get_args_name() +
            detail::fixed_string(">");

    public:
        [[nodiscard]] static constexpr char const* get() noexcept
        {
            return storage.data;
        }
    };

    /// The qualified name of a named entity: a namespace, a variable, a
    /// function or a type, given as its reflection, for instance
    /// qualified_name_of_entity<^^app::scale>. A function is named with its
    /// parameter types ("app::scale(std::int32_t)"), as it may be one of
    /// several overloads, and a class template specialization with its
    /// template arguments, as qualified_name_of names them. A lambda held by a variable
    /// at namespace scope gets the variable's name, the same for every
    /// compiler, unlike the name of its closure type.
    HPX_CXX_CORE_EXPORT template <std::meta::info Entity>
    struct qualified_name_of_entity
    {
    private:
        static consteval auto make() noexcept
        {
            if constexpr (std::meta::is_function(Entity))
            {
                // with its parameter types, the same name the function gets
                // as a template argument
                return detail::function_name<Entity>();
            }
            else if constexpr (std::meta::is_type(Entity) &&
                std::meta::has_template_arguments(Entity))
            {
                // a specialization keeps its template arguments, the same
                // name qualified_name_of gives it
                return detail::make_fixed<
                    qualified_name_of<typename[:Entity:]>::get>();
            }
            else
            {
                return detail::scope_builder<Entity>::value;
            }
        }

        static constexpr auto storage = make();

    public:
        /// \returns the qualified name as a null terminated string with
        ///          static storage duration
        [[nodiscard]] static constexpr char const* get() noexcept
        {
            return storage.data;
        }
    };
}    // namespace hpx::util

#endif
