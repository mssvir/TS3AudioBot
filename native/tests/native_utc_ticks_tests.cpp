#include "mssv/native_utc_ticks.h"
#include <cassert>
#include <iostream>
#include <limits>
int main(){
    using mssv::unix_time_to_ticks;
    assert(unix_time_to_ticks(0,0)==621355968000000000LL);
    assert(unix_time_to_ticks(-62135596800LL,0)==0);
    assert(unix_time_to_ticks(253402300799LL,999999999)==mssv::TokenExpiry::max_tick);
    assert(unix_time_to_ticks(-1,999999999)==621355967999999999LL);
    assert(!unix_time_to_ticks(-62135596801LL,0));
    assert(!unix_time_to_ticks(253402300800LL,0));
    assert(!unix_time_to_ticks(0,-1));
    assert(!unix_time_to_ticks(0,1000000000LL));
    assert(!unix_time_to_ticks(std::numeric_limits<std::int64_t>::max(),0));
    assert(mssv::utc_now_ticks().has_value());
    std::cout<<"NATIVE_UTC_TICKS_PASS\n";
}
