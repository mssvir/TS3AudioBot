#include "mssv/playlist_cursor.h"
#include <cassert>
#include <iostream>
#include <limits>
using namespace mssv;
int main() {
    // Managed normal-order reference, with manual versus natural transitions.
    for(int length=0;length<=5;++length) for(int index=-2;index<=length+2;++index)
    for(auto loop:{PlaylistLoop::off,PlaylistLoop::one,PlaylistLoop::all})
    for(auto direction:{PlaylistMove::current,PlaylistMove::next,PlaylistMove::previous})
    for(bool manual:{false,true}) {
        PlaylistCursor cursor;cursor.set_index(index);
        auto expected_index=index;std::optional<std::int32_t> expected;
        if(length){
            if(expected_index<0||expected_index>=length)expected_index=0;
            if(direction==PlaylistMove::current||(loop==PlaylistLoop::one&&!manual))expected=expected_index;
            else{
                expected_index=(expected_index+(direction==PlaylistMove::next?1:-1)+length)%length;
                bool ended=direction==PlaylistMove::next?expected_index==0:expected_index==length-1;
                if(!(loop==PlaylistLoop::off&&ended&&!manual))expected=expected_index;
            }
        }
        assert(cursor.move(length,loop,direction,manual)==expected);
        assert(cursor.index()==expected_index);
    }
    PlaylistCursor c;c.set_index(std::numeric_limits<int>::max()-1);
    assert(c.move(std::numeric_limits<int>::max(),PlaylistLoop::all,PlaylistMove::next,true)==0);
    std::cout<<"NATIVE_PLAYLIST_CURSOR_PASS\n";
}
