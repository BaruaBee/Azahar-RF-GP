"""Generate C++20 tests using the production transfer loop. See recovery21.py for transactions."""
from pathlib import Path
import sys

am = Path(__file__).resolve().parents[3] / "src/core/hle/service/am"
source = (am / "am.cpp").read_text(encoding="utf8")
loop = source[source.index("            // A bounded burst"):source.index("            InstallStatus install_res =")]
begin = source.index('    const u64 offset_max = offset + length;', source.index('CIAFile::WriteContentData('))
ranges = source[begin:source.index('            // Paths are prepared',begin)]
close_start = source.index('    bool complete;', source.index('bool CIAFile::Close()'))
close = source[close_start:source.index('    if (transaction)',close_start)]
out = r'''
#include <cassert>
#include <memory>
#include <new>
#include <thread>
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
constexpr u64 MiB=1024*1024;
bool filling=false;
int bursts=0;
u8 pattern(u64 i) {return static_cast<u8>((i*17)^(i>>13)^(i>>20));}
struct Input {
    u64 size,read=0;
    int stall=0,calls=0;
    u64 limit=700001;
    bool check=false,slow=false;
    u64 GetSize(){return size;}
    u64 ReadBytes(u8* data,u64 n){
        if(++calls==stall)return 0;
        if(!filling)++bursts;
        filling=true;
        n=std::min(n,limit);
        assert(n<=MiB && read+n<=size);
        if(slow)std::this_thread::sleep_for(std::chrono::milliseconds(170));
        if(check)for(u64 i=0;i<n;i++)data[i]=pattern(read+i);
        read+=n;return n;
    }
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
    bool check=false,slow=false;
    Result Write(u64 offset,u64 n,bool,bool,u8* data){
        filling=false;
        assert(offset==written && n && n<=MiB);
        if(check)for(u64 i=0;i<n;i++)assert(data[i]==pattern(offset+i));
        if(slow)std::this_thread::sleep_for(std::chrono::milliseconds(170));
        written+=n;
        return {n-short_write};
    }
    const char* VerificationFailure() const {return "integrity";}
    bool Close(){return close;}
};
struct Control {
    void error(const char* why){reason=why;}
    std::function<bool(u64,u64)> progress;
    std::string reason;
};
enum class InstallStatus {Success, ErrorAborted};
InstallStatus run(Input* in_file,Output& installFile,Control* control,bool is_compressed=false){
    bool local_game=control!=nullptr;
    filling=false;bursts=0;
    std::function<void(u64,u64)> update_callback;
''' + loop + r'''
    return InstallStatus::Success;
}
struct Layout {
    std::vector<u64> sizes;
    const Layout& GetTitleMetadata() const {return *this;}
    std::size_t GetContentCount() const {return sizes.size();}
    u64 GetContentOffset() const { return 0x5000; }
    u64 GetContentSize(std::size_t i) const { return sizes.at(i); }
};
void append_ranges(const Layout& container, std::vector<u64>& content_written,
                   u64 offset,u64 length,bool transaction){
''' + ranges + r'''
            assert(available_to_write>0 && available_to_write<=length);
            content_written[i]+=available_to_write;
        }
    }
}
bool completed(const Layout& container,const std::vector<u64>& content_written,
               bool is_cancel=false,bool verification_failed=false){
    enum class CIAInstallState { TMDLoaded };
    auto install_state=CIAInstallState::TMDLoaded;
    bool from_cdn=false,is_done=false;
''' + close + r'''
    return complete;
}
void check_ranges(){
    Layout contents{{0,23,MiB-1,0,3*MiB+7,0}};
    for(int i=0;i<600;++i)contents.sizes.push_back(i%7==0 ? 0 : 271u*i);
    const auto& sizes=contents.sizes;
    u64 end=contents.GetContentOffset();
    for(auto n:sizes)end+=n;
    for(bool tx:{false,true}){
        std::vector<u64> seen(sizes.size());
        for(u64 at=0;at<end+MiB;at+=MiB){
            append_ranges(contents,seen,at,MiB,tx);
            u64 base=contents.GetContentOffset();
            for(size_t i=0;i<sizes.size();i++){
                const auto expected=at+MiB<=base ? 0 : std::min(at+MiB-base,sizes[i]);
                assert(seen[i]==expected);
                base+=sizes[i];
            }
        }
        assert(seen==sizes && completed(contents,seen));
        assert(!completed(contents,seen,true) && !completed(contents,seen,false,true));
        for(size_t i=0;i<seen.size();++i)if(seen[i]){
            --seen[i];assert(!completed(contents,seen));++seen[i];
        }
        seen.pop_back();assert(!completed(contents,seen));
    }
    std::cout<<"PASS 606 content ranges, completeness, holes, crossing blocks, metadata tail and non-transactional path\n";
}
int main(){
    check_ranges();
    u64 last=0;
    Control c{[&](u64 done,u64 total){assert(done>=last && done<=total);last=done;return true;}};
    Input in{(5ULL<<30)+21};Output out;
    assert(run(&in,out,&c)==InstallStatus::Success && last==in.size && out.written==last);
    Control ok{[](u64,u64){return true;}};
    for(u64 size:std::initializer_list<u64>{1ULL,MiB-1ULL,MiB,2*MiB-1ULL,2*MiB,4*MiB+3ULL,7*MiB,8*MiB,19*MiB+123ULL}){
        Input sample{size};Output dest;sample.check=dest.check=true;
        assert(run(&sample,dest,&ok)==InstallStatus::Success && dest.written==size);
    }
    for(int which=0;which<3;++which){
        Input sample{256*MiB};sample.limit=MiB;Output dest;
        assert(run(&sample,dest,which==2?nullptr:&ok,which==1)==InstallStatus::Success);
        assert(dest.written==sample.size);
        if(which==0){
            assert(bursts>=32 && bursts<=128);
            std::cout<<"PASS 256 MiB synthetic transfer, "<<bursts<<" grouped reads vs 256 single-block rounds\n";
        }else assert(bursts==256);
    }
    for(int i=0;i<2;++i){
        Input sample{19*MiB};sample.limit=MiB;Output dest;
        sample.slow=i==0;dest.slow=i==1;
        int polls=0;
        Control stop{[&](u64,u64){return ++polls<2;}};
        assert(run(&sample,dest,&stop)==InstallStatus::ErrorAborted);
        assert(dest.written==(i?MiB:0) && sample.read==(i?4*MiB:MiB));
    }
    Input cut{10*MiB};Output dest;cut.limit=MiB;cut.stall=7;
    assert(run(&cut,dest,&ok)==InstallStatus::ErrorAborted && dest.written==4*MiB);
    std::cout<<"PASS byte pattern, partial reads, tail lengths, serial fallback, cancel during read/write, interrupted burst\n";
    for(int i=0;i<4;i++){
        Input small{1000001};Output dest;
        if(i==0)small.stall=2;
        if(i==1)dest.short_write=true;
        if(i==2)dest.close=false;
        Control stop{[i](u64 done,u64){return i!=3 || !done;}};
        assert(run(&small,dest,&stop)==InstallStatus::ErrorAborted);
        const char* expected[]={"source_read","stage_write","stage_finish",""};
        assert(stop.reason==expected[i]);
    }
    std::cout<<"PASS cancellation, 5 GiB + 21 bytes, short read/write and close error\n";
}
'''
Path(sys.argv[1]).write_text(out, encoding="utf8")
