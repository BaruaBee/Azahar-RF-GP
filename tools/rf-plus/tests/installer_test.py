"""Generate C++20 tests using the production transfer loop. See recovery21.py for transactions."""
from pathlib import Path
import sys

am = Path(__file__).resolve().parents[3] / "src/core/hle/service/am"
source = (am / "am.cpp").read_text(encoding="utf8")
loop = source[source.index("            // A bounded buffer"):source.index("            InstallStatus install_res =")]
out = r'''
#include <cassert>
#include <map>
#include <functional>
#include <chrono>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <unordered_set>
#include <vector>
#include <string>
using u64=uint64_t;
using u8=uint8_t;
struct Input {
    u64 size,read=0;
    int stall=0,calls=0;
    u64 GetSize(){return size;}
    u64 ReadBytes(void*,u64 n){if(++calls==stall)return 0; n=std::min<u64>(n,700001);read+=n;return n;}
};
constexpr int ResultVerificationFailed=1;
struct Result {
    int Code() const {return 0;}
    u64 n;
    bool Failed()const{return false;}
    u64 operator*()const{return n;}
};
struct Output {
    u64 written=0;
    bool short_write=false,close=true;
    Result Write(u64 offset,u64 n,bool,bool,void*){assert(offset==written);written+=n;return {n-short_write};}
    bool Close(){return close;}
};
struct Control {void error(const char*){} std::function<bool(u64,u64)> progress;};
enum class InstallStatus {Success, ErrorAborted};
InstallStatus run(Input* in_file,Output& installFile,Control* control){
    std::function<void(u64,u64)> update_callback;
''' + loop + r'''
    return InstallStatus::Success;
}
int main(){
    u64 last=0;
    Control c{[&](u64 done,u64 total){assert(done>=last && done<=total);last=done;return true;}};
    Input in{(5ULL<<30)+21};Output out;
    assert(run(&in,out,&c)==InstallStatus::Success && last==in.size && out.written==last);
    for(int i=0;i<4;i++){
        Input small{1000001};Output dest;
        if(i==0)small.stall=2;
        if(i==1)dest.short_write=true;
        if(i==2)dest.close=false;
        Control stop{[i](u64 done,u64){return i!=3 || !done;}};
        assert(run(&small,dest,&stop)==InstallStatus::ErrorAborted);
    }
    std::cout<<"PASS cancellation, 5 GiB + 21 bytes, short read/write and close error\n";
}
'''
Path(sys.argv[1]).write_text(out, encoding="utf8")
