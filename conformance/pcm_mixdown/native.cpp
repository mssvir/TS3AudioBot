// Licensed under the Open Software License v. 3.0.
#include "mssv/pcm_managed_mixdown.h"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

int main(int argc,char** argv)
{
    try {
        if(argc!=2)throw std::runtime_error("expected corpus path");
        std::ifstream in(argv[1]);
        if(!in)throw std::runtime_error("cannot open corpus");
        mssv::PcmManagedMixdown<8> mix;
        std::string line;
        std::size_t rows=0;
        while(std::getline(in,line)){
            if(++rows>256)throw std::runtime_error("row cap");
            std::istringstream row(line);
            char op{};
            if(!(row>>op))throw std::runtime_error("empty row");
            if(op=='W'){
                unsigned sender{},frames{};
                int left{},right{};
                if(!(row>>sender>>frames>>left>>right)||sender<1||sender>8||
                    frames<1||frames>9000||left< -32768||left>32767||right< -32768||right>32767)
                    throw std::runtime_error("invalid write row");
                std::vector<std::uint8_t> data(frames*4);
                const auto l=static_cast<std::uint16_t>(left),r=static_cast<std::uint16_t>(right);
                for(std::size_t i=0;i<data.size();i+=4){
                    data[i]=static_cast<std::uint8_t>(l);data[i+1]=static_cast<std::uint8_t>(l>>8);
                    data[i+2]=static_cast<std::uint8_t>(r);data[i+3]=static_cast<std::uint8_t>(r>>8);
                }
                const auto written=mix.write(static_cast<std::uint16_t>(sender),data);
                using Input=mssv::PcmManagedMixdown<8>::Input;
                if((written.status!=Input::accepted&&written.status!=Input::full)||
                    written.accepted_bytes>data.size()||written.accepted_bytes%4)
                    throw std::runtime_error("write status");
            }else if(op=='R'){
                unsigned requested{};
                if(!(row>>requested)||requested>32768||requested%4)
                    throw std::runtime_error("invalid read row");
                std::vector<std::uint8_t> out(requested+8,0x5a);
                const auto count=mix.read(out,0,requested);
                if(!count||*count>requested||*count%4||
                    !std::all_of(out.begin()+*count,out.end(),[](auto b){return b==0x5a;}))
                    throw std::runtime_error("invalid read/canary");
                std::cout<<std::dec<<*count<<":";
                for(std::size_t i=0;i<*count;++i)
                    std::cout<<std::hex<<std::setw(2)<<std::setfill('0')<<static_cast<unsigned>(out[i]);
                std::cout<<"\n";
            }else throw std::runtime_error("unknown operation");
            std::string extra;
            if(row>>extra)throw std::runtime_error("extra field");
        }
        if(!in.eof()||rows==0)throw std::runtime_error("corpus read failure");
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
