#include "mssv/permission_match.h"
#include <array>
#include <cassert>
#include <iostream>
#include <limits>
using namespace mssv;
int main(){
    using C=PermissionCompare;
    std::array<PermissionValue,2> values{{{1,-3},{2,7}}};
    for(auto op:{C::equal,C::not_equal,C::greater,C::greater_equal,C::less,C::less_equal}){
        for(int rhs:{-4,-3,-2}){
            bool expected=false;
            switch(op){
                case C::equal:expected=-3==rhs;break;case C::not_equal:expected=-3!=rhs;break;
                case C::greater:expected=-3>rhs;break;case C::greater_equal:expected=-3>=rhs;break;
                case C::less:expected=-3<rhs;break;case C::less_equal:expected=-3<=rhs;break;
            }
            std::array<PermissionRule,1> rules{{{1,op,rhs}}};
            assert(matches_permissions(values,rules)==expected);
        }
    }
    std::array<PermissionRule,2> any{{{1,C::equal,0},{2,C::greater,3}}};
    assert(matches_permissions(values,any));
    std::array<PermissionRule,1> absent{{{3,C::not_equal,0}}};
    assert(!matches_permissions(values,absent));
    assert(!matches_permissions({},any));
    std::array<PermissionRule,2> duplicates{{{2,C::equal,7},{2,C::equal,0}}};
    assert(!matches_permissions(values,duplicates));
    assert(!permission_compare(1,static_cast<C>(99),1));
    assert(permission_compare(std::numeric_limits<int>::min(),C::less,std::numeric_limits<int>::max()));
    std::cout<<"NATIVE_PERMISSION_MATCH_PASS\n";
}
