# Licensed under GPLv3 or any later version
"""Generate the compression comparison from the standalone savestate tests."""
from pathlib import Path
import sys

d = Path(sys.argv[1]).parent
gen=Path(sys.argv[1]).read_text(encoding='utf8').split("int main(){")[0]
src=(Path(__file__).resolve().parents[3]/'src/common/zstd_compression.cpp').read_text(encoding='utf8')
code=gen+r"""
#include <chrono>
namespace Common::Compression {
using s32=int;
"""
code+=src[src.index('std::vector<u8> CompressDataZSTD('):src.index('CompressedState CompressState(')]
code+=r"""
}
int main(){
 using namespace Common::Compression;
 using namespace std::chrono;
 std::mt19937 rng(47);
 constexpr auto MiB=1024*1024;
 Bytes raw(96*MiB);
 for(int n: {2,12}){
    for(int i=0;i<n*MiB;++i)raw[i]=rng();
    auto reference=CompressDataZSTDDefault(raw);
    std::vector<double> times[2];
    for(int round=0;round<10;++round) {
      for(int i=0;i<=1;++i){
        int id=(i+round)%2;
        auto start=steady_clock::now();
        double t;
        if(id==0){
          auto old=CompressDataZSTDDefault(raw);
          t=duration<double,std::milli>(steady_clock::now()-start).count();
          assert(old==reference);
        }else{
          auto fresh=CompressState(raw);
          t=duration<double,std::milli>(steady_clock::now()-start).count();
          assert(fresh.size==reference.size() && !memcmp(fresh.data.get(),reference.data(),fresh.size));
        }
        if (round) times[id].push_back(t);
      }
    }
    for(auto& list:times)std::sort(list.begin(),list.end());
    std::cout<<"96 MiB synthetic input ("<<n<<" MiB random prefix), "<<reference.size()<<" bytes encoded, median of 9: "<<times[0][4]<<" ms -> "<<times[1][4]<<" ms, identical\n";
 }
}
"""
(d/'bench11.cpp').write_text(code,encoding='utf8')
