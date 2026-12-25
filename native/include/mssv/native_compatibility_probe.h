// TS3AudioBot contributors. Licensed under OSL-3.0.
// Offline native document probe. Never reports legacy LiteDB compatibility.
#pragma once
#include "mssv/native_db_store.h"
#include <ostream>
namespace mssv {
inline int native_compatibility_probe(int directory,const char* filename,std::ostream& out){
    out<<"runtime=C++20\nstorage=native-documents-v1\n";
    NativeConfigIo status=NativeConfigIo::invalid;
    try{status=NativeDbStore::probe_offline(directory,filename);}catch(...){}
    if(status==NativeConfigIo::ok){out<<"database_probe=compatible\n";return 0;}
    out<<(status==NativeConfigIo::missing?"database_probe=missing\n":"database_probe=incompatible\n");
    return 3;
}
}
