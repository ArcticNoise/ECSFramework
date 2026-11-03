#pragma once

#include <ecs/EStatus.hpp>

#include <optional>
#include <utility>

namespace ecs
{

    template <typename T>
    class Result
    {
    public:
        [[nodiscard]] static Result ok(T value)
        {
            return Result{std::optional<T>(std::move(value)), EStatus::Ok, ""};
        }

        [[nodiscard]] static Result err(EStatus status, const char* message = "")
        {
            return Result{std::nullopt, status, message};
        }

        [[nodiscard]] bool has_value() const
        {
            return value_.has_value();
        }

        [[nodiscard]] T& value()
        {
            return *value_;
        }

        [[nodiscard]] const T& value() const
        {
            return *value_;
        }

        [[nodiscard]] EStatus status() const
        {
            return status_;
        }

        [[nodiscard]] const char* message() const
        {
            return message_;
        }

    private:
        Result(std::optional<T> value, EStatus status, const char* message)
            : value_(std::move(value)),
              status_(status),
              message_(message != nullptr ? message : "")
        {
        }

        std::optional<T> value_{};
        EStatus status_ = EStatus::Internal;
        const char* message_ = "";
    };

} // namespace ecs
