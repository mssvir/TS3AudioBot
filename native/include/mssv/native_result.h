// TSLib contributors. Licensed under OSL-3.0.
#pragma once
#include <functional>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>
namespace mssv {
template<class T,class E> class NativeResult;
template<class E> class NativeErrorResult {
    std::optional<E> error_;
    explicit NativeErrorResult(E e):error_(std::move(e)){}
public:
    NativeErrorResult()=default;
    static NativeErrorResult failure(E e){return NativeErrorResult(std::move(e));}
    bool ok()const noexcept{return !error_;}
    explicit operator bool()const noexcept{return ok();}
    const E& error()const{return error_.value();}
    void unwrap()const{if(!ok())throw std::logic_error("Called unwrap on error");}
    template<class T> NativeResult<T,E> with_value(T v)const;
};
template<class T,class E> class NativeResult {
    std::variant<T,E> data_;
    template<std::size_t I,class U> NativeResult(std::in_place_index_t<I> i,U&& v):data_(i,std::forward<U>(v)){}
public:
    static NativeResult success(T v){return NativeResult(std::in_place_index<0>,std::move(v));}
    static NativeResult failure(E e){return NativeResult(std::in_place_index<1>,std::move(e));}
    bool ok()const noexcept{return data_.index()==0;}
    explicit operator bool()const noexcept{return ok();}
    const T& value()const&{return std::get<0>(data_);}
    T&& value()&&{return std::get<0>(std::move(data_));}
    const E& error()const&{return std::get<1>(data_);}
    T value_or(T fallback)const{return ok()?value():std::move(fallback);}
    const T& unwrap()const&{if(!ok())throw std::logic_error("Called unwrap on error");return value();}
    NativeErrorResult<E> only_error()const{return ok()?NativeErrorResult<E>{}:NativeErrorResult<E>::failure(error());}
    template<class F> auto map(F&& f)const{
        using U=std::remove_cvref_t<std::invoke_result_t<F,const T&>>;
        return ok()?NativeResult<U,E>::success(std::invoke(std::forward<F>(f),value())):NativeResult<U,E>::failure(error());
    }
    template<class F> auto map_error(F&& f)const{
        using U=std::remove_cvref_t<std::invoke_result_t<F,const E&>>;
        return ok()?NativeResult<T,U>::success(value()):NativeResult<T,U>::failure(std::invoke(std::forward<F>(f),error()));
    }
};
template<class E> template<class T> NativeResult<T,E> NativeErrorResult<E>::with_value(T v)const{
    return ok()?NativeResult<T,E>::success(std::move(v)):NativeResult<T,E>::failure(error());
}
template<class T,class E> NativeResult<T,E> native_flat(const NativeResult<NativeResult<T,E>,E>& r){
    return r.ok()?r.value():NativeResult<T,E>::failure(r.error());
}
template<class E> NativeErrorResult<E> native_flat(const NativeResult<NativeErrorResult<E>,E>& r){
    return r.ok()?r.value():NativeErrorResult<E>::failure(r.error());
}
}
