#pragma once

#include <coroutine>
#include <exception>
#include <utility>
#include <vector>

namespace nd_prover::port {

// The driver resumes structural introductions without nesting C++ calls.
class SearchStep {
public:
    struct promise_type;
    using Handle = std::coroutine_handle<promise_type>;

    struct promise_type {
        SearchStep get_return_object() {
            return SearchStep(Handle::from_promise(*this));
        }

        std::suspend_always initial_suspend() const noexcept {
            return {};
        }

        std::suspend_always final_suspend() const noexcept {
            return {};
        }

        struct AwaitChild {
            promise_type& parent;

            bool await_ready() const noexcept {
                return false;
            }

            void await_suspend(Handle) const noexcept {
            }

            bool await_resume() const {
                if (parent.error) {
                    std::rethrow_exception(std::exchange(parent.error, {}));
                }
                return parent.result;
            }
        };

        AwaitChild yield_value(SearchStep next) noexcept {
            child = std::exchange(next.handle_, {});
            return {*this};
        }

        void return_value(bool value) noexcept {
            result = value;
        }

        void unhandled_exception() noexcept {
            error = std::current_exception();
        }

        Handle child;
        std::exception_ptr error;
        bool result = false;
    };

    SearchStep(const SearchStep&) = delete;
    SearchStep& operator=(const SearchStep&) = delete;

    SearchStep(SearchStep&& other) noexcept : handle_(std::exchange(other.handle_, {})) {
    }

    ~SearchStep() {
        if (handle_) {
            handle_.destroy();
        }
    }

    bool run() && {
        std::vector<SearchStep> steps;
        steps.push_back(std::move(*this));
        while (true) {
            const auto active = steps.back().handle_;
            auto& promise = active.promise();
            active.resume();
            if (!active.done()) {
                SearchStep child(std::exchange(promise.child, {}));
                steps.push_back(std::move(child));
                continue;
            }
            const bool result = promise.result;
            auto error = std::move(promise.error);
            steps.pop_back();
            if (steps.empty()) {
                if (error) {
                    std::rethrow_exception(error);
                }
                return result;
            }
            auto& parent = steps.back().handle_.promise();
            parent.result = result;
            parent.error = std::move(error);
        }
    }

private:
    explicit SearchStep(Handle handle) : handle_(handle) {
    }

    Handle handle_;
};

} // namespace nd_prover::port
