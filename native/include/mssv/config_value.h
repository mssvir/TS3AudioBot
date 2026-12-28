// Licensed under the Open Software License v. 3.0.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <utility>
namespace mssv {
// Typed configuration inheritance boundary. No TOML/JSON parser here.
// Parents are immutable graph links to avoid dangling references and cycles.
// The owner serializes updates, and supplies the parser-specific validator.
template<class T> class ConfigValue final {
public:
    using Ptr=std::shared_ptr<const ConfigValue>;
    explicit ConfigValue(T fallback,Ptr parent={}):fallback_(std::move(fallback)),parent_(std::move(parent)){}
    [[nodiscard]] const T& value()const noexcept {
        if(local_)return *local_;
        if(parent_)return parent_->value();
        return fallback_;
    }
    [[nodiscard]] bool explicit_value()const noexcept{return local_.has_value();}
    // Validation occurs before publication. A rejected update retains value.
    template<class Validator> bool set(T value,Validator&& validate){
        if(!validate(value))return false;
        local_=std::move(value);return true;
    }
    void clear()noexcept{local_.reset();}
private:
    T fallback_;const Ptr parent_;std::optional<T> local_;
};
}
