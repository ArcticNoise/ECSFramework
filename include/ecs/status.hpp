#pragma once

#include <cstdint>
#include <optional>
#include <utility>

namespace ecs {

enum class Status : std::uint8_t {
    Ok = 0,
    InvalidEntity,
    InvalidComponent,
    InvalidSystem,
    AlreadyExists,
    NotFound,
    CapacityExceeded,
    CycleDetected,
    AccessConflict, // strict_unspecified_conflicts
    DuplicateRegistration,
    NotSingleton,
    IsSingleton,
    WorldNotBuilt, // update() before bake, or register_* after the first successful build()
    Internal,
};

template <typename T>
class Result {
public:
    [[nodiscard]] static Result ok(T value) {
        return Result{std::optional<T>(std::move(value)), Status::Ok, ""};
    }

    [[nodiscard]] static Result err(Status status, const char* message = "") {
        return Result{std::nullopt, status, message};
    }

    [[nodiscard]] bool has_value() const { return value_.has_value(); }

    [[nodiscard]] T& value() { return *value_; }

    [[nodiscard]] const T& value() const { return *value_; }

    [[nodiscard]] Status status() const { return status_; }

    [[nodiscard]] const char* message() const { return message_; }

private:
    Result(std::optional<T> value, Status status, const char* message)
        : value_(std::move(value)),
          status_(status),
          message_(message != nullptr ? message : "") {}

    std::optional<T> value_{};
    Status status_ = Status::Internal;
    const char* message_ = "";
};

} // namespace ecs
