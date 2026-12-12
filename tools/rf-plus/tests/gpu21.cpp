// Copyright 2015-2026 Citra Emulator Project / Azahar Emulator Project
// GPLv3 or later. See LICENSE.txt. Adapted for isolated regression testing.
#define LOG_WARNING(...)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <vector>
#include <random>
#include <cassert>
#include <list>
#include <mutex>
#include <thread>
#include <map>
#include <set>
#include <boost/container/small_vector.hpp>
using namespace std::chrono_literals;
using u64=uint64_t;
using u32=uint32_t;
using SurfaceId=int;
struct Entry{int surface_id;u64 frame,last_used_tick;bool operator==(const Entry&)const=default;};
struct Surface {u64 serial;u64 SerialIfAny()const{return serial;}};
struct PendingBlit {u64 src_serial;};
struct PendingCopy {u64 src_serial;};
struct Fb {int color_id,depth_id;auto operator<=>(const Fb&)const=default;};
struct Runtime {
    int reads=0;
    u64 tick=10; bool moving=false;
    u64 GetResourceFreeTick(){++reads;auto v=tick;tick+=moving;return v;}
    std::vector<PendingBlit> pending_blits;
    std::vector<PendingCopy> pending_copies;
    std::vector<std::pair<u64,u64>> late_uses;
bool newer(Surface& surface, u64 free_tick) {
    const u64 serial = surface.SerialIfAny();
    if (serial == 0) {
        return false;
    }
    for (const PendingBlit& pending : pending_blits) {
        if (pending.src_serial == serial) {
            return true;
        }
    }
    for (const PendingCopy& pending : pending_copies) {
        if (pending.src_serial == serial) {
            return true;
        }
    }
    // The collector already refreshed the timeline. An older snapshot can only
    // postpone retirement, never make an in-flight read look complete.
    for (std::size_t i = 0; i < late_uses.size(); i++) {
        if (late_uses[i].first != serial) {
            continue;
        }
        if (free_tick <= late_uses[i].second) {
            return true;
        }
        late_uses.erase(late_uses.begin() + i);
        return false;
    }
    return false;
}

bool older(Surface& surface) {
    const u64 serial = surface.SerialIfAny();
    if (serial == 0) {
        return false;
    }
    for (const PendingBlit& pending : pending_blits) {
        if (pending.src_serial == serial) {
            return true;
        }
    }
    for (const PendingCopy& pending : pending_copies) {
        if (pending.src_serial == serial) {
            return true;
        }
    }
    const u64 free_tick = GetResourceFreeTick();
    for (std::size_t i = 0; i < late_uses.size(); i++) {
        if (late_uses[i].first != serial) {
            continue;
        }
        if (free_tick <= late_uses[i].second) {
            return true;
        }
        late_uses.erase(late_uses.begin() + i);
        return false;
    }
    return false;
}

};
struct SurfaceStore:std::map<int,Surface>{
 std::vector<int> released;
 void erase(int id){assert(count(id));released.push_back(id);std::map<int,Surface>::erase(id);}
};
struct Collector {
 Runtime runtime;
 SurfaceStore slot_surfaces;
 std::map<Fb,int> framebuffers;
 std::set<int> slot_framebuffers;
 std::list<Entry> sentenced;
 u64 late_frame=30;
 int scans=0;
void RemoveFramebuffers(SurfaceId surface_id) {
    for (auto it = framebuffers.begin(); it != framebuffers.end();) {
        ++scans;const auto& params = it->first;
        if (params.color_id == surface_id || params.depth_id == surface_id) {
            slot_framebuffers.erase(it->second);
            it = framebuffers.erase(it);
        } else {
            it++;
        }
    }
}

void newer(bool at_once) {
    /// Frames (TickFrame, one a VBlank) a sentenced surface is kept for CreateSurface to take
    /// over: a game at 15 fps asks for a target again four VBlanks after it gave it up
    static constexpr u64 SENTENCED_FRAMES = 8;
    // Sentence appends in frame order. Refreshing the Vulkan timeline can enter the driver.
    if (sentenced.empty() ||
        (!at_once && late_frame - sentenced.front().frame < SENTENCED_FRAMES)) {
        return;
    }
    const u64 resource_free_tick = runtime.GetResourceFreeTick();
    boost::container::small_vector<SurfaceId, 16> ready;
    for (auto it = sentenced.begin(); it != sentenced.end();) {
        if (!at_once && late_frame - it->frame < SENTENCED_FRAMES) {
            break;
        }
        const SurfaceId surface_id = it->surface_id;
        const u64 resource_last_used_tick = it->last_used_tick;
        // Only ticks strictly below the completed bound may be retired.
        if (resource_free_tick <= resource_last_used_tick ||
            runtime.newer(slot_surfaces[surface_id], resource_free_tick)) {
            // Resource is still in-use, skip deletion
            it++;
            continue;
        }
        ready.push_back(surface_id);
        it = sentenced.erase(it);
    }
    if (ready.empty()) {
        return;
    }
    // Drop all referencing framebuffers before releasing their images. Preserve
    // surface destruction order so the slot allocator sees the same free list.
    // Small retirements are cheaper to scan directly than to sort and binary search.
    if (ready.size() <= 4) {
        for (const auto id : ready) {
            RemoveFramebuffers(id);
        }
    } else if (!framebuffers.empty()) {
        auto ids = ready;
        std::sort(ids.begin(), ids.end());
        const auto removing = [&](SurfaceId id) {
            return std::binary_search(ids.begin(), ids.end(), id);
        };
        for (auto it = framebuffers.begin(); it != framebuffers.end();) {
            ++scans;const auto& params = it->first;
            if (removing(params.color_id) || removing(params.depth_id)) {
                slot_framebuffers.erase(it->second);
                it = framebuffers.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto id : ready) {
        slot_surfaces.erase(id);
    }
}

void older(bool at_once) {
    /// Frames (TickFrame, one a VBlank) a sentenced surface is kept for CreateSurface to take
    /// over: a game at 15 fps asks for a target again four VBlanks after it gave it up
    static constexpr u64 SENTENCED_FRAMES = 8;
    // Sentence appends in frame order. Refreshing the Vulkan timeline can enter the driver.
    if (sentenced.empty() ||
        (!at_once && late_frame - sentenced.front().frame < SENTENCED_FRAMES)) {
        return;
    }
    const u64 resource_free_tick = runtime.GetResourceFreeTick();
    for (auto it = sentenced.begin(); it != sentenced.end();) {
        if (!at_once && late_frame - it->frame < SENTENCED_FRAMES) {
            break;
        }
        const SurfaceId surface_id = it->surface_id;
        const u64 resource_last_used_tick = it->last_used_tick;
        // Tick-values less than or equal to the current resource-tick are possibly still in-use.
        // Tick-values larger than the current resource-tick are not being utilized anymore and can
        // be safely deleted.
        if (resource_free_tick <= resource_last_used_tick ||
            runtime.older(slot_surfaces[surface_id])) {
            // Resource is still in-use, skip deletion
            it++;
            continue;
        }
        RemoveFramebuffers(surface_id);
        slot_surfaces.erase(surface_id);
        it = sentenced.erase(it);
    }
}

};
void test_gc(){
 std::mt19937_64 rng(7311);
 u64 a=0,b=0,scan1=0,scan2=0;
 for(int i=0;i<25000;i++){
  Collector x;int n=rng()%48;
  x.runtime.tick=rng()%29;
  for(int k=1;k<=n;k++){
   x.slot_surfaces[k]=Surface{(rng()%5)?u64(k):0};
   x.sentenced.push_back({k,u64(k*30/n),rng()%30});
   if(rng()%3==1)x.runtime.late_uses.emplace_back(k,rng()%30);
   if(rng()%7==1)x.runtime.pending_blits.push_back({u64(k)});
   if(rng()%8==1)x.runtime.pending_copies.push_back({u64(k)});
  }
  int count=rng()%90;
  for(int k=1;k<=count;k++){
   Fb fb{int(rng()%(n+2)),int(rng()%(n+2))};
   if(x.framebuffers.emplace(fb,k).second)x.slot_framebuffers.insert(k);
  }
  Collector y=x;x.older(i%2);y.newer(i%2);
  assert(y.runtime.reads<=1);
  assert(x.slot_surfaces.released==y.slot_surfaces.released);
  assert(x.slot_framebuffers==y.slot_framebuffers && x.framebuffers==y.framebuffers);
  assert(x.sentenced==y.sentenced && x.runtime.late_uses==y.runtime.late_uses);
  scan1+=x.scans;scan2+=y.scans;a+=x.runtime.reads;b+=y.runtime.reads;
 }
 std::cout<<"25000 GC cases: ticks "<<a<<" -> "<<b<<", fb visits "<<scan1<<" -> "<<scan2<<"\n";
}
enum VkResult{VK_SUCCESS=0,VK_ERROR_OUT_OF_DEVICE_MEMORY=-2,VK_ERROR_OUT_OF_HOST_MEMORY=-1,VK_ERROR_DEVICE_LOST=-4};
using VkDeviceSize=u64;
using VkDeviceMemory=int;
using VmaVirtualBlock=int;
constexpr u64 BLOCK_SIZE=64ull<<20,HEADROOM=BLOCK_SIZE/2;
struct VmaVirtualAllocationCreateInfo {u64 size,alignment;};
VkResult vmaVirtualAllocate(int,const VmaVirtualAllocationCreateInfo*,int*,u64*) {return VK_SUCCESS;}
namespace Common { void SetCurrentThreadName(const char*){} }
struct FakeDispatch {void vkFreeMemory(int,int,void*){}} VULKAN_HPP_DEFAULT_DISPATCHER;
struct Instance {int GetDevice()const{return 1;}} inst;
double MsSince(std::chrono::steady_clock::time_point){return 1.0;}
struct ImageMemory {
    struct Block {
        VkDeviceMemory memory{};
        VmaVirtualBlock book{};
        VkDeviceSize used{};
        // A failed aligned fit stays impossible until a range in this block is freed.
        VkDeviceSize miss_size{};
        VkDeviceSize miss_alignment{};
    };

    /// Asks the driver for a block; `how` says for the log who does
    VkResult MakeBlock(Block& block, const char* how);
    void FreeBlock(const Block& block);
    /// The thread that asks ahead, and gives back the blocks left empty
    void Work();

    const Instance& instance;
    u32 memory_type{};
    bool usable{};

    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable grown;
    std::vector<Block> blocks;
    /// Blocks left empty that are to be given back to the driver
    std::vector<VkDeviceMemory> retired;
    /// What is free in all the blocks together
    VkDeviceSize free_bytes{};
    /// A block is being asked for ahead
    bool growing{};
    // A failed growth leaves remaining blocks reusable. Never race the fallback
    // allocator for another 64 MiB in the same pool after a driver failure.
    bool growth_disabled{};
    bool stop{};
    /// For the log: images made here, images not for here, times the maker had to wait
    u32 made{};
    u32 not_here{};
    u32 waits{};

 std::thread worker;
 std::atomic<int> attempts=0;
 std::atomic<VkResult> result=VK_ERROR_OUT_OF_DEVICE_MEMORY;
 ImageMemory():instance(inst),worker([this]{Work();}){}
 ~ImageMemory(){{std::lock_guard l(mutex);stop=true;}wake.notify_all();worker.join();}
 void await_idle(){std::unique_lock l(mutex);assert(grown.wait_for(l,4s,[&]{return !growing;}));}
 bool request(){
   struct {int part,memory;u64 size;} place{};
   struct {u64 size,alignment;}need{1<<20,4096};
   auto give_up=[](){return false;};
    VkDeviceSize offset = 0;
    double waited_ms = -1.0;
    {
        std::unique_lock lock{mutex};
        std::chrono::steady_clock::time_point wait_start{};
        const VmaVirtualAllocationCreateInfo want = {
            .size = need.size,
            .alignment = need.alignment,
        };
        bool waited = false;
        while (true) {
            Block* in = nullptr;
            for (Block& block : blocks) {
                if (need.size > BLOCK_SIZE - block.used ||
                    (block.miss_size && need.size >= block.miss_size &&
                     need.alignment >= block.miss_alignment)) {
                    continue;
                }
                const VkResult fit = vmaVirtualAllocate(block.book, &want, &place.part, &offset);
                if (fit == VK_SUCCESS) {
                    in = &block;
                    break;
                }
                // Vulkan image alignments are powers of two. A stricter alignment and
                // larger size cannot fit a hole that failed this allocation.
                if (fit == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
                    block.miss_size = need.size;
                    block.miss_alignment = need.alignment;
                }
            }
            if (in) {
                in->used += need.size;
                place.memory = in->memory;
                place.size = need.size;
                break;
            }
            if (stop || growth_disabled) {
                place = {};
                lock.unlock();
                return give_up();
            }
            if (!waited) {
                waited = true;
                waits++;
                wait_start = std::chrono::steady_clock::now();
            }
            // A single owner for growth prevents overlapping 64 MiB requests
            // if several images hit fragmented blocks together.
            if (!growing) {
                growing = true;
                wake.notify_one();
            }
            grown.wait(lock, [this] { return !growing || stop; });
        }
        if (waited) {
            waited_ms = MsSince(wait_start);
        }
        free_bytes -= need.size;
        made++;
        // Colour/depth targets arrive in bursts. Aim for space for the next pair,
        // bounded by one block. Keep the original headroom for smaller textures.
        const VkDeviceSize reserve = std::min(BLOCK_SIZE, std::max(HEADROOM, 2 * need.size));
        if (free_bytes < reserve && !growing && !stop && !growth_disabled) {
            growing = true;
            wake.notify_one();
        }
    }

 return true; }
};
VkResult ImageMemory::MakeBlock(Block &block,const char*){attempts++;block.memory=attempts.load();std::this_thread::sleep_for(1ms);return result.load();}
void ImageMemory::Work() {
    Common::SetCurrentThreadName("ImageMemory");
    std::unique_lock lock{mutex};
    while (true) {
        wake.wait(lock, [this] { return stop || growing || !retired.empty(); });
        if (stop) {
            // (Whoever waits for a block is not left waiting)
            growing = false;
            grown.notify_all();
            return;
        }
        if (!retired.empty()) {
            std::vector<VkDeviceMemory> gone;
            gone.swap(retired);
            lock.unlock();
            for (const VkDeviceMemory memory : gone) {
                VULKAN_HPP_DEFAULT_DISPATCHER.vkFreeMemory(instance.GetDevice(), memory, nullptr);
            }
            lock.lock();
            continue;
        }
        // The call into the kernel, with nothing locked
        lock.unlock();
        Block block{};
        const VkResult result = MakeBlock(block, "ahead of need");
        lock.lock();
        if (result == VK_SUCCESS) {
            blocks.push_back(block);
            free_bytes += BLOCK_SIZE;
        } else {
            growth_disabled = true;
            LOG_WARNING(Render_Vulkan, "Image pool growth disabled after allocation error {}",
                        static_cast<int>(result));
        }
        growing = false;
        grown.notify_all();
    }
}


int main(){
 test_gc();
 Collector x;x.runtime.moving=true;x.runtime.late_uses.emplace_back(1,10);
 x.slot_surfaces[1]={1};x.sentenced.push_back({1,1,9});
 Collector y=x;x.older(false);y.newer(false);
 assert(x.sentenced.empty()&&y.sentenced.size()==1);y.newer(false);assert(y.sentenced.empty());
 for(auto e:{VK_ERROR_OUT_OF_HOST_MEMORY,VK_ERROR_OUT_OF_DEVICE_MEMORY,VK_ERROR_DEVICE_LOST}){
   ImageMemory mem;mem.result=e;assert(!mem.request());mem.await_idle();assert(mem.growth_disabled);
   mem.result=VK_SUCCESS;
   for(int i=0;i<1000;i++)assert(!mem.request());
   mem.await_idle();assert(mem.attempts==1&&mem.free_bytes==0);
 }
 ImageMemory shared;shared.result=VK_SUCCESS;
 std::vector<std::thread> t;
 for(int i=0;i<12;++i)t.emplace_back([&]{assert(shared.request());});
 for(auto &x:t)x.join();
 assert(shared.attempts==1&&shared.made==12);
 shared.result=VK_ERROR_OUT_OF_DEVICE_MEMORY;
 for(int i=0;i<21;i++)assert(shared.request());
 shared.await_idle();assert(shared.growth_disabled&&shared.attempts==2);
 for(int i=0;i<31;i++)assert(shared.request());
 assert(!shared.request());assert(shared.attempts==2);
 std::cout<<"Moving timeline, OOM and fatal errors, 3000 fallbacks, existing block reuse and 12 concurrent requests passed\n";
}
