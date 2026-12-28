#include "mssv/config_value.h"
#include <cassert>
#include <iostream>
#include <string>
using C=mssv::ConfigValue<int>;
int main(){
    auto p=std::make_shared<C>(10);C child(20,p);C own(30);
    auto valid=[](int v){return v>=0&&v<=100;};
    assert(child.value()==10&&!child.explicit_value());assert(own.value()==30);
    assert(p->set(42,valid)&&child.value()==42);
    assert(child.set(0,valid)&&child.explicit_value());
    assert(p->set(55,valid)&&child.value()==0);
    assert(!child.set(-1,valid)&&child.value()==0);
    child.clear();assert(child.value()==55&&!child.explicit_value());
    p->clear();assert(child.value()==10);p.reset();assert(child.value()==10);
    mssv::ConfigValue<std::string> text("default");
    assert(text.set("",[](const auto&){return true;})&&text.value().empty());
    text.clear();assert(text.value()=="default");
    std::cout<<"NATIVE_CONFIG_VALUE_PASS\n";
}
