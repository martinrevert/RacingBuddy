#pragma once

#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace rb {

enum class ErrorCode : uint32_t {
    None = 0,
    InvalidArgument,
    NotFound,
    NotConnected,
    Timeout,
    BufferFull,
    BufferEmpty,
    ParseError,
    IoError,
    DatabaseError,
    UnsupportedVehicle,
    GuardrailViolation,
    InvalidNumericValue,
    InternalError
};

[[nodiscard]] constexpr std::string_view ErrorCodeToString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::None:                return "None";
        case ErrorCode::InvalidArgument:     return "InvalidArgument";
        case ErrorCode::NotFound:            return "NotFound";
        case ErrorCode::NotConnected:        return "NotConnected";
        case ErrorCode::Timeout:             return "Timeout";
        case ErrorCode::BufferFull:          return "BufferFull";
        case ErrorCode::BufferEmpty:         return "BufferEmpty";
        case ErrorCode::ParseError:          return "ParseError";
        case ErrorCode::IoError:             return "IoError";
        case ErrorCode::DatabaseError:       return "DatabaseError";
        case ErrorCode::UnsupportedVehicle:  return "UnsupportedVehicle";
        case ErrorCode::GuardrailViolation:  return "GuardrailViolation";
        case ErrorCode::InvalidNumericValue: return "InvalidNumericValue";
        case ErrorCode::InternalError:       return "InternalError";
    }
    return "Unknown";
}

// Zero-allocation Result<T, E> compatible with C++20 hot paths (no exceptions).
template <typename T, typename E = ErrorCode>
class [[nodiscard]] Result {
public:
    constexpr Result(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>)
        : storage_(std::in_place_index<0>, value) {}

    constexpr Result(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>)
        : storage_(std::in_place_index<0>, std::move(value)) {}

    constexpr Result(const E& error) noexcept(std::is_nothrow_copy_constructible_v<E>)
        : storage_(std::in_place_index<1>, error) {}

    constexpr Result(E&& error) noexcept(std::is_nothrow_move_constructible_v<E>)
        : storage_(std::in_place_index<1>, std::move(error)) {}

    [[nodiscard]] constexpr bool has_value() const noexcept { return storage_.index() == 0; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return has_value(); }

    [[nodiscard]] constexpr T& value() & noexcept { return std::get<0>(storage_); }
    [[nodiscard]] constexpr const T& value() const& noexcept { return std::get<0>(storage_); }
    [[nodiscard]] constexpr T&& value() && noexcept { return std::get<0>(std::move(storage_)); }

    [[nodiscard]] constexpr E& error() & noexcept { return std::get<1>(storage_); }
    [[nodiscard]] constexpr const E& error() const& noexcept { return std::get<1>(storage_); }

    template <typename U>
    [[nodiscard]] constexpr T value_or(U&& fallback) const& {
        return has_value() ? value() : static_cast<T>(std::forward<U>(fallback));
    }

private:
    std::variant<T, E> storage_;
};

template <typename E>
class [[nodiscard]] Result<void, E> {
public:
    constexpr Result() noexcept : hasValue_(true), error_{} {}
    constexpr Result(E error) noexcept : hasValue_(false), error_(std::move(error)) {}

    [[nodiscard]] static constexpr Result Ok() noexcept { return Result(); }

    [[nodiscard]] constexpr bool has_value() const noexcept { return hasValue_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hasValue_; }
    [[nodiscard]] constexpr const E& error() const noexcept { return error_; }

private:
    bool hasValue_;
    E error_;
};

} // namespace rb
