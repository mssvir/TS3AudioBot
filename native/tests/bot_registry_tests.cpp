#include "mssv/bot_registry.h"
#include <cassert>
#include <iostream>
using R=mssv::BotRegistry<3>;
int main(){
    R r;auto a=r.reserve("alpha");assert(a&&a->created&&a->handle.id==0);
    auto dup=r.reserve("alpha");assert(dup&&!dup->created&&dup->handle==a->handle);
    assert(r.ready(a->handle));assert(r.running()==1);
    auto b=r.reserve("");auto c=r.reserve("");assert(b&&c&&b->handle.id!=c->handle.id);
    assert(!r.reserve("full"));assert(r.begin_stop(a->handle));assert(!r.reserve("alpha"));
    assert(!r.reserve("other"));assert(!r.ready(a->handle));assert(r.finish_stop(a->handle));
    auto d=r.reserve("alpha");assert(d&&d->handle.id==0&&d->handle.generation!=a->handle.generation);
    assert(!r.finish_stop(a->handle));assert(!r.begin_stop(a->handle));assert(r.ready(d->handle));
    r.shutdown();assert(!r.reserve("new"));assert(r.running()==0);
    for(std::size_t i=0;i<3;++i){auto h=r.at(i);assert(h&&r.phase(*h)==R::Phase::stopping);assert(r.finish_stop(*h));}
    assert(!r.at(0));assert(!r.at(3));assert(!r.ready(d->handle));
    std::cout<<"NATIVE_BOT_REGISTRY_PASS\n";
}
