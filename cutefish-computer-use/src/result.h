// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <string>
#include <utility>
#include <variant>

namespace computer_use {

template<typename T>
class Result
{
public:
    static Result ok(T value) { return Result(std::in_place_index<0>, std::move(value)); }
    static Result err(std::string message) { return Result(std::in_place_index<1>, std::move(message)); }

    bool isOk() const { return m_data.index() == 0; }
    explicit operator bool() const { return isOk(); }

    const T& value() const& { return std::get<0>(m_data); }
    T& value() & { return std::get<0>(m_data); }
    T&& value() && { return std::get<0>(std::move(m_data)); }

    const std::string& error() const& { return std::get<1>(m_data); }
    std::string&& error() && { return std::get<1>(std::move(m_data)); }

private:
    template<size_t I, typename Arg>
    Result(std::in_place_index_t<I> index, Arg&& arg) : m_data(index, std::forward<Arg>(arg)) {}

    std::variant<T, std::string> m_data;
};

template<>
class Result<void>
{
public:
    static Result ok() { return Result(true, {}); }
    static Result err(std::string message) { return Result(false, std::move(message)); }

    bool isOk() const { return m_ok; }
    explicit operator bool() const { return m_ok; }

    const std::string& error() const& { return m_error; }
    std::string&& error() && { return std::move(m_error); }

private:
    Result(bool ok, std::string error) : m_ok(ok), m_error(std::move(error)) {}

    bool m_ok = false;
    std::string m_error;
};

} // namespace computer_use
