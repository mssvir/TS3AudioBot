#include "mssv/token_expiry.h"
#include <cassert>
#include <iostream>
using mssv::TokenExpiry;
int main(){
    constexpr auto max=TokenExpiry::max_tick;
    assert(TokenExpiry::add(100,200)==300);
    assert(TokenExpiry::add(100,-101)==0);
    assert(TokenExpiry::add(max-1,2)==max);
    assert(TokenExpiry::add(100,INT64_MAX)==max);
    assert(TokenExpiry::add(100,INT64_MIN)==0);
    assert(TokenExpiry::add(max, -1)==max);
    assert(!TokenExpiry::add(-1,2));
    assert(!TokenExpiry::add(max+1,2));
    assert(TokenExpiry::active(100,100));
    assert(!TokenExpiry::active(101,100));
    assert(TokenExpiry::active(101,max));
    assert(!TokenExpiry::active(-1,max));
    assert(!TokenExpiry::active(0,max+1));
    std::cout<<"NATIVE_TOKEN_EXPIRY_PASS\n";
}
