// Host tests for the exact shared-font validator used by Android.
#include "core/hle/service/apt/bcfnt/font_override.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace Service::APT::FontOverride;
static uint32_t word(const Bytes& b, size_t p) {
    uint32_t v;
    std::memcpy(&v, b.data() + p, 4);
    return v;
}
static void put(Bytes& b, size_t p, uint32_t v) {
    std::memcpy(b.data() + p, &v, 4);
}

static void test_selection() {
    static int imports, bundled, jumps;
    static bool available, has_bundle;
    Session policy{1, {1, false},
        [](bool imported) -> Bytes {
            if (!imported) {
                ++bundled;
                return has_bundle ? Bytes{1} : Bytes{};
            }
            ++imports;
            return available ? Bytes{2} : Bytes{};
        },
        [](std::uint64_t id) {
            ++jumps;
            return id == 3 ? Choice{2, true} : Choice{};
        }};
    assert(policy.Resolve(1).source == 1 && !policy.Resolve(1).per_title);
    assert(policy.Resolve(0).source == 0 && jumps == 0);
    assert(policy.Resolve(2).source == 0);
    const auto other = policy.Resolve(3);
    assert(other.source == 2 && other.per_title && jumps == 2);
    policy.launch_id = 0;
    assert(policy.Resolve(0).source == 1);
    policy.choice.per_title = true;
    assert(policy.Resolve(0).source == 0);
    assert(imports == 0 && bundled == 0);

    int tests = 0;
    for (int value : {0, 1, 2, 42})
    for (bool custom : {false, true})
    for (bool native : {false, true})
    for (bool korean : {false, true})
    for (bool imported : {false, true})
    for (bool builtin : {false, true}) {
        imports = bundled = 0;
        available = imported;
        has_bundle = builtin;
        int picked = -1;
        const Choice request{value, custom};
        auto result = policy.Load(request, Phase::Explicit, korean, picked);
        if (result.empty() && !native)
            result = policy.Load(request, Phase::MissingNative, korean, picked);
        const bool automatic = !native && !korean;
        const bool try_import = value == 2 && (custom || automatic);
        const bool try_builtin = (value == 1 && (custom || automatic)) ||
                                 (value == 2 && automatic && !imported);
        const int expected = try_import && imported ? 2 : try_builtin && builtin ? 1 : 0;
        assert(imports == int(try_import) && bundled == int(try_builtin));
        assert(picked == expected);
        assert(expected ? result == Bytes{static_cast<uint8_t>(expected)} : result.empty());
        ++tests;
    }
    policy = {};
    int picked = 1;
    assert(policy.Load({2, true}, Phase::Explicit, false, picked).empty() && !picked);
    std::cout << tests << " font policies, lazy reads, title jumps and cleanup OK.\n";
}

int main(int argc, char** argv) {
    test_selection();
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    Bytes data(std::istreambuf_iterator<char>(file), {});
    auto apt = Prepare(data);
    assert(!apt.empty() && apt.size() == data.size()+128 && apt[131] == 'U');
    assert(apt[0] == 2 && apt[4] == 1 && word(apt, 8) == data.size());
    assert(Prepare(apt) == apt);
    auto dump = apt;
    dump.resize(Capacity);
    for (int loc : {36,40,44,80}) {
        put(dump, 128+loc, word(dump, 128+loc)+0x14000080);
    }
    auto ready = Prepare(dump);
    assert(ready.size() == apt.size());
    assert(word(ready, 128+36) == 0x14000080+60);
    const auto wd = word(data,40), cm = word(data,44);
    unsigned rejected = 0;
    auto bad = [&](auto b) {
        assert(Prepare(b).empty());
        ++rejected;
    };
    for (size_t size : {size_t(0), size_t(51), size_t(84), data.size()-1, Capacity+1}) {
        auto copy = data;
        copy.resize(size);
        bad(copy);
    }
    for (auto off : {0u,4u,12u,16u,20u,24u,36u,40u,44u,52u,56u,64u,68u,72u,76u,80u,
                     wd-8,wd-4,wd,wd+4,cm-8,cm-4,cm+4,cm+8}) {
        auto copy=data;
        put(copy,off,0xffffffff);
        bad(copy);
    }
    for (auto off : {cm+12,cm+16}) {
        auto copy = data;
        put(copy, off, 0xfffefffe);
        bad(copy);
    }
    auto empty = data;
    put(empty,56,0);
    bad(empty);
    put(dump,128+40,word(data,40));
    bad(dump);
    std::cout << "Raw, APT, relocated dump valid. " << rejected << " invalid cases rejected.\n";
}
